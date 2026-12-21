"""fuzz.py - fuzzing harnesses: where they are, how they are built and fed.
Used by './fw fuzz'. Standard library only.

A harness is fuzz/<name>.c, in the project or in a library, defining
LLVMFuzzerTestOneInput. Two lines of its first comment steer the build:

    FUZZ_SRCS:  app/nonsecure/parser.c ...     sources under test (relative to its repository)
    FUZZ_MODES: rehost target        where it can run (default: both)

Library sources are always linked: they are part of every build.
"""
import glob
import hashlib
import os
import random
import re
import select
import subprocess
import sys
import time

MODES = ("rehost", "target")
HOST_DIR = os.path.join("core", "fuzz", "host")
STANDALONE = os.path.join("core", "fuzz", "standalone.c")
RUNNER = os.path.join("core", "fuzz", "target_runner.c")
ENGINE_FLAGS = "-fsanitize=fuzzer,address,undefined"
SANITIZERS = "-fsanitize=address,undefined"


class FuzzError(Exception):
    pass


class Harness:
    def __init__(self, root, repo, path, lib=""):
        self.root, self.path, self.lib = root, path, lib
        base = os.path.splitext(os.path.basename(path))[0]
        self.name = f"{lib}/{base}" if lib else base
        with open(path, encoding="utf-8", errors="replace") as f:
            head = re.match(r"\s*/\*(.*?)\*/", f.read(), re.S)
        head = head[1] if head else ""

        def words(key):
            m = re.search(rf"^[ \t*]*{key}:([^\n]*)", head, re.M)
            return re.sub(r"\(.*?\)", "", m[1]).split() if m else []

        self.modes = words("FUZZ_MODES") or list(MODES)
        if set(self.modes) - set(MODES):
            raise FuzzError(f"{path}: FUZZ_MODES is 'rehost', 'target' or both")
        self.srcs = []
        for src in words("FUZZ_SRCS"):
            full = os.path.realpath(os.path.join(repo, src))
            if not full.startswith(os.path.realpath(repo) + os.sep) or not os.path.isfile(full):
                raise FuzzError(f"{path}: no source '{src}' in its repository")
            self.srcs.append(os.path.relpath(os.path.join(repo, src), root))

    @property
    def rel(self):
        return os.path.relpath(self.path, self.root)


def discover(tree):
    """The project's harnesses, then those of its libraries."""
    found = [Harness(tree.root, tree.root, p)
             for p in sorted(glob.glob(os.path.join(tree.root, "fuzz", "*.c")))]
    for lib in tree.walk():
        repo = tree.path(lib)
        found += [Harness(tree.root, repo, p, lib.name)
                  for p in sorted(glob.glob(os.path.join(repo, "fuzz", "*.c")))]
    return found


def find(tree, name):
    harnesses = discover(tree)
    for h in harnesses:
        if h.name == name:
            return h
    raise FuzzError(f"no harness '{name}' (have: {', '.join(h.name for h in harnesses) or 'none'})")


def lib_sources(tree):
    srcs, includes = [], []
    for word in tree.make_vars(tz=None):  # a host build has no worlds
        kind, _, value = word.partition(":")
        (srcs if kind == "src" else includes).append(value)
    return srcs, includes


def work_dir(harness, mode):
    return os.path.join("build", "fuzz", harness.name.replace("/", "-"), mode)


# ---------------------------------------------------------------- rehosted --
def has_libfuzzer(cc):
    """Can this compiler link a libFuzzer-style binary?"""
    probe = "int LLVMFuzzerTestOneInput(const char *d, long n) { (void)d; (void)n; return 0; }\n"
    try:
        r = subprocess.run([cc, ENGINE_FLAGS, "-x", "c", "-", "-o", os.devnull], input=probe,
                           capture_output=True, text=True, timeout=120)
    except (OSError, subprocess.TimeoutExpired):
        return False
    return r.returncode == 0


def compiler(wanted):
    """(compiler, engine). Without libFuzzer, gcc and the standalone driver."""
    if has_libfuzzer(wanted):
        return wanted, "libfuzzer"
    for cc in (wanted, "gcc", "cc"):
        try:
            if subprocess.run([cc, "--version"], capture_output=True).returncode == 0:
                return cc, "standalone"
        except OSError:
            pass
    raise FuzzError("no host C compiler found (apt install gcc, or clang for libFuzzer)")


def host_commands(tree, harness, board, cc, engine):
    """One compile command per source, and the binary's path."""
    root = tree.root
    out = os.path.join(root, work_dir(harness, "rehost"))
    srcs, lib_includes = lib_sources(tree)
    srcs = [harness.rel] + harness.srcs + srcs + [os.path.join(HOST_DIR, "fw_host.c")]
    if engine == "standalone":
        srcs.append(STANDALONE)
    flags = ["-std=gnu11", "-g", "-O1", "-Wall", "-Wextra", "-Wshadow", "-fno-omit-frame-pointer",
             "-DFW_HOST_FUZZ=1", '-DFW_DEVICE_HEADER="fw_host_device.h"', f"-DFW_BOARD_{board}",
             "-DFW_FLASH_SIZE=0x100000", "-DFW_RAM_SIZE=0x40000",
             "-DFW_FLASH_BASE=0x08000000", "-DFW_FLASH_STORAGE=0x1000"]
    flags += (ENGINE_FLAGS.replace("fuzzer", "fuzzer-no-link") if engine == "libfuzzer"
              else SANITIZERS).split()
    flags += ["-fno-sanitize-recover=all"]
    # The host chip.h comes before everything else.
    dirs = [HOST_DIR, "include", "drivers", "app", os.path.join("app", "nonsecure"),
            os.path.join("boards", board)] + lib_includes
    flags += [f"-I{os.path.join(root, d)}" for d in dirs]
    commands = []
    for src in dict.fromkeys(srcs):
        obj = os.path.join(out, "obj", src.replace(os.sep, "_")[:-2] + ".o")
        commands.append((os.path.join(root, src), [cc, *flags, "-c", os.path.join(root, src), "-o", obj]))
    return commands, os.path.join(out, "harness")


def build_rehost(tree, harness, board, wanted_cc):
    """Returns (binary, engine, compiler output)."""
    cc, engine = compiler(wanted_cc)
    commands, binary = host_commands(tree, harness, board, cc, engine)
    os.makedirs(os.path.join(os.path.dirname(binary), "obj"), exist_ok=True)
    log = ""
    objects = [argv[-1] for _, argv in commands]
    link = [cc, *objects, *(ENGINE_FLAGS if engine == "libfuzzer" else SANITIZERS).split(), "-o", binary]
    if sys.platform == "darwin":
        # The host model declares the application's handlers weak (stem_ISR) and
        # tests them for NULL; ELF resolves an undefined weak reference to 0,
        # Mach-O's ld refuses it unless undefined symbols are looked up at run time.
        link += ["-Wl,-undefined,dynamic_lookup"]
    for argv in [argv for _, argv in commands] + [link]:
        r = subprocess.run(argv, capture_output=True, text=True)
        log += r.stderr
        if r.returncode != 0:
            raise FuzzError(f"{harness.name} does not build rehosted:\n{r.stderr.strip()}")
    return binary, engine, log


def run_env():
    """Sanitizer findings must end the process with a signal."""
    env = dict(os.environ)
    env.setdefault("ASAN_OPTIONS", "abort_on_error=1")
    env.setdefault("UBSAN_OPTIONS", "halt_on_error=1:abort_on_error=1:print_stacktrace=1")
    return env


# ---------------------------------------------------------------- in place --
def make_vars(tree, harness):
    """What the Makefile needs to build the harness as the application."""
    srcs = [harness.rel] + harness.srcs + [RUNNER]
    return [f"APP_SRCS={' '.join(dict.fromkeys(srcs))}",
            f"BUILD_DIR={work_dir(harness, 'target')}",
            "EXTRA_CFLAGS=-fstack-protector-strong"]


class Target:
    """The board running target_runner.c, over an open serial port."""

    def __init__(self, fd, timeout=2.0):
        self.fd, self.timeout = fd, timeout
        self.log = b""  # what the harness printed
        self.alive = True  # False once the board needs a reset by hand

    def reply(self, timeout):
        """Next status letter from the board, or None."""
        end = time.monotonic() + timeout
        marked = False
        while (left := end - time.monotonic()) > 0:
            if not select.select([self.fd], [], [], left)[0]:
                break
            byte = os.read(self.fd, 1)
            if not byte:
                break
            if marked:
                return byte.decode("latin-1")
            if byte == b"\x06":
                marked = True
            else:
                self.log = (self.log + byte)[-2000:]
        return None

    def send(self, data):
        """'ok', 'crash' or 'hang'."""
        while select.select([self.fd], [], [], 0)[0]:  # drop what is left over
            if not os.read(self.fd, 1024):
                break
        frame = b"FZ" + len(data).to_bytes(2, "little") + data
        while frame:
            select.select([], [self.fd], [])
            frame = frame[os.write(self.fd, frame):]
        answer = self.reply(self.timeout)
        while answer == "R":  # it had only just booted
            answer = self.reply(self.timeout)
        if answer == "L":
            raise FuzzError(f"input of {len(data)} bytes is over CFG_FUZZ_MAX_INPUT")
        result = {"K": "ok", "C": "crash"}.get(answer, "hang")
        if result == "crash":
            self.alive = self.reply(5.0) == "R"  # it resets: don't talk to it before
        elif result == "hang":
            self.alive = False
        return result


def mutate(rng, seeds, limit):
    data = bytearray(rng.choice(seeds) if seeds and rng.random() < 0.75 else b"")
    for _ in range(rng.randint(1, 8)):
        kind = rng.randrange(5)
        if kind == 0:
            data += bytes(rng.randrange(256) for _ in range(rng.randint(1, 32)))
        elif kind == 1 and data:
            del data[rng.randrange(len(data)):]
        elif kind == 2 and data:
            data[rng.randrange(len(data))] ^= 1 << rng.randrange(8)
        elif data:
            data[rng.randrange(len(data))] = rng.choice((0, 1, 0x7F, 0x80, 0xFF, 10, 13, 32, 48, 65))
    return bytes(data[:limit])


def save_finding(directory, kind, data):
    os.makedirs(directory, exist_ok=True)
    path = os.path.join(directory, f"{kind}-{hashlib.sha1(data).hexdigest()[:16]}")
    with open(path, "wb") as f:
        f.write(data)
    return path


def campaign(target, seeds, findings, runs, seconds, limit=512):
    """Black-box fuzzing of the board. Returns (inputs sent, findings)."""
    rng = random.Random()
    end = time.monotonic() + seconds if seconds else None
    sent, found = 0, []
    queue = list(seeds)
    while (not runs or sent < runs) and (not end or time.monotonic() < end):
        data = queue.pop(0)[:limit] if queue else mutate(rng, seeds, limit)
        result = target.send(data)
        sent += 1
        if result != "ok":
            found.append(save_finding(findings, result, data))
            print(f"  {result}: {found[-1]}")
            # A crashed board resets by itself; a hung one has to be reset by hand.
            if not target.alive:
                print("  the board does not answer: reset it ('./fw reset') and run again")
                break
    return sent, found


# ---------------------------------------------------------------- skeleton --
SKELETON = """/* {name}: what this harness exercises.
 *
 * FUZZ_SRCS:            (list the .c files under test, e.g. app/nonsecure/parser.c)
 * FUZZ_MODES: rehost target
 */
#include "fuzz.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{{
    /* Call the code under test with the input, and state what must hold. */
    (void)data;
    FUZZ_CHECK(size < 1000000u);
    return 0;
}}
"""


def new_harness(root, name):
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]*", name):
        raise FuzzError(f"bad harness name '{name}'")
    path = os.path.join(root, "fuzz", name + ".c")
    if os.path.exists(path):
        raise FuzzError(f"{path} already exists")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(SKELETON.format(name=name))
    return path

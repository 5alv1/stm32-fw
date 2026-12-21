#!/usr/bin/env python3
"""libs.py - libraries fetched from git remotes. Used by the Makefile and './fw lib'.

A manifest (fw.libs) has one library per line:

    <name>  <git url>  [<tag, branch or commit>]  [world=secure|nonsecure|both]

A library is a git repository with public headers in include/, sources in src/
(both searched recursively for .c / .h). include/<name>.h is required: it
declares every function the library exposes, itself or through headers it
includes. If the library needs other libraries, it lists them in its own
fw.libs. They are checked out flat into libs/<name>. When two libraries ask for
different versions of a third, the project's manifest has to choose.

A library that only works on some boards names them in fw.boards, one per line
('#' starts a comment). Building it, or anything that needs it, for another
board fails. No file, or no names: any board.

With TrustZone (TZ=1) a build has two images. A library goes into the non-secure
one unless its line in fw.libs says world=secure (or both), and only a library
whose fw.worlds lists 'secure' can be built there; no fw.worlds means
'nonsecure'. A library needed by another one is built for the worlds of the one
that needs it, unless its own line says otherwise. Without TrustZone there is
one image, which counts as non-secure.

usage: libs.py [--root DIR] [--file fw.libs] [--dir libs] [--board B] [--tz 0|1] {make-vars|check|sync}
"""
import argparse
import glob
import os
import re
import subprocess
import sys

WORLDS = ("nonsecure", "secure")
NAME_RE = re.compile(r"[A-Za-z0-9][A-Za-z0-9_-]*\Z")
# Headers in these directories are on the include path (see INCLUDES in the
# Makefile, for every board and chip); a library must not shadow them.
PROJECT_INCLUDES = ("include", "chip/*", "boards/*", "drivers", "app",
                    "vendor/CMSIS_6/CMSIS/Core/Include", "vendor/*/Include")
SHA_RE = re.compile(r"[0-9a-f]{40}\Z")
# What a project checks out of a library (git sparse checkout, cone mode): the
# code the build compiles, what 'fw docs' and 'fw fuzz' read, and the files at the
# top level (fw.libs, fw.boards, README). Anything else a repository holds, such
# as example/, tests or a whole copy of the template, stays in .git, not in libs/.
CHECKOUT_DIRS = ("include", "src", "docs", "fuzz")


class LibError(Exception):
    pass


class Lib:
    def __init__(self, name, url, ref, origin, worlds=None):
        self.name, self.url, self.ref, self.origin = name, url, ref, origin
        self.worlds = worlds  # what the line asks for (frozenset), or None

    def same(self, other):
        return (self.url, self.ref) == (other.url, other.ref)


def parse(path):
    libs = []
    if not os.path.exists(path):
        return libs
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            words = line.split()
            for i, word in enumerate(words):
                if word.startswith("#"):  # a comment, also after an entry
                    words = words[:i]
                    break
            if not words:
                continue
            where = f"{path}:{n}"
            worlds = None
            for word in [w for w in words if w.startswith("world=")]:
                if worlds is not None:
                    raise LibError(f"{where}: world= given twice")
                value = word[len("world="):]
                if value == "both":
                    worlds = frozenset(WORLDS)
                elif value in WORLDS:
                    worlds = frozenset([value])
                else:
                    raise LibError(f"{where}: world={value}: expected secure, nonsecure or both")
                words.remove(word)
            if len(words) not in (2, 3):
                raise LibError(f"{where}: expected '<name> <url> [<ref>] [world=secure|nonsecure|both]'")
            name, url, ref = words[0], words[1], words[2] if len(words) == 3 else ""
            if not NAME_RE.match(name):
                raise LibError(f"{where}: bad library name '{name}'")
            if url.startswith("-") or ref.startswith("-"):
                raise LibError(f"{where}: url and ref cannot start with '-'")
            if any(l.name == name for l in libs):
                raise LibError(f"{where}: '{name}' is listed twice")
            libs.append(Lib(name, url, ref, path, worlds))
    return libs


def parse_boards(path):
    boards = []
    if not os.path.exists(path):
        return boards
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            words = line.split("#", 1)[0].split()
            if not words:
                continue
            if len(words) != 1 or not NAME_RE.match(words[0]):
                raise LibError(f"{path}:{n}: expected one board name")
            boards.append(words[0])
    return boards


def parse_worlds(path):
    """The worlds a library says it can be built for; no file: non-secure."""
    worlds = []
    if not os.path.exists(path):
        return ["nonsecure"]
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            words = line.split("#", 1)[0].split()
            if not words:
                continue
            if len(words) != 1 or words[0] not in WORLDS:
                raise LibError(f"{path}:{n}: expected 'secure' or 'nonsecure'")
            if words[0] not in worlds:
                worlds.append(words[0])
    return worlds or ["nonsecure"]


class Tree:
    def __init__(self, root, manifest="fw.libs", libs_dir="libs"):
        self.root = root
        self.manifest = os.path.join(root, manifest)
        self.rel_dir = libs_dir
        self.dir = os.path.join(root, libs_dir)
        self.notes = []  # warnings found by the last walk()

    def path(self, lib):
        return os.path.join(self.dir, lib.name)

    def walk(self, fetch=None):
        """Every library the project needs, direct ones first. `fetch(lib)` runs
        before the library's own manifest is read."""
        self.notes = []
        top = parse(self.manifest)
        seen = {l.name: l for l in top}
        direct = set(seen)
        queue = list(top)
        for lib in queue:  # grows while we iterate
            if fetch:
                fetch(lib)
            for dep in parse(os.path.join(self.path(lib), "fw.libs")):
                old = seen.get(dep.name)
                if old is None:
                    seen[dep.name] = dep
                    queue.append(dep)
                elif not old.same(dep):
                    if dep.name not in direct:
                        raise LibError(
                            f"two versions of '{dep.name}': {old.origin} wants {old.url} {old.ref}, "
                            f"{dep.origin} wants {dep.url} {dep.ref}. Choose one in {self.manifest}.")
                    note = (f"{dep.origin} wants '{dep.name}' at {dep.url} {dep.ref or 'default branch'}, "
                            f"but {old.origin} says {old.url} {old.ref or 'default branch'}: "
                            "the project's line wins")
                    if note not in self.notes:
                        self.notes.append(note)
        return queue

    # ------------------------------------------------------------ build side --
    def files(self, lib, sub, ext):
        found = []
        for base, dirs, names in os.walk(os.path.join(self.path(lib), sub)):
            dirs.sort()
            found += [os.path.relpath(os.path.join(base, n), self.root)
                      for n in sorted(names) if n.endswith(ext)]
        return found

    def boards(self, lib):
        """The boards this library is limited to; empty means any."""
        return parse_boards(os.path.join(self.path(lib), "fw.boards"))

    def declared_worlds(self, lib):
        """The worlds the library can be built for (fw.worlds)."""
        return parse_worlds(os.path.join(self.path(lib), "fw.worlds"))

    def worlds(self):
        """{library: set of worlds it is built for}. Raises when a library is asked
        for a world its fw.worlds does not list."""
        libs_ = self.walk()
        by_name = {l.name: l for l in libs_}
        want, why = {}, {}

        def add(lib, ws, reason):
            have = want.setdefault(lib.name, set())
            new = set(ws) - have
            if not new:
                return
            have |= new
            for w in new:
                why.setdefault((lib.name, w), reason)
            for dep in parse(os.path.join(self.path(lib), "fw.libs")):
                if dep.name in by_name:
                    add(by_name[dep.name], dep.worlds or new, f"needed by '{lib.name}'")

        for top in parse(self.manifest):
            declared = self.declared_worlds(by_name[top.name])
            add(by_name[top.name], top.worlds or
                ({"nonsecure"} if "nonsecure" in declared else set(declared)),
                f"{os.path.basename(self.manifest)}")
        for name, ws in want.items():
            declared = self.declared_worlds(by_name[name])
            for w in sorted(ws - set(declared)):
                raise LibError(
                    f"library '{name}' is to be built for the {w} world ({why[(name, w)]}), but "
                    f"{self.rel_dir}/{name}/fw.worlds lists only: {', '.join(declared)}. "
                    "A library says which worlds it is written for; for 'secure' it must not "
                    "use what the secure side does not have (see README, Libraries).")
        return {n: frozenset(ws) for n, ws in want.items()}

    def world_refusal(self, tz):
        """Why the libraries cannot be built with or without TrustZone, or None."""
        if tz:
            return None
        for name, ws in sorted(self.worlds().items()):
            if "nonsecure" not in ws:
                return (f"library '{name}' only runs in the secure world: it needs a "
                        "TrustZone board and TZ=1")
        return None

    def refusal(self, board):
        """Why the libraries cannot be built for this board, or None."""
        for lib in self.walk():
            boards = self.boards(lib)
            if boards and board not in boards:
                return (f"library '{lib.name}' needs board {' or '.join(boards)} "
                        f"({self.rel_dir}/{lib.name}/fw.boards), not {board}")
        return None

    def make_vars(self, tz=0):
        """Words for the Makefile: inc:/src: for the non-secure (or only) image,
        sinc:/ssrc: for the secure one (TZ=1). tz=None: every library, whatever
        its world (host builds)."""
        worlds = {} if tz is None else self.worlds()
        reason = None if tz is None else self.world_refusal(tz)
        if reason:
            raise LibError(reason)
        words = []
        for lib in self.walk():
            if not os.path.isdir(self.path(lib)):
                continue  # 'check' reports it before anything is compiled
            ws = worlds.get(lib.name, frozenset(["nonsecure"]))
            incs = [f"{self.rel_dir}/{lib.name}/include"]
            srcs = self.files(lib, "src", ".c")
            if "nonsecure" in ws or tz is None:
                words += [f"inc:{i}" for i in incs] + [f"src:{s}" for s in srcs]
            if tz and "secure" in ws:
                words += [f"sinc:{i}" for i in incs] + [f"ssrc:{s}" for s in srcs]
        return words

    def check(self, board=None, tz=None):
        headers = {}
        for pattern in PROJECT_INCLUDES:
            for top in sorted(glob.glob(os.path.join(self.root, pattern))):
                if os.path.isdir(top):
                    headers.update({n: os.path.relpath(top, self.root)
                                    for n in os.listdir(top) if n.endswith(".h")})
        for lib in self.walk():
            path = self.path(lib)
            if not os.path.isdir(path):
                raise LibError(f"library '{lib.name}' is not fetched: run './fw lib sync'")
            if not os.path.islink(path) and git(path, "config", "--get", "fw.ref", check=False) != lib.ref:
                raise LibError(f"library '{lib.name}': {lib.origin} asks for "
                               f"'{lib.ref or 'the default branch'}', which is not what was "
                               "fetched: run './fw lib sync'")
            if os.path.isfile(os.path.join(path, ".gitmodules")) and any(
                    l.startswith("-") for l in git(path, "submodule", "status", "--recursive",
                                                   check=False).splitlines()):
                raise LibError(f"library '{lib.name}' has submodules that are not fetched: "
                               "run './fw lib sync'")
            inc = os.path.join(path, "include")
            if not os.path.isfile(os.path.join(inc, lib.name + ".h")):
                raise LibError(f"library '{lib.name}' has no include/{lib.name}.h, the file "
                               "that declares everything it exposes")
            for h in self.files(lib, "include", ".h"):
                rel = os.path.relpath(os.path.join(self.root, h), inc)
                if rel in headers:
                    raise LibError(f"library '{lib.name}': header '{rel}' clashes with the one "
                                   f"in {headers[rel]}")
                headers[rel] = f"library '{lib.name}'"
        reason = board and self.refusal(board)
        if reason:
            raise LibError(reason)
        self.worlds()  # raises for a world the library does not list
        reason = None if tz is None else self.world_refusal(tz)
        if reason:
            raise LibError(reason)

    # ----------------------------------------------------------------- the API --
    def undeclared(self, lib, symbols):
        """Which of these global functions are neither in the public API nor
        declared internal by a header under src/."""
        path = self.path(lib)
        inc = os.path.join(path, "include")
        queue, seen, text = [os.path.join(inc, lib.name + ".h")], set(), ""
        for header in queue:  # grows while we iterate
            if header in seen or not os.path.isfile(header):
                continue
            seen.add(header)
            code = read_code(header)
            text += code
            queue += [os.path.join(d, n) for n in re.findall(r'#\s*include\s*"([^"]+)"', code)
                      for d in (os.path.dirname(header), inc)]
        text += "".join(read_code(os.path.join(self.root, h)) for h in self.files(lib, "src", ".h"))
        # Interrupt handlers are called by the hardware, not by the user.
        return sorted(s for s in set(symbols)
                      if not s.endswith("_Handler") and not s.endswith("_IRQHandler")
                      and not re.search(rf"\b{re.escape(s)}\b\s*\)?\s*\(", text))

    # ------------------------------------------------------------ fetch side --
    def fetch(self, lib):
        """Clone lib, or move an existing checkout to the requested ref. Never
        discards work: local changes or unpushed commits stop the move."""
        path = self.path(lib)
        if os.path.islink(path):
            return
        fresh = not os.path.exists(path)
        if fresh:
            os.makedirs(self.dir, exist_ok=True)
            git(self.dir, "clone", "--quiet", "--no-checkout", "--", lib.url, lib.name, capture=False)
        elif not os.path.isdir(os.path.join(path, ".git")):
            raise LibError(f"{path} exists and is not a git checkout")
        elif git(path, "remote", "get-url", "origin") != lib.url:
            raise LibError(f"{path} was cloned from another URL than {lib.url}; "
                           "move it away and sync again")
        elif not (SHA_RE.match(lib.ref) and git(path, "rev-parse", "--verify", "--quiet",
                                                lib.ref + "^{commit}", check=False)):
            # A full commit id that is already here needs no network.
            git(path, "fetch", "--quiet", "--tags", "origin")

        git(path, "sparse-checkout", "set", "--cone", *CHECKOUT_DIRS)

        # A branch name means the remote's branch, not a stale local one.
        names = [f"origin/{lib.ref}", lib.ref] if lib.ref else ["origin/HEAD"]
        for name in names:
            target = git(path, "rev-parse", "--verify", "--quiet", name + "^{commit}", check=False)
            if target:
                break
        else:
            raise LibError(f"library '{lib.name}': no tag, branch or commit '{lib.ref}' in {lib.url}")

        head = git(path, "rev-parse", "HEAD")
        if (not fresh and head != target and git(path, "config", "--get", "fw.ref", check=False) == lib.ref
                and git(path, "merge-base", target, head, check=False) == target):
            # Same request as last time, with local commits on top: keep them.
            print(f"  {lib.name}: keeping local commits on top of {target[:12]}")
        elif fresh or head != target:
            if not fresh:
                if git(path, "status", "--porcelain"):
                    raise LibError(f"{path} has uncommitted changes; not touching it")
                if not git(path, "for-each-ref", "--contains", "HEAD",
                           "refs/remotes", "refs/tags"):
                    raise LibError(f"{path} has commits that are not pushed; not touching it")
            git(path, "checkout", "--quiet", "--detach", target)
            print(f"  {lib.name}: {target[:12]} ({lib.ref or 'default branch'})")
        if os.path.isfile(os.path.join(path, ".gitmodules")):
            git(path, "submodule", "update", "--init", "--recursive", "--quiet")
        git(path, "config", "fw.ref", lib.ref)

    def sync(self):
        failed = []

        def fetch(lib):
            try:
                self.fetch(lib)
            except LibError as e:
                failed.append(str(e))

        libs = self.walk(fetch)
        if failed:
            raise LibError("\n".join(failed))
        for note in self.notes:
            print(f"  warning: {note}", file=sys.stderr)
        return libs


def read_code(path):
    """A C file without its comments."""
    with open(path, encoding="utf-8", errors="replace") as f:
        return re.sub(r"/\*.*?\*/|//[^\n]*", " ", f.read(), flags=re.S)


def git(cwd, *args, check=True, capture=True):
    r = subprocess.run(["git", "-C", cwd, *args], text=True,
                       stdout=subprocess.PIPE if capture else None,
                       stderr=subprocess.PIPE if capture else None)
    if r.returncode != 0 and check:
        raise LibError(f"git {' '.join(args)} failed in {cwd}" +
                       (f":\n{r.stderr.strip()}" if r.stderr else ""))
    return (r.stdout or "").strip() if r.returncode == 0 else ""


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--root", default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    p.add_argument("--file", default="fw.libs")
    p.add_argument("--dir", default="libs")
    p.add_argument("--board", help="check: the board being built")
    p.add_argument("--tz", type=int, choices=(0, 1), default=None,
                   help="the build's TZ setting (check, make-vars)")
    p.add_argument("command", choices=["make-vars", "check", "sync"])
    a = p.parse_args()
    tree = Tree(a.root, a.file, a.dir)
    try:
        if a.command == "make-vars":
            print(" ".join(tree.make_vars(a.tz or 0)))
        elif a.command == "check":
            tree.check(a.board, a.tz)
        else:
            tree.sync()
    except LibError as e:
        sys.exit(f"libs: {e}")


if __name__ == "__main__":
    main()

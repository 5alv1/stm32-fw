"""Tests for tools/libs.py (the library manager), run on the PC with local git
repositories standing in for the remotes. Standard library only.

    python3 -I -m unittest discover -s tests/libs      (from the repository root)
"""
import contextlib
import io
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(REPO, "tools"))
import libs  # noqa: E402

# A submodule from a local path is blocked by default in recent git.
os.environ.update(GIT_CONFIG_COUNT="1", GIT_CONFIG_KEY_0="protocol.file.allow",
                  GIT_CONFIG_VALUE_0="always", GIT_TERMINAL_PROMPT="0",
                  GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t",
                  GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="t@t")


def git(path, *args):
    return libs.git(path, *args)


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp(prefix="libs-test-")
        self.addCleanup(shutil.rmtree, self.tmp, ignore_errors=True)
        self.proj = os.path.join(self.tmp, "proj")
        os.makedirs(self.proj)

    # ---- helpers
    def remote(self, name, deps=(), files=None, header=True):
        """A library repository with one commit; returns its path."""
        path = os.path.join(self.tmp, "remotes", name)
        os.makedirs(os.path.join(path, "include"))
        os.makedirs(os.path.join(path, "src"))
        git(path, "init", "--quiet")
        if header:
            self.put(path, f"include/{name}.h", f"void {name}_f(void);\n")
        self.put(path, f"src/{name}.c", f"void {name}_f(void) {{}}\n")
        for rel, text in (files or {}).items():
            self.put(path, rel, text)
        if deps:
            self.put(path, "fw.libs", "".join(f"{n} {u} {r}\n" for n, u, r in deps))
        self.commit(path)
        return path

    def put(self, path, rel, text):
        full = os.path.join(path, rel)
        os.makedirs(os.path.dirname(full), exist_ok=True)
        with open(full, "w") as f:
            f.write(text)

    def commit(self, path, msg="x"):
        git(path, "add", "-A")
        git(path, "commit", "--quiet", "-m", msg)
        return git(path, "rev-parse", "HEAD")

    def manifest(self, *entries):
        with open(os.path.join(self.proj, "fw.libs"), "w") as f:
            for e in entries:
                f.write(" ".join(e) + "\n")

    def tree(self):
        return libs.Tree(self.proj)

    def sync(self):
        err = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
            t = self.tree()
            t.sync()
        return t, err.getvalue()

    def checkout(self, name):
        return os.path.join(self.proj, "libs", name)

    def head(self, name):
        return git(self.checkout(name), "rev-parse", "HEAD")


class Manifest(Base):
    def parse(self, text):
        p = os.path.join(self.tmp, "m")
        with open(p, "w") as f:
            f.write(text)
        return libs.parse(p)

    def test_entries_and_comments(self):
        got = self.parse("# head\n\na  u1\nb u2 v1  # why\n   \n")
        self.assertEqual([(l.name, l.url, l.ref) for l in got], [("a", "u1", ""), ("b", "u2", "v1")])

    def test_missing_file_is_empty(self):
        self.assertEqual(libs.parse(os.path.join(self.tmp, "none")), [])

    def test_rejects(self):
        for bad in ("a", "a b c d", "../x u", "a/b u", "-a u", "a -u", "a u -r", "a u\na u2"):
            with self.subTest(bad=bad), self.assertRaises(libs.LibError):
                self.parse(bad + "\n")

    def test_boards(self):
        p = os.path.join(self.tmp, "b")
        with open(p, "w") as f:
            f.write("# c\nnucleo_f030r8  # x\n\nnucleo_l552ze_q\n")
        self.assertEqual(libs.parse_boards(p), ["nucleo_f030r8", "nucleo_l552ze_q"])
        with open(p, "w") as f:
            f.write("two names\n")
        with self.assertRaises(libs.LibError):
            libs.parse_boards(p)


class Fetch(Base):
    def test_clone_default_branch(self):
        r = self.remote("a")
        self.manifest(("a", r))
        self.sync()
        self.assertEqual(self.head("a"), git(r, "rev-parse", "HEAD"))

    def test_checkout_is_stripped(self):
        r = self.remote("a", files={"example/main.c": "x", "tests/t.c": "x", "template/core/c.c": "x",
                                    "docs/index.md": "x", "fuzz/f.c": "x", "fw.boards": "b\n"})
        self.manifest(("a", r))
        self.sync()
        top = set(os.listdir(os.path.join(self.proj, "libs", "a")))
        self.assertTrue({"include", "src", "docs", "fuzz", "fw.boards"} <= top)
        self.assertFalse({"example", "tests", "template"} & top)
        # a second sync, and a move to another commit, keep it that way
        self.put(r, "example/more.c", "y")
        self.manifest(("a", r, self.commit(r)))
        self.sync()
        self.assertFalse(os.path.exists(os.path.join(self.proj, "libs", "a", "example")))

    def test_tag_branch_and_sha(self):
        r = self.remote("a")
        first = git(r, "rev-parse", "HEAD")
        git(r, "tag", "v1")
        self.put(r, "src/a.c", "int a_x;\n")
        second = self.commit(r)
        git(r, "branch", "-f", "side", first)
        for ref, want in (("v1", first), ("side", first), (second, second), (first, first)):
            with self.subTest(ref=ref):
                self.manifest(("a", r, ref))
                self.sync()
                self.assertEqual(self.head("a"), want)

    def test_branch_follows_remote(self):
        r = self.remote("a")
        git(r, "branch", "-M", "main")
        self.manifest(("a", r, "main"))
        self.sync()
        self.put(r, "src/a.c", "int a_y;\n")
        new = self.commit(r)
        self.sync()
        self.assertEqual(self.head("a"), new)

    def test_missing_ref(self):
        r = self.remote("a")
        self.manifest(("a", r, "nope"))
        with self.assertRaisesRegex(libs.LibError, "no tag, branch or commit 'nope'"):
            self.sync()

    def test_other_url_refused(self):
        r1, r2 = self.remote("a"), os.path.join(self.tmp, "remotes", "copy")
        shutil.copytree(r1, r2)
        self.manifest(("a", r1))
        self.sync()
        self.manifest(("a", r2))
        with self.assertRaisesRegex(libs.LibError, "cloned from another URL"):
            self.sync()

    def test_not_a_checkout(self):
        r = self.remote("a")
        os.makedirs(self.checkout("a"))
        self.manifest(("a", r))
        with self.assertRaisesRegex(libs.LibError, "not a git checkout"):
            self.sync()

    def test_pinned_commit_needs_no_network(self):
        r = self.remote("a")
        sha = git(r, "rev-parse", "HEAD")
        self.manifest(("a", r, sha))
        self.sync()
        shutil.move(r, r + ".gone")  # the remote is unreachable now
        self.sync()
        self.assertEqual(self.head("a"), sha)
        # A branch (or tag) still asks the remote, so this one fails offline.
        self.manifest(("a", r, "master"))
        with self.assertRaises(libs.LibError):
            self.sync()

    def test_short_sha_still_asks_the_remote(self):
        r = self.remote("a")
        sha = git(r, "rev-parse", "HEAD")
        self.manifest(("a", r, sha[:12]))
        self.sync()
        shutil.move(r, r + ".gone")
        with self.assertRaises(libs.LibError):
            self.sync()


class LocalWork(Base):
    def setUp(self):
        super().setUp()
        self.r = self.remote("a")
        git(self.r, "tag", "v1")
        self.put(self.r, "src/a.c", "int a_z;\n")
        self.v2 = self.commit(self.r)
        git(self.r, "tag", "v2")
        self.manifest(("a", self.r, "v1"))
        self.sync()
        self.manifest(("a", self.r, "v2"))

    def test_uncommitted_changes_stop_the_move(self):
        self.put(self.checkout("a"), "src/a.c", "int mine;\n")
        with self.assertRaisesRegex(libs.LibError, "uncommitted"):
            self.sync()
        with open(os.path.join(self.checkout("a"), "src/a.c")) as f:
            self.assertIn("mine", f.read())

    def test_unpushed_commits_stop_the_move(self):
        self.put(self.checkout("a"), "src/new.c", "int n;\n")
        self.commit(self.checkout("a"))
        with self.assertRaisesRegex(libs.LibError, "not pushed"):
            self.sync()

    def test_local_commits_stay_with_the_same_ref(self):
        self.manifest(("a", self.r, "v1"))
        self.put(self.checkout("a"), "src/new.c", "int n;\n")
        mine = self.commit(self.checkout("a"))
        self.sync()
        self.assertEqual(self.head("a"), mine)

    def test_clean_move(self):
        self.sync()
        self.assertEqual(self.head("a"), self.v2)

    def test_symlink_is_left_alone(self):
        shutil.rmtree(self.checkout("a"))
        elsewhere = self.remote("elsewhere")
        os.symlink(elsewhere, self.checkout("a"))
        self.sync()
        self.assertTrue(os.path.islink(self.checkout("a")))


class Dependencies(Base):
    def test_dependency_is_fetched(self):
        leaf = self.remote("leaf")
        top = self.remote("top", deps=[("leaf", leaf, "")])
        self.manifest(("top", top))
        t, _ = self.sync()
        self.assertEqual([l.name for l in t.walk()], ["top", "leaf"])
        self.assertTrue(os.path.isdir(self.checkout("leaf")))

    def test_diamond_with_same_version(self):
        leaf = self.remote("leaf")
        a = self.remote("a", deps=[("leaf", leaf, "")])
        b = self.remote("b", deps=[("leaf", leaf, "")])
        self.manifest(("a", a), ("b", b))
        t, err = self.sync()
        self.assertEqual(sorted(l.name for l in t.walk()), ["a", "b", "leaf"])
        self.assertEqual(err, "")

    def test_two_versions_of_a_transitive_library(self):
        leaf = self.remote("leaf")
        git(leaf, "tag", "v1")
        a = self.remote("a", deps=[("leaf", leaf, "v1")])
        b = self.remote("b", deps=[("leaf", leaf, "")])
        self.manifest(("a", a), ("b", b))
        with self.assertRaisesRegex(libs.LibError, "two versions of 'leaf'"):
            self.sync()

    def test_project_line_wins_and_warns(self):
        leaf = self.remote("leaf")
        git(leaf, "tag", "v1")
        a = self.remote("a", deps=[("leaf", leaf, "v1")])
        self.manifest(("a", a), ("leaf", leaf))
        t, err = self.sync()
        self.assertIn("the project's line wins", err)
        self.assertIn("'leaf'", err)
        self.assertEqual(len(t.notes), 1)

    def test_project_line_same_version_is_silent(self):
        leaf = self.remote("leaf")
        a = self.remote("a", deps=[("leaf", leaf, "")])
        self.manifest(("a", a), ("leaf", leaf))
        self.assertEqual(self.sync()[1], "")

    def test_cycle_terminates(self):
        a = os.path.join(self.tmp, "remotes", "a")
        b = self.remote("b", deps=[("a", a, "")])
        self.remote("a", deps=[("b", b, "")])
        self.manifest(("a", a))
        t, _ = self.sync()
        self.assertEqual(sorted(l.name for l in t.walk()), ["a", "b"])

    def test_chain(self):
        prev = None
        for name in ("d", "c", "b", "a"):
            prev = self.remote(name, deps=[(p, prev_url, "") for p, prev_url in ([prev] if prev else [])])
            prev = (name, prev)
        self.manifest(("a", prev[1]))
        t, _ = self.sync()
        self.assertEqual([l.name for l in t.walk()], ["a", "b", "c", "d"])


class Check(Base):
    def project_tree(self):
        """A fake template tree with headers on the include path."""
        for rel, names in {"include": ["fw.h"], "chip/stm32f0": ["chip.h"], "boards/b1": ["board.h"],
                           "drivers": ["gpio.h"], "app": ["config.h"],
                           "vendor/CMSIS_6/CMSIS/Core/Include": ["core_cm4.h"],
                           "vendor/cmsis-device-f0/Include": ["stm32f0xx.h"]}.items():
            for n in names:
                self.put(self.proj, f"{rel}/{n}", "")

    def check(self, *entries):
        self.manifest(*entries)
        self.sync()
        self.tree().check()

    def test_ok(self):
        self.project_tree()
        self.check(("a", self.remote("a")))

    def test_not_fetched(self):
        self.manifest(("a", self.remote("a")))
        with self.assertRaisesRegex(libs.LibError, "not fetched"):
            self.tree().check()

    def test_ref_changed_without_sync(self):
        r = self.remote("a")
        git(r, "tag", "v1")
        self.check(("a", r))
        self.manifest(("a", r, "v1"))
        with self.assertRaisesRegex(libs.LibError, "not what was fetched"):
            self.tree().check()

    def test_missing_main_header(self):
        with self.assertRaisesRegex(libs.LibError, r"no include/a\.h"):
            self.check(("a", self.remote("a", header=False)))

    def test_header_clashes_with_template(self):
        self.project_tree()
        for rel in ("fw.h", "chip.h", "board.h", "gpio.h", "config.h", "core_cm4.h", "stm32f0xx.h"):
            with self.subTest(header=rel):
                shutil.rmtree(os.path.join(self.tmp, "remotes"), ignore_errors=True)
                shutil.rmtree(os.path.join(self.proj, "libs"), ignore_errors=True)
                r = self.remote("a", files={f"include/{rel}": ""})
                with self.assertRaisesRegex(libs.LibError, f"header '{rel}' clashes"):
                    self.check(("a", r))

    def test_header_clash_names_the_directory(self):
        self.project_tree()
        r = self.remote("a", files={"include/chip.h": ""})
        with self.assertRaisesRegex(libs.LibError, "chip/stm32f0"):
            self.check(("a", r))

    def test_header_clash_between_libraries(self):
        a = self.remote("a", files={"include/shared.h": ""})
        b = self.remote("b", files={"include/shared.h": ""})
        with self.assertRaisesRegex(libs.LibError, "clashes with the one in library 'a'"):
            self.check(("a", a), ("b", b))

    def test_submodule_not_fetched(self):
        sub = self.remote("sub")
        top = self.remote("top")
        git(top, "submodule", "add", "--quiet", sub, "src/sub")
        self.commit(top)
        self.check(("top", top))  # sync initialises it
        self.assertTrue(os.path.isfile(os.path.join(self.checkout("top"), "src/sub/src/sub.c")))
        git(self.checkout("top"), "submodule", "deinit", "--force", "--all")
        with self.assertRaisesRegex(libs.LibError, "submodules that are not fetched"):
            self.tree().check()

    def test_board_limit(self):
        r = self.remote("a", files={"fw.boards": "# c\nb1\n"})
        self.manifest(("a", r))
        self.sync()
        t = self.tree()
        t.check("b1")
        with self.assertRaisesRegex(libs.LibError, "library 'a' needs board b1"):
            t.check("b2")
        self.assertIsNone(t.refusal("b1"))


class Worlds(Base):
    """TrustZone: fw.worlds in a library, world= in fw.libs."""
    def lib(self, name, worlds=None, deps=(), **kw):
        files = {"fw.worlds": worlds} if worlds is not None else {}
        return self.remote(name, deps=deps, files=files, **kw)

    def vars(self, tz):
        self.sync()
        return self.tree().make_vars(tz)

    def parse(self, text):
        p = os.path.join(self.tmp, "m")
        with open(p, "w") as f:
            f.write(text)
        return libs.parse(p)

    def test_world_word(self):
        got = self.parse("a u v1 world=secure\nb u world=both\nc u world=nonsecure v2\nd u\n")
        self.assertEqual([l.worlds for l in got],
                         [frozenset(["secure"]), frozenset(["nonsecure", "secure"]),
                          frozenset(["nonsecure"]), None])
        self.assertEqual(got[2].ref, "v2")

    def test_world_word_rejects(self):
        for bad in ("a u world=x", "a u world=", "a u world=secure world=both", "a world=secure"):
            with self.subTest(bad=bad), self.assertRaises(libs.LibError):
                self.parse(bad + "\n")

    def test_worlds_file(self):
        p = os.path.join(self.tmp, "w")
        self.assertEqual(libs.parse_worlds(p), ["nonsecure"])
        with open(p, "w") as f:
            f.write("# c\nsecure\nsecure  # again\n")
        self.assertEqual(libs.parse_worlds(p), ["secure"])
        with open(p, "w") as f:
            f.write("trusted\n")
        with self.assertRaises(libs.LibError):
            libs.parse_worlds(p)

    def test_default_is_nonsecure(self):
        self.manifest(("a", self.lib("a")))
        for tz in (0, 1):
            v = self.vars(tz)
            self.assertIn("src:libs/a/src/a.c", v)
            self.assertFalse([w for w in v if w.startswith(("ssrc:", "sinc:"))])

    def test_secure_only_library_goes_to_the_secure_image(self):
        self.manifest(("a", self.lib("a", "secure\n")))
        v = self.vars(1)
        self.assertIn("ssrc:libs/a/src/a.c", v)
        self.assertIn("sinc:libs/a/include", v)
        self.assertFalse([w for w in v if w.startswith(("src:", "inc:"))])
        with self.assertRaisesRegex(libs.LibError, "only runs in the secure world"):
            self.tree().make_vars(0)
        with self.assertRaisesRegex(libs.LibError, "only runs in the secure world"):
            self.tree().check("b", 0)
        self.tree().check("b", 1)
        self.tree().check("b")  # no TZ given: only the worlds are validated

    def test_both(self):
        self.manifest(("a", self.lib("a", "nonsecure\nsecure\n"), "world=both"))
        v = self.vars(1)
        self.assertIn("src:libs/a/src/a.c", v)
        self.assertIn("ssrc:libs/a/src/a.c", v)
        self.assertEqual(self.tree().make_vars(0), [w for w in v if w.startswith(("src:", "inc:"))])

    def test_two_worlds_listed_goes_nonsecure_by_default(self):
        self.manifest(("a", self.lib("a", "secure\nnonsecure\n")))
        v = self.vars(1)
        self.assertIn("src:libs/a/src/a.c", v)
        self.assertFalse([w for w in v if w.startswith("ssrc:")])

    def test_unlisted_world_is_refused(self):
        self.manifest(("a", self.lib("a"), "world=secure"))
        self.sync()
        for tz in (0, 1):
            with self.assertRaisesRegex(libs.LibError, "library 'a' is to be built for the secure "
                                                       "world .*fw.worlds lists only: nonsecure"):
                self.tree().make_vars(tz)
        with self.assertRaisesRegex(libs.LibError, "fw.worlds"):
            self.tree().check()
        r = self.lib("b", "secure\n")
        self.manifest(("b", r, "world=nonsecure"))
        self.sync()
        with self.assertRaisesRegex(libs.LibError, "nonsecure world"):
            self.tree().make_vars(1)

    def test_dependency_follows_its_dependent(self):
        dep = self.lib("dep")
        top = self.lib("top", "secure\n", deps=[("dep", dep, "")])
        self.manifest(("top", top))
        self.sync()
        with self.assertRaisesRegex(libs.LibError, "library 'dep' .*secure world \\(needed by 'top'\\)"):
            self.tree().make_vars(1)
        # the dependent's own line may choose another world for it
        dep2 = self.lib("dep2", "secure\n")
        top2 = self.lib("top2", "secure\n", deps=[("dep2", dep2, "")])
        self.manifest(("top2", top2))
        v = self.vars(1)
        self.assertIn("ssrc:libs/dep2/src/dep2.c", v)
        self.assertIn("ssrc:libs/top2/src/top2.c", v)

    def test_explicit_world_of_a_dependency(self):
        dep = self.lib("dep")
        top = self.lib("top", "secure\n", deps=[("dep", dep, "world=nonsecure")])
        self.manifest(("top", top))
        v = self.vars(1)
        self.assertIn("src:libs/dep/src/dep.c", v)
        self.assertIn("ssrc:libs/top/src/top.c", v)
        self.assertNotIn("ssrc:libs/dep/src/dep.c", v)

    def test_host_builds_take_everything(self):
        self.manifest(("a", self.lib("a", "secure\n")))
        self.sync()
        self.assertIn("src:libs/a/src/a.c", self.tree().make_vars(None))


class Submodules(Base):
    def test_sync_initialises_and_follows(self):
        sub = self.remote("sub")
        top = self.remote("top")
        git(top, "submodule", "add", "--quiet", sub, "src/sub")
        self.commit(top)
        git(top, "tag", "v1")
        self.manifest(("top", top, "v1"))
        self.sync()
        inner = os.path.join(self.checkout("top"), "src/sub/src/sub.c")
        self.assertTrue(os.path.isfile(inner))
        # a second sync with everything in place is a no-op, and leaves it clean
        self.sync()
        self.assertEqual(git(self.checkout("top"), "status", "--porcelain"), "")
        # the files are compiled like the library's own
        self.assertIn("src:" + os.path.relpath(inner, self.proj), self.tree().make_vars())

    def test_missing_submodule_remote_is_an_error(self):
        sub = self.remote("sub")
        top = self.remote("top")
        git(top, "submodule", "add", "--quiet", sub, "src/sub")
        self.commit(top)
        shutil.move(sub, sub + ".gone")
        self.manifest(("top", top))
        with self.assertRaises(libs.LibError):
            self.sync()


class Files(Base):
    def test_make_vars(self):
        r = self.remote("a", files={"src/deep/x.c": "", "src/n.txt": "", "src/x.h": ""})
        self.manifest(("a", r))
        self.sync()
        words = self.tree().make_vars()
        self.assertEqual(words[0], "inc:libs/a/include")
        self.assertEqual(sorted(w for w in words if w.startswith("src:")),
                         ["src:libs/a/src/a.c", "src:libs/a/src/deep/x.c"])

    def test_make_vars_before_sync_is_empty(self):
        self.manifest(("a", self.remote("a")))
        self.assertEqual(self.tree().make_vars(), [])


class Undeclared(Base):
    def lib(self, header, src_header=None, ):
        files = {"include/a.h": header}
        if src_header is not None:
            files["src/internal.h"] = src_header
        r = self.remote("a", files=files)
        self.manifest(("a", r))
        self.sync()
        t = self.tree()
        return t, t.walk()[0]

    def test_declared_and_missing(self):
        t, lib = self.lib("void a_f(void);\n")
        self.assertEqual(t.undeclared(lib, ["a_f", "a_g"]), ["a_g"])

    def test_declared_through_an_included_header(self):
        r = self.remote("a", files={"include/a.h": '#include "a/more.h"\n',
                                    "include/a/more.h": "int a_g(int);\n"})
        self.manifest(("a", r))
        self.sync()
        t = self.tree()
        self.assertEqual(t.undeclared(t.walk()[0], ["a_g"]), [])

    def test_internal_header_under_src(self):
        t, lib = self.lib("void a_f(void);\n", "void a_inner(void);\n")
        self.assertEqual(t.undeclared(lib, ["a_inner"]), [])

    def test_comment_does_not_declare(self):
        t, lib = self.lib("/* a_g(void) */\n// a_h(void)\nvoid a_f(void);\n")
        self.assertEqual(t.undeclared(lib, ["a_g", "a_h"]), ["a_g", "a_h"])

    def test_handlers_are_exempt(self):
        t, lib = self.lib("void a_f(void);\n")
        self.assertEqual(t.undeclared(lib, ["TIM2_IRQHandler", "SysTick_Handler"]), [])


if __name__ == "__main__":
    unittest.main()

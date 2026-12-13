"""docs.py - documentation for projects and libraries. Used by './fw docs'.

Both keep Markdown in docs/ and export it to docs/html/. A library also has
docs/API.md, generated from include/<name>.h, so the comments in the header are
the reference documentation. A project's export includes its libraries' docs.

The export uses markdown-it-py (CommonMark plus tables) from the project's
.venv; everything else here is standard library. Raw HTML is shown as text:
library documentation is someone else's content.

usage (with .venv's python): docs.py <project or library directory>
"""
import html
import os
import posixpath
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))  # also under -I
import libs  # noqa: E402

OUT = os.path.join("docs", "html")
MARKER = ".fw-docs"  # says docs/html is ours to delete
ASSETS = (".png", ".jpg", ".jpeg", ".gif", ".svg", ".webp", ".pdf")


class DocsError(Exception):
    pass


def is_library(path):
    name = os.path.basename(os.path.abspath(path))
    return os.path.isfile(os.path.join(path, "include", name + ".h")) \
        and not os.path.isdir(os.path.join(path, "boards"))


def inside(path, top):
    """False for a symlink that leads out of the repository it came from."""
    return os.path.realpath(path).startswith(os.path.realpath(top) + os.sep)


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write(text)


# ------------------------------------------------------- header -> API.md ----
TOKEN = re.compile(r"""
      (?P<comment>/\*.*?\*/|//[^\n]*)
    | (?P<directive>^[ \t]*\#(?:\\\n|/\*.*?\*/|[^\n])*)
    | (?P<string>"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*')
    | (?P<punct>[{};()])
    | (?P<text>[^/{};()"'\#\n]+|.)
    | (?P<newline>\n)
""", re.S | re.M | re.X)


def comment_text(raw):
    """A C comment as Markdown; indented lines (examples) become code blocks."""
    if raw.startswith("//"):
        lines = [l.strip()[2:] for l in raw.splitlines()]
    else:
        lines = [re.sub(r"^\s*\*(?!\*)", "", l) for l in raw[2:-2].splitlines()]
    lines = [l[1:] if l.startswith(" ") else l for l in lines]
    out, code = [], []
    for line in lines + [None]:  # None flushes a final code block
        if line is not None and line.startswith("  ") and (code or not out or not out[-1]):
            code.append(line)
        elif code and line is not None and not line.strip():
            code.append("")
        else:
            if code:
                while not code[-1]:
                    code.pop()
                pad = min(len(l) - len(l.lstrip()) for l in code if l)
                out += ["```c"] + [l[pad:] for l in code] + ["```", ""]
                code = []
            out.append((line or "").rstrip())
    return "\n".join(out).strip()


class Header:
    """The documented things a public header declares."""

    def __init__(self, path):
        self.intro = ""
        self.functions, self.macros, self.types, self.settings = [], [], [], []
        self._scan(read(path))

    def _scan(self, source):
        comment, newlines, stmt, depth, braces = "", 0, "", 0, 0
        last, setting_doc, first = None, "", True
        for m in TOKEN.finditer(source.replace("\r", "")):
            kind, tok = m.lastgroup, m.group()
            if kind == "newline":
                newlines += 1
                if stmt:
                    stmt += " " if not braces else "\n"
                elif newlines > 1:
                    if first and comment:
                        self.intro, comment, first = comment, "", False
                    comment, last = "", None  # a blank line detaches a comment
                continue
            if kind == "comment":
                if stmt:
                    continue
                text = comment_text(tok)
                if last is not None and not newlines:  # trailing: int x(void); /* ... */
                    last[2] = last[2] or text
                    continue
                joined = tok.startswith("//") and comment and newlines <= 1
                comment = comment + "\n" + text if joined else text
                newlines = 0
                continue
            if kind == "directive" and not stmt:
                if first and comment:
                    self.intro, comment = comment, ""
                first = False
                line = re.sub(r"/\*.*?\*/|//[^\n]*", " ", tok, flags=re.S).strip()
                if re.match(r"#\s*ifndef\s+CFG_", line):
                    setting_doc, comment = comment, ""
                    continue
                d = re.match(r"#\s*define\s+(\w+)(\([^)]*\))?\s*(.*)", line, re.S)
                last = None
                if d and d[1].startswith("CFG_"):
                    last = [d[1], d[3].strip(), setting_doc or comment]
                    self.settings.append(last)
                elif d and d[2] and not d[1].endswith("_"):
                    last = [d[1], f"#define {d[1]}{d[2]}", comment]
                    self.macros.append(last)
                comment, setting_doc, newlines = "", "", 0
                continue
            if not stmt:
                if not tok.strip() or tok == "}":
                    continue  # also the closing brace of extern "C"
                newlines, last = 0, None
            stmt += tok
            if tok == "(":
                depth += 1
            elif tok == ")":
                depth -= 1
            elif tok == "{":
                if re.match(r'\s*extern\s*"C"\s*\{$', stmt):
                    stmt = ""
                    continue
                braces += 1
            elif tok == "}":
                braces -= 1
                head = stmt.split("{", 1)[0]
                if not braces and "(" in head and not re.match(r"\s*(typedef|struct|enum|union)\b", head):
                    last = self._declaration(head, comment)  # inline function
                    stmt, comment = "", ""
            elif tok == ";" and not depth and not braces:
                last = self._declaration(stmt[:-1], comment)
                stmt, comment = "", ""
        if first and comment:
            self.intro = comment

    def _declaration(self, stmt, comment):
        code = re.sub(r"__attribute__\s*\(\(.*?\)\)", "", stmt, flags=re.S).strip()
        t = re.match(r"(typedef\b|(?:enum|struct|union)\b(?=[^(]*\{))", code)
        if t:
            names = re.findall(r"\(\s*\*\s*(\w+)\s*\)", code) if "{" not in code else []
            names = names or re.findall(r"\}\s*(\w+)\s*$", code) \
                or re.findall(r"^(?:enum|struct|union)\s+(\w+)", code) or re.findall(r"(\w+)\s*$", code)
            entry, group = [names[0] if names else "?", code + ";", comment], self.types
        else:
            f = re.match(r"[\w\s\*]*?[\w\*][\s\*]+\(?\s*(\w+)\s*\)?\s*\(", code)
            if not f or "=" in code.split("(", 1)[0]:
                return None  # a variable or a static assertion
            entry, group = [f[1], re.sub(r"\s+", " ", code) + ";", comment], self.functions
        group.append(entry)
        return entry


def api_markdown(lib_dir):
    name = os.path.basename(os.path.abspath(lib_dir))
    include = os.path.join(lib_dir, "include")
    queue = [os.path.join(include, name + ".h")]
    headers, seen = [], set()
    for path in queue:  # grows while we iterate
        path = os.path.normpath(path)
        if path in seen or not os.path.isfile(path) or not inside(path, lib_dir):
            continue
        seen.add(path)
        headers.append(Header(path))
        queue += [os.path.join(include, n) for n in
                  re.findall(r'^\s*#\s*include\s*"([^"]+)"', read(path), re.M)]
    if not headers:
        raise DocsError(f"{lib_dir} has no include/{name}.h")

    out = [f"# {name} API", "",
           f"<!-- Generated by './fw docs' from include/{name}.h: edit the comments there. -->"]
    if headers[0].intro:
        out += ["", re.sub(rf"^{re.escape(name)}\.h\s*-\s*", "", headers[0].intro)]
    for title, attr in (("Functions", "functions"), ("Macros", "macros"), ("Types", "types")):
        entries = [e for h in headers for e in getattr(h, attr)]
        if entries:
            out += ["", f"## {title}"]
        for ident, code, doc in entries:
            out += ["", f"### {ident}", "", "```c", code, "```"] + (["", doc] if doc else [])
    settings = [e for h in headers for e in h.settings]
    if settings:
        out += ["", "## Settings", "", "Set these in `app/config.h`.", "",
                "| Name | Default | Description |", "|---|---|---|"]
        for ident, value, doc in settings:
            cells = [f"`{ident}`", f"`{value}`", " ".join(doc.split())]
            out.append("| " + " | ".join(c.replace("|", "\\|") for c in cells) + " |")
    return "\n".join(out) + "\n"


# --------------------------------------------------------- Markdown -> HTML --
def converter():
    from markdown_it import MarkdownIt  # in .venv: only the export needs it

    # html=False: raw HTML is escaped. The default link check already refuses
    # javascript:, vbscript:, file: and data: (other than images) URLs.
    return MarkdownIt("commonmark", {"html": False}).enable("table")


def markdown_to_html(md, text):
    tokens = md.parse(text)
    seen = {}
    for i, token in enumerate(tokens):
        if token.type == "heading_open":  # anchors, as git hosts make them
            words = tokens[i + 1].content.lower()
            slug = re.sub(r"[^\w\- ]", "", words).replace(" ", "-") or "section"
            seen[slug] = seen.get(slug, -1) + 1
            token.attrSet("id", f"{slug}-{seen[slug]}" if seen[slug] else slug)
        for child in token.children or ():
            href = child.attrGet("href") if child.type == "link_open" else None
            if href and not re.match(r"[A-Za-z][\w+.-]*:", href):  # between our own pages
                child.attrSet("href", re.sub(r"\.md(?=#|$)", ".html", href))
    return md.renderer.render(tokens, md.options, {})


# ------------------------------------------------------------------- export --
PAGE = """<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>{title}</title>
<style>
:root {{ color-scheme: light dark; }}
body {{ margin: 0; font: 16px/1.55 system-ui, sans-serif; display: flex; flex-wrap: wrap; }}
nav {{ flex: 0 0 14rem; padding: 1.5rem; font-size: .9rem; }}
nav ul {{ list-style: none; padding: 0; }}
main {{ flex: 1 1 30rem; min-width: 0; max-width: 52rem; padding: 1.5rem 2rem; }}
pre, code {{ font-family: ui-monospace, monospace; font-size: .92em; }}
pre {{ overflow-x: auto; padding: .8rem; background: #8881; border-radius: 4px; }}
table {{ display: block; overflow-x: auto; border-collapse: collapse; }}
th, td {{ border: 1px solid #8886; padding: .3rem .7rem; text-align: left; }}
img {{ max-width: 100%; }}
blockquote {{ margin-left: 0; padding-left: 1rem; border-left: 3px solid #8886; }}
</style>
</head>
<body>
<nav>{nav}</nav>
<main>
{body}
</main>
</body>
</html>
"""


class Page:
    def __init__(self, out, text, fallback):
        self.out = out  # path below docs/html, with '/'
        self.text = text
        title = re.search(r"^#\s+(.+?)\s*#*$", text, re.M)
        self.title = re.sub(r"[`*]", "", title[1]) if title else fallback


def collect(repo, prefix):
    """Pages and asset files under <repo>/docs."""
    pages, assets = [], []
    top = os.path.join(repo, "docs")
    if not os.path.isdir(top) or not inside(top, repo):
        return pages, assets
    for base, dirs, names in os.walk(top):
        dirs[:] = sorted(d for d in dirs if os.path.join(base, d) != os.path.join(repo, OUT))
        for name in sorted(names, key=lambda f: (f != "index.md", f == "API.md", f)):
            src = os.path.join(base, name)
            if not inside(src, repo):
                continue
            rel = os.path.relpath(src, top).replace(os.sep, "/")
            if name.endswith(".md"):
                pages.append(Page(prefix + rel[:-3] + ".html", read(src), name[:-3]))
            elif name.lower().endswith(ASSETS):
                assets.append((src, prefix + rel))
    return pages, assets


def sections_of(title, pages, prefix=""):
    """Menu sections: the folder's own pages, then one per subfolder."""
    folders = {}
    for page in pages:
        folders.setdefault(posixpath.dirname(page.out[len(prefix):]), []).append(page)
    out = []
    for folder, group in sorted(folders.items()):
        group.sort(key=lambda p: posixpath.basename(p.out) != "index.html")
        index = group[0] if posixpath.basename(group[0].out) == "index.html" else None
        name = title if not folder else index.title if index else folder
        out.append((name if not folder else f"{title}: {name}", group))
    return out


def export(root):
    """docs/ (plus the libraries') to docs/html/. Returns the index page."""
    root = os.path.abspath(root)
    name = os.path.basename(root)
    if not os.path.isfile(os.path.join(root, "docs", "index.md")):
        raise DocsError(f"no docs/index.md in {root}: run './fw docs new'")

    pages, assets = collect(root, "")
    library_sections = []
    if is_library(root):
        pages[:] = [p for p in pages if p.out != "API.html"]
        pages.append(Page("API.html", api_markdown(root), "API"))
    else:
        tree = libs.Tree(root)
        for lib in tree.walk():
            path = tree.path(lib)
            if not os.path.isdir(path):
                raise DocsError(f"library '{lib.name}' is not fetched: run './fw lib sync'")
            prefix = f"libs/{lib.name}/"
            if any(p.out.startswith(prefix) for p in pages):
                raise DocsError(f"docs/{prefix} is where the library's own documentation goes")
            own, extra = collect(path, prefix)
            # Generated here, never written into the checkout: 'lib sync' must stay clean.
            own = [p for p in own if p.out != prefix + "API.html"]
            own.append(Page(prefix + "API.html", api_markdown(path), "API"))
            library_sections += sections_of(lib.name, own, prefix)
            assets += extra

    sections = sections_of(name, pages) + library_sections
    md = converter()
    out = os.path.join(root, OUT)
    if os.path.isdir(out) and os.listdir(out) and not os.path.exists(os.path.join(out, MARKER)):
        raise DocsError(f"{out} was not made by './fw docs'; move it away first")
    shutil.rmtree(out, ignore_errors=True)
    write(os.path.join(out, MARKER), "Generated by './fw docs build'. Deleted on every export.\n")

    for _, group in sections:
        for page in group:
            here = posixpath.dirname(page.out) or "."
            nav = []
            for title, others in sections:
                items = "".join(
                    f'<li><a href="{html.escape(posixpath.relpath(p.out, here))}">'
                    f"{html.escape(p.title)}</a></li>" for p in others)
                nav.append(f"<strong>{html.escape(title)}</strong><ul>{items}</ul>")
            write(os.path.join(out, page.out),
                  PAGE.format(title=html.escape(page.title), nav="".join(nav),
                              body=markdown_to_html(md, page.text)))
    for src, rel in assets:
        os.makedirs(os.path.dirname(os.path.join(out, rel)), exist_ok=True)
        shutil.copyfile(src, os.path.join(out, rel))
    return os.path.join(out, "index.html")


# ----------------------------------------------------------------- skeleton --
PROJECT_INDEX = """# {name}

What this firmware does, in a few lines.

## Hardware

Board, wiring and external parts.

## Build and flash

```sh
./fw lib sync
./fw build
./fw flash
```

## Design

How the application works.
"""

HAL_LINK = """
## Reference

- [Firmware HAL](hal/index.md): the drivers this project is built on.
"""

LIBRARY_INDEX = """# {name}

What this library does, in a few lines.

## Usage

```sh
./fw lib add <url of this repository> --ref <tag>
```

```c
#include "{name}.h"
```

## Wiring

Pins and external parts it needs.

## API

See the [API reference](API.md), generated from `include/{name}.h`.
"""


def skeleton(path):
    """Create whatever is missing under <path>/docs. Never overwrites."""
    path = os.path.abspath(path)
    if not os.path.isdir(path):
        raise DocsError(f"no directory {path}")
    library = is_library(path)
    made = []
    index = os.path.join(path, "docs", "index.md")
    if not os.path.exists(index):
        text = LIBRARY_INDEX if library else PROJECT_INDEX
        text = text.format(name=os.path.basename(path))
        if not library and os.path.isfile(os.path.join(path, "docs", "hal", "index.md")):
            text += HAL_LINK
        write(index, text)
        made.append("docs/index.md")
    if library and update_api(path):
        made.append("docs/API.md")
    ignore = os.path.join(path, ".gitignore")
    have = read(ignore) if os.path.exists(ignore) else ""
    if "docs/html/" not in have.split():
        write(ignore, have + ("\n" if have and not have.endswith("\n") else "") + "docs/html/\n")
    return made


def api_is_current(lib_dir):
    path = os.path.join(lib_dir, "docs", "API.md")
    return os.path.isfile(path) and read(path) == api_markdown(lib_dir)


def update_api(lib_dir):
    """(Re)write a library's docs/API.md; True if it changed."""
    if api_is_current(lib_dir):
        return False
    path = os.path.join(lib_dir, "docs", "API.md")
    if os.path.islink(path) or (os.path.exists(path) and not inside(path, lib_dir)):
        raise DocsError(f"{path} is a link")
    write(path, api_markdown(lib_dir))
    return True


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    try:
        print(export(sys.argv[1]))
    except (DocsError, libs.LibError) as e:
        sys.exit(f"docs: {e}")

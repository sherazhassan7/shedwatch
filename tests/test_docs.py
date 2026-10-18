"""Documentation integrity: links, cross-references and the headline figures.

Markdown files, and the markdown cells of the notebooks, are read as text.
The checks are:

* every relative link and image target exists, and every anchor names a heading;
* every plain-text reference of the form ``path.md §N``, ``path.md, *Section*``
  or ``path.md, "Section"`` names an existing file and a heading in it;
* every ``notebook NN, section M`` reference names a numbered heading in that notebook;
* the reported headline figures are stated the same way wherever they appear.
"""

from __future__ import annotations

import json
import os
import re
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
SKIP_DIRS = {".git", ".pio", ".venv", "venv", ".pytest_cache", "__pycache__", ".ipynb_checkpoints"}

FENCE = re.compile(r"^(```|~~~).*?^\1[ \t]*$", re.MULTILINE | re.DOTALL)
INLINE_CODE = re.compile(r"`[^`\n]*`")
LINK = re.compile(r"!?\[[^\]]*\]\(\s*([^)\s]+)(?:\s+\"[^\"]*\")?\s*\)")
HEADING = re.compile(r"^(#{1,6})[ \t]+(.+?)[ \t]*#*[ \t]*$", re.MULTILINE)
PATH = r"(?P<path>[A-Za-z0-9_./-]+\.(?:md|ipynb|cff))"
REF_SECTION_NUMBER = re.compile(PATH + r"[ \t]*§[ \t]*(?P<num>\d+(?:\.\d+)*)")
REF_SECTION_TITLE = re.compile(PATH + r",[ \t]*(?:\*(?P<em>[^*\n]+)\*|\"(?P<quoted>[^\"\n]+)\")")
REF_NOTEBOOK = re.compile(r"[Nn]otebook (?P<nb>0[1-5]),? sections? (?P<sec>\d+)")


def _walk(suffix: str) -> list[Path]:
    found = []
    for dirpath, dirnames, filenames in os.walk(ROOT):
        dirnames[:] = sorted(d for d in dirnames if d not in SKIP_DIRS)
        found += [Path(dirpath) / f for f in sorted(filenames) if f.endswith(suffix)]
    return found


MARKDOWN_FILES = _walk(".md")
NOTEBOOKS = _walk(".ipynb")


def _notebook_markdown(path: Path) -> str:
    nb = json.loads(path.read_text(encoding="utf-8"))
    return "\n\n".join("".join(c["source"]) for c in nb["cells"] if c["cell_type"] == "markdown")


def _text(path: Path) -> str:
    if path.suffix == ".ipynb":
        return _notebook_markdown(path)
    return path.read_text(encoding="utf-8")


def _prose(text: str) -> str:
    """Text without fenced code blocks or inline code."""
    return INLINE_CODE.sub("", FENCE.sub("", text))


def _headings(path: Path) -> list[str]:
    return [m.group(2) for m in HEADING.finditer(FENCE.sub("", _text(path)))]


def _slug(heading: str) -> str:
    """GitHub's anchor for a heading: lower case, punctuation dropped, spaces to hyphens."""
    text = re.sub(r"[`*_]", "", heading).strip().lower()
    return re.sub(r"[^\w\- ]", "", text).replace(" ", "-")


def _anchors(path: Path) -> set[str]:
    seen: dict[str, int] = {}
    anchors = set()
    for heading in _headings(path):
        slug = _slug(heading)
        n = seen.get(slug, 0)
        anchors.add(slug if n == 0 else f"{slug}-{n}")
        seen[slug] = n + 1
    return anchors


def _resolve(reference: str, source: Path) -> Path | None:
    """A plain-text path is written from the repository root or from the referring file."""
    for base in (ROOT, source.parent):
        candidate = (base / reference).resolve()
        if candidate.exists():
            return candidate
    return None


def _number_of(heading: str) -> str | None:
    m = re.match(r"(\d+(?:\.\d+)*)\.?\s", heading)
    return m.group(1) if m else None


def _title_of(heading: str) -> str:
    return re.sub(r"^\d+(?:\.\d+)*\.?\s+", "", heading).strip().lower()


def _rel(path: Path) -> str:
    return path.relative_to(ROOT).as_posix()


DOCUMENTS = MARKDOWN_FILES + NOTEBOOKS


@pytest.mark.parametrize("path", MARKDOWN_FILES, ids=_rel)
def test_relative_links_and_anchors_resolve(path: Path):
    problems = []
    for target in LINK.findall(_prose(path.read_text(encoding="utf-8"))):
        if re.match(r"[a-z][a-z0-9+.-]*:", target):  # http:, https:, mailto:
            continue
        file_part, _, anchor = target.partition("#")
        destination = (path.parent / file_part).resolve() if file_part else path
        if not destination.exists():
            problems.append(f"missing target: {target}")
            continue
        if anchor and destination.suffix == ".md" and anchor not in _anchors(destination):
            problems.append(f"missing anchor: {target}")
    assert not problems, problems


@pytest.mark.parametrize("path", DOCUMENTS, ids=_rel)
def test_section_references_resolve(path: Path):
    # Inline code holds templates such as `file.md §N`; fenced blocks are kept,
    # because diagrams in them carry real references.
    text = INLINE_CODE.sub("", _text(path))
    problems = []
    for m in REF_SECTION_NUMBER.finditer(text):
        target = _resolve(m["path"], path)
        if target is None:
            problems.append(f"missing file: {m.group(0)}")
        elif m["num"] not in {_number_of(h) for h in _headings(target)}:
            problems.append(f"no section {m['num']} in {_rel(target)}: {m.group(0)}")
    for m in REF_SECTION_TITLE.finditer(text):
        target = _resolve(m["path"], path)
        title = (m["em"] or m["quoted"]).strip().lower()
        if target is None:
            problems.append(f"missing file: {m.group(0)}")
        elif not any(_title_of(h).startswith(title) for h in _headings(target)):
            problems.append(f"no section '{title}' in {_rel(target)}: {m.group(0)}")
    for m in REF_NOTEBOOK.finditer(text):
        (notebook,) = (ROOT / "analysis").glob(f"{m['nb']}_*.ipynb")
        if m["sec"] not in {_number_of(h) for h in _headings(notebook)}:
            problems.append(f"no section {m['sec']} in {notebook.name}: {m.group(0)}")
    assert not problems, problems


def test_headline_figures_are_stated_consistently():
    texts = {_rel(p): _text(p) for p in DOCUMENTS}
    problems = []
    for name, text in texts.items():
        for amount in re.findall(r"(?:PKR|\u20a8)[ \u00a0]?([\d,.]+)", text):
            if amount.rstrip(".,") not in {"1,850", "1,858", "394", "510"}:  # reported cost; as-built BOM total, board, enclosure
                problems.append(f"{name}: PKR {amount}")
        for m in re.finditer(r"(\S+) 1,?100 (?:reported )?(?:voltage )?sags", text):
            if m.group(1).lower().strip("\"'(*_[") not in {"approximately", "~"}:
                problems.append(f"{name}: {m.group(0)}")
    assert not problems, problems

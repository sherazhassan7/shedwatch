"""Executes the analysis notebooks in order, in place.

    python analysis/run_notebooks.py           # all notebooks, 01 to 05
    python analysis/run_notebooks.py 03 05     # selected, by number prefix

Each notebook runs top to bottom in a fresh kernel, with analysis/ as the
working directory, and rewrites its figures in analysis/figures/. Execution
stops at the first notebook that raises an error; that notebook is left
unchanged on disk. Per-cell execution timestamps are removed, so re-running
a notebook changes the file only when its outputs change.
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

import nbformat
from nbclient import NotebookClient
from nbclient.exceptions import CellExecutionError

HERE = Path(__file__).resolve().parent


def select_notebooks(prefixes: list[str]) -> list[Path]:
    paths = sorted(HERE.glob("[0-9][0-9]_*.ipynb"))
    if prefixes:
        paths = [p for p in paths if any(p.name.startswith(prefix) for prefix in prefixes)]
    return paths


def execute(path: Path, timeout_s: int) -> None:
    nb = nbformat.read(path, as_version=4)
    client = NotebookClient(nb, timeout=timeout_s, resources={"metadata": {"path": str(HERE)}})
    client.execute()
    for cell in nb.cells:
        cell.metadata.pop("execution", None)
    nbformat.validate(nb)
    nbformat.write(nb, path)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description="Execute the Shedwatch analysis notebooks in place.")
    parser.add_argument("prefixes", nargs="*", help="notebook number prefixes, e.g. 01 03 (default: all)")
    parser.add_argument("--timeout", type=int, default=600, help="per-cell timeout in seconds (default 600)")
    args = parser.parse_args(argv)

    paths = select_notebooks(args.prefixes)
    if not paths:
        print("no matching notebooks", file=sys.stderr)
        return 2
    for path in paths:
        print(f"executing {path.name}", flush=True)
        try:
            execute(path, args.timeout)
        except CellExecutionError as exc:
            print(f"{path.name} failed; file left unchanged.\n{exc}", file=sys.stderr)
            return 1
    print(f"done: {len(paths)} notebook(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())

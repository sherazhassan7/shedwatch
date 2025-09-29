"""Shared fixtures for the Python test suite.

The tests exercise the analysis package (analysis/shedwatch_analysis) and the
data files. They do not touch hardware; firmware unit tests live in
firmware/test/ and run with PlatformIO (see tests/README.md).
"""

from __future__ import annotations

import sys
from pathlib import Path

import pytest

REPO_ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(REPO_ROOT / "analysis"))

from shedwatch_analysis import io  # noqa: E402


@pytest.fixture(scope="session")
def repo_root() -> Path:
    return REPO_ROOT


@pytest.fixture(scope="session")
def synthetic():
    """The synthetic demonstration dataset (data/synthetic/), loaded once."""
    return io.load_dataset("synthetic")

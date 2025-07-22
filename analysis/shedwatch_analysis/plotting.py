"""Consistent Matplotlib styling for Shedwatch figures.

Colour follows the entity, never its rank: each feeder keeps the same
categorical slot in every figure. The slot order is the validated reference
palette (blue, orange, aqua, yellow, magenta, green, violet, red); scatter-type
figures should show at most three feeders at once. Every figure built from
synthetic data carries an on-figure label so it cannot travel without it.
"""

from __future__ import annotations

from pathlib import Path

import matplotlib as mpl
import matplotlib.pyplot as plt

FIGURE_DIR = Path(__file__).resolve().parents[1] / "figures"

CATEGORICAL = ["#257de0", "#f47230", "#00b894", "#f2a600", "#ee7fac", "#008a17", "#6a4ce2", "#ec4647"]
SEQUENTIAL_BLUE = ["#cce3fd", "#9dc8f7", "#6aabf1", "#338ced", "#2370cd", "#1757ac", "#0e3d7e"]
INK = "#191919"
INK_SECONDARY = "#666666"
GRID = "#e7e7e7"
AXIS = "#c2c2c2"
NEUTRAL = "#9c9c9c"
SURFACE = "#ffffff"

SYNTHETIC_LABEL = "ILLUSTRATIVE: SYNTHETIC DATA, NOT FIELD OBSERVATIONS"


def apply_style() -> None:
    mpl.rcParams.update(
        {
            "figure.facecolor": SURFACE,
            "axes.facecolor": SURFACE,
            "axes.edgecolor": AXIS,
            "axes.linewidth": 0.8,
            "axes.labelcolor": INK_SECONDARY,
            "axes.titlecolor": INK,
            "axes.titlesize": 11,
            "axes.titleweight": "bold",
            "axes.titlelocation": "left",
            "axes.labelsize": 9.5,
            "axes.grid": True,
            "axes.axisbelow": True,
            "axes.spines.top": False,
            "axes.spines.right": False,
            "grid.color": GRID,
            "grid.linewidth": 0.7,
            "grid.linestyle": "-",
            "xtick.color": INK_SECONDARY,
            "ytick.color": INK_SECONDARY,
            "xtick.labelsize": 8.5,
            "ytick.labelsize": 8.5,
            "legend.frameon": False,
            "legend.fontsize": 8.5,
            "lines.linewidth": 1.6,
            "lines.solid_capstyle": "round",
            "lines.solid_joinstyle": "round",
            "font.family": "sans-serif",
            "font.sans-serif": ["Helvetica Neue", "Helvetica", "Arial", "DejaVu Sans"],
            "savefig.dpi": 160,
            "savefig.bbox": "tight",
            "figure.dpi": 110,
        }
    )


def entity_colors(ids) -> dict[str, str]:
    """Stable colour per entity: sorted identifiers take slots in order."""
    ordered = sorted(set(ids))
    if len(ordered) > len(CATEGORICAL):
        raise ValueError("more than eight entities: fold into 'Other' or use small multiples")
    return {k: CATEGORICAL[i] for i, k in enumerate(ordered)}


def label_synthetic(fig, synthetic: bool) -> None:
    """Stamps the provenance of the data on the figure itself."""
    if synthetic:
        fig.text(0.995, 0.005, SYNTHETIC_LABEL, ha="right", va="bottom", fontsize=7.5,
                 color=INK_SECONDARY, fontweight="bold")


def save(fig, name: str, synthetic: bool) -> Path:
    """Saves under analysis/figures/, prefixing synthetic outputs."""
    FIGURE_DIR.mkdir(parents=True, exist_ok=True)
    stem = f"synthetic_{name}" if synthetic else name
    path = FIGURE_DIR / f"{stem}.png"
    fig.savefig(path)
    return path


def finish(fig, name: str, synthetic: bool, legend_space: float = 0.0) -> Path:
    """Labels, lays out, saves and displays a figure. Captions live in the notebook text.

    `legend_space` reserves that fraction of the figure height at the bottom
    for a figure-level legend placed by the caller above the provenance label.
    """
    label_synthetic(fig, synthetic)
    fig.tight_layout(rect=(0, 0.03 + legend_space, 1, 1))
    path = save(fig, name, synthetic)
    plt.show()
    return path

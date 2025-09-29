"""Calibration fit: coefficient recovery and agreement with the firmware's config keys."""

from __future__ import annotations

import re

import numpy as np
import pytest

from shedwatch_analysis.calibration import fit_calibration

REFERENCE_V = np.array([180.0, 200.0, 215.0, 230.0, 245.0, 260.0])


def test_linear_gain_is_recovered():
    mv = REFERENCE_V / 0.5798
    fit = fit_calibration(REFERENCE_V, mv)
    assert fit.gain_v_per_mv == pytest.approx(0.5798, rel=1e-9)
    assert fit.quadratic_v_per_mv2 == 0.0
    assert fit.max_abs_error_v == pytest.approx(0.0, abs=1e-9)


def test_noise_floor_is_removed_in_quadrature():
    x = REFERENCE_V / 0.5798
    measured = np.sqrt(x**2 + 3.0**2)
    biased = fit_calibration(REFERENCE_V, measured)
    corrected = fit_calibration(REFERENCE_V, measured, noise_floor_mv=3.0)
    assert corrected.gain_v_per_mv == pytest.approx(0.5798, rel=1e-9)
    assert biased.max_abs_error_v > corrected.max_abs_error_v


def test_quadratic_term_is_recovered():
    x = np.linspace(400, 650, 8)
    v = 0.40 * x + 2.0e-5 * x**2
    fit = fit_calibration(v, x, quadratic=True)
    assert fit.gain_v_per_mv == pytest.approx(0.40, rel=1e-6)
    assert fit.quadratic_v_per_mv2 == pytest.approx(2.0e-5, rel=1e-4)


def test_noisy_points_report_their_residuals():
    rng = np.random.default_rng(61000)
    x = REFERENCE_V / 0.5798
    v = REFERENCE_V + rng.normal(0, 0.5, size=REFERENCE_V.size)
    fit = fit_calibration(v, x)
    assert fit.residuals_v.shape == REFERENCE_V.shape
    assert fit.max_abs_error_v == pytest.approx(np.max(np.abs(fit.residuals_v)))
    assert 0 < fit.max_abs_error_pct < 1.0


@pytest.mark.parametrize(
    "v, mv, kwargs",
    [
        ([230.0], [565.0], {}),                       # too few points
        ([200.0, 230.0], [490.0, 565.0], {"quadratic": True}),
        ([0.0, 230.0], [1.0, 565.0], {}),             # non-positive reference
        ([200.0, 230.0], [490.0], {}),                # length mismatch
    ],
)
def test_invalid_inputs_are_rejected(v, mv, kwargs):
    with pytest.raises(ValueError):
        fit_calibration(v, mv, **kwargs)


def test_config_lines_use_keys_the_firmware_accepts(repo_root):
    source = (repo_root / "firmware" / "src" / "settings.cpp").read_text(encoding="utf-8")
    accepted = set(re.findall(r'strcmp\(key, "([a-z0-9_]+)"\)', source))
    fit = fit_calibration(REFERENCE_V, REFERENCE_V / 0.5798)
    keys = {line.split("=", 1)[0] for line in fit.config_lines().splitlines()}
    assert keys <= accepted
    assert keys == {"gain_v_per_mv", "quadratic_v_per_mv2", "noise_floor_mv"}

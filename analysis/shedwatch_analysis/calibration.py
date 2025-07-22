"""Least-squares fit of firmware calibration coefficients.

Procedure (firmware/docs/CALIBRATION.md): the logger and a reference true-RMS
meter observe the same isolated, current-limited test supply at several
voltages. For each point the logger reports the uncorrected AC RMS at its ADC
pin (mV, from the serial status output or a diagnostic build) and the meter
gives the reference voltage (V). The firmware model is

    x = sqrt(max(0, mv^2 - nf^2)),   V = g1 * x + g2 * x^2

with no intercept, so 0 mV of AC maps to 0 V.
"""

from __future__ import annotations

from dataclasses import dataclass

import numpy as np


@dataclass(frozen=True)
class CalibrationFit:
    gain_v_per_mv: float
    quadratic_v_per_mv2: float
    noise_floor_mv: float
    max_abs_error_v: float
    max_abs_error_pct: float
    residuals_v: np.ndarray

    def config_lines(self) -> str:
        """Lines for the logger's /CONFIG.TXT."""
        return (f"gain_v_per_mv={self.gain_v_per_mv:.6f}\n"
                f"quadratic_v_per_mv2={self.quadratic_v_per_mv2:.9f}\n"
                f"noise_floor_mv={self.noise_floor_mv:.2f}\n")


def fit_calibration(reference_v, adc_ac_rms_mv, noise_floor_mv: float = 0.0, quadratic: bool = False) -> CalibrationFit:
    v = np.asarray(reference_v, dtype=float)
    mv = np.asarray(adc_ac_rms_mv, dtype=float)
    if v.shape != mv.shape or v.ndim != 1:
        raise ValueError("reference and ADC readings must be 1-D arrays of equal length")
    needed = 2 if quadratic else 1
    if v.size < needed + 1:
        raise ValueError(f"need at least {needed + 1} calibration points")
    if np.any(v <= 0) or np.any(mv <= 0):
        raise ValueError("calibration points must be positive")
    x = np.sqrt(np.clip(mv**2 - noise_floor_mv**2, 0.0, None))
    design = np.column_stack([x, x**2]) if quadratic else x[:, None]
    coef, *_ = np.linalg.lstsq(design, v, rcond=None)
    g1 = float(coef[0])
    g2 = float(coef[1]) if quadratic else 0.0
    fitted = g1 * x + g2 * x**2
    resid = v - fitted
    return CalibrationFit(
        gain_v_per_mv=g1,
        quadratic_v_per_mv2=g2,
        noise_floor_mv=float(noise_floor_mv),
        max_abs_error_v=float(np.max(np.abs(resid))),
        max_abs_error_pct=float(np.max(np.abs(resid) / v) * 100.0),
        residuals_v=resid,
    )

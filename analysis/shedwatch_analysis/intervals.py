"""Half-open time-interval algebra on integer milliseconds since the Unix epoch.

Every quantity in the schedule comparison (observed time, scheduled time,
interruption time) is a union of intervals, so the comparison reduces to
set operations on IntervalSet objects. Intervals are half-open [start, end);
touching intervals are merged and empty intervals are dropped.
"""

from __future__ import annotations

from collections.abc import Iterable, Mapping
from dataclasses import dataclass

import numpy as np
import pandas as pd

MS_PER_S = 1000
MS_PER_HOUR = 3_600_000


def to_ms(values) -> np.ndarray:
    """Converts timestamps (strings, datetimes, Series) to int64 UTC ms."""
    ts = pd.to_datetime(pd.Series(values), utc=True, format="ISO8601")
    if ts.isna().any():
        raise ValueError("cannot convert missing timestamps to milliseconds")
    return ts.dt.tz_convert("UTC").to_numpy(dtype="datetime64[ms]").astype(np.int64)


def from_ms(values) -> pd.DatetimeIndex:
    return pd.to_datetime(np.asarray(values, dtype=np.int64), unit="ms", utc=True)


class IntervalSet:
    """An immutable, normalised union of half-open intervals."""

    __slots__ = ("starts", "ends")

    def __init__(self, starts: Iterable[int] = (), ends: Iterable[int] = (), *, normalized: bool = False):
        s = np.asarray(list(starts) if not isinstance(starts, np.ndarray) else starts, dtype=np.int64)
        e = np.asarray(list(ends) if not isinstance(ends, np.ndarray) else ends, dtype=np.int64)
        if s.shape != e.shape or s.ndim != 1:
            raise ValueError("starts and ends must be 1-D arrays of equal length")
        if np.any(e < s):
            raise ValueError("interval with end before start")
        if not normalized:
            s, e = _normalise(s, e)
        self.starts = s
        self.ends = e

    # ------------------------------------------------------------ builders
    @classmethod
    def empty(cls) -> IntervalSet:
        return cls(np.empty(0, np.int64), np.empty(0, np.int64), normalized=True)

    @classmethod
    def from_timestamps(cls, starts, ends) -> IntervalSet:
        if len(starts) == 0:
            return cls.empty()
        return cls(to_ms(starts), to_ms(ends))

    @classmethod
    def from_frame(cls, df: pd.DataFrame, start_col: str, end_col: str) -> IntervalSet:
        df = df.dropna(subset=[start_col, end_col])
        return cls.from_timestamps(df[start_col], df[end_col])

    @classmethod
    def from_mask(cls, breakpoints: np.ndarray, mask: np.ndarray) -> IntervalSet:
        """Builds a set from elementary segments [bp[k], bp[k+1]) where mask[k]."""
        bp = np.asarray(breakpoints, dtype=np.int64)
        m = np.asarray(mask, dtype=bool)
        if len(bp) < 2:
            return cls.empty()
        return cls(bp[:-1][m], bp[1:][m])

    # ------------------------------------------------------------- queries
    def __len__(self) -> int:
        return int(self.starts.size)

    def __bool__(self) -> bool:
        return self.starts.size > 0

    def __eq__(self, other: object) -> bool:
        return (
            isinstance(other, IntervalSet)
            and np.array_equal(self.starts, other.starts)
            and np.array_equal(self.ends, other.ends)
        )

    def __repr__(self) -> str:
        return f"IntervalSet(n={len(self)}, total_h={self.total_hours():.3f})"

    def durations_ms(self) -> np.ndarray:
        return self.ends - self.starts

    def total_ms(self) -> int:
        return int(self.durations_ms().sum())

    def total_hours(self) -> float:
        return self.total_ms() / MS_PER_HOUR

    def contains(self, points) -> np.ndarray:
        p = np.asarray(points, dtype=np.int64)
        if self.starts.size == 0:
            return np.zeros(p.shape, dtype=bool)
        idx = np.searchsorted(self.starts, p, side="right") - 1
        inside = idx >= 0
        inside[inside] = p[inside] < self.ends[idx[inside]]
        return inside

    def bounds(self) -> tuple[int, int] | None:
        if not self:
            return None
        return int(self.starts[0]), int(self.ends[-1])

    # ---------------------------------------------------------- operations
    def union(self, other: IntervalSet) -> IntervalSet:
        return IntervalSet(np.concatenate([self.starts, other.starts]), np.concatenate([self.ends, other.ends]))

    def intersection(self, other: IntervalSet) -> IntervalSet:
        a_s, a_e, b_s, b_e = self.starts, self.ends, other.starts, other.ends
        i = j = 0
        out_s: list[int] = []
        out_e: list[int] = []
        while i < a_s.size and j < b_s.size:
            lo = max(a_s[i], b_s[j])
            hi = min(a_e[i], b_e[j])
            if lo < hi:
                out_s.append(lo)
                out_e.append(hi)
            if a_e[i] < b_e[j]:
                i += 1
            else:
                j += 1
        return IntervalSet(out_s, out_e, normalized=True)

    def complement(self, lo: int, hi: int) -> IntervalSet:
        """Complement within [lo, hi)."""
        if hi <= lo:
            return IntervalSet.empty()
        clipped = self.clip(lo, hi)
        starts = np.concatenate([[lo], clipped.ends])
        ends = np.concatenate([clipped.starts, [hi]])
        keep = ends > starts
        return IntervalSet(starts[keep], ends[keep], normalized=True)

    def difference(self, other: IntervalSet) -> IntervalSet:
        if not self:
            return IntervalSet.empty()
        lo, hi = self.bounds()
        return self.intersection(other.complement(lo, hi))

    def clip(self, lo: int, hi: int) -> IntervalSet:
        s = np.clip(self.starts, lo, hi)
        e = np.clip(self.ends, lo, hi)
        keep = e > s
        return IntervalSet(s[keep], e[keep], normalized=True)

    def close_gaps(self, max_gap_ms: int) -> IntervalSet:
        """Merges intervals separated by gaps shorter than max_gap_ms."""
        if len(self) < 2:
            return self
        gaps = self.starts[1:] - self.ends[:-1]
        breaks = np.flatnonzero(gaps >= max_gap_ms)
        first = np.concatenate([[0], breaks + 1])
        last = np.concatenate([breaks, [len(self) - 1]])
        return IntervalSet(self.starts[first], self.ends[last], normalized=True)

    def drop_shorter(self, min_len_ms: int) -> IntervalSet:
        keep = self.durations_ms() >= min_len_ms
        return IntervalSet(self.starts[keep], self.ends[keep], normalized=True)

    # ---------------------------------------------------------- conversion
    def to_frame(self) -> pd.DataFrame:
        return pd.DataFrame(
            {
                "start": from_ms(self.starts),
                "end": from_ms(self.ends),
                "duration_s": self.durations_ms() / MS_PER_S,
            }
        )


def _normalise(s: np.ndarray, e: np.ndarray) -> tuple[np.ndarray, np.ndarray]:
    keep = e > s
    s, e = s[keep], e[keep]
    if s.size == 0:
        return s, e
    order = np.argsort(s, kind="stable")
    s, e = s[order], e[order]
    running_end = np.maximum.accumulate(e)
    # A new run starts where an interval begins strictly after every earlier end.
    new_run = np.concatenate([[True], s[1:] > running_end[:-1]])
    run_id = np.cumsum(new_run) - 1
    out_s = s[new_run]
    out_e = np.zeros(out_s.size, dtype=np.int64)
    np.maximum.at(out_e, run_id, e)
    return out_s, out_e


def union_all(sets: Iterable[IntervalSet]) -> IntervalSet:
    sets = list(sets)
    if not sets:
        return IntervalSet.empty()
    return IntervalSet(np.concatenate([x.starts for x in sets]), np.concatenate([x.ends for x in sets]))


@dataclass(frozen=True)
class CoverageStep:
    """Piecewise-constant counts over elementary segments [bp[k], bp[k+1])."""

    breakpoints: np.ndarray
    counts: dict[str, np.ndarray]

    def mask(self, name: str) -> np.ndarray:
        return self.counts[name]


def coverage_counts(groups: Mapping[str, Iterable[IntervalSet]]) -> CoverageStep:
    """Counts, for each elementary segment, how many sets in each group cover it."""
    all_sets = [s for sets in groups.values() for s in sets]
    if not all_sets:
        return CoverageStep(np.empty(0, np.int64), {k: np.empty(0, np.int64) for k in groups})
    bp = np.unique(np.concatenate([np.concatenate([s.starts, s.ends]) for s in all_sets]))
    if bp.size < 2:
        return CoverageStep(bp, {k: np.empty(0, np.int64) for k in groups})
    mid = bp[:-1] + (bp[1:] - bp[:-1]) // 2
    counts = {
        name: np.sum([s.contains(mid) for s in sets], axis=0).astype(np.int64)
        if list(sets)
        else np.zeros(mid.size, np.int64)
        for name, sets in ((k, list(v)) for k, v in groups.items())
    }
    return CoverageStep(bp, counts)

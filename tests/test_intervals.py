"""Interval algebra: hand-worked cases plus a randomised check against a boolean grid."""

from __future__ import annotations

import numpy as np
import pandas as pd
import pytest

from shedwatch_analysis.intervals import IntervalSet, coverage_counts, from_ms, to_ms, union_all


def iv(*pairs) -> IntervalSet:
    return IntervalSet([p[0] for p in pairs], [p[1] for p in pairs])


def test_normalisation_merges_overlapping_and_touching_and_drops_empty():
    s = iv((10, 20), (15, 30), (30, 40), (50, 50), (60, 70))
    assert list(s.starts) == [10, 60]
    assert list(s.ends) == [40, 70]
    assert s.total_ms() == 40


def test_end_before_start_is_rejected():
    with pytest.raises(ValueError):
        IntervalSet([10], [5])


def test_contains_is_half_open():
    s = iv((10, 20))
    assert list(s.contains([9, 10, 19, 20])) == [False, True, True, False]
    assert not IntervalSet.empty().contains([10]).any()


def test_intersection_union_difference():
    a = iv((0, 10), (20, 30))
    b = iv((5, 25))
    assert a.intersection(b) == iv((5, 10), (20, 25))
    assert a.union(b) == iv((0, 30))
    assert a.difference(b) == iv((0, 5), (25, 30))
    assert b.difference(a) == iv((10, 20))
    assert a.intersection(IntervalSet.empty()) == IntervalSet.empty()
    assert IntervalSet.empty().difference(a) == IntervalSet.empty()


def test_complement_and_clip():
    a = iv((10, 20), (30, 40))
    assert a.complement(0, 50) == iv((0, 10), (20, 30), (40, 50))
    assert a.complement(15, 35) == iv((20, 30))
    assert a.clip(15, 35) == iv((15, 20), (30, 35))
    assert a.complement(5, 5) == IntervalSet.empty()


def test_close_gaps_and_drop_shorter():
    a = iv((0, 10), (15, 20), (40, 45))
    assert a.close_gaps(5) == iv((0, 10), (15, 20), (40, 45))  # gap of exactly 5 is kept
    assert a.close_gaps(6) == iv((0, 20), (40, 45))
    assert a.drop_shorter(6) == iv((0, 10))


def test_from_mask_and_coverage_counts():
    a = iv((0, 10))
    b = iv((5, 15))
    step = coverage_counts({"g": [a, b]})
    assert list(step.breakpoints) == [0, 5, 10, 15]
    assert list(step.counts["g"]) == [1, 2, 1]
    both = IntervalSet.from_mask(step.breakpoints, step.counts["g"] == 2)
    assert both == iv((5, 10))
    empty = coverage_counts({"g": []})
    assert empty.breakpoints.size == 0


def test_union_all():
    assert union_all([]) == IntervalSet.empty()
    assert union_all([iv((0, 1)), iv((1, 2)), iv((5, 6))]) == iv((0, 2), (5, 6))


def test_timestamp_round_trip_keeps_milliseconds():
    text = ["2030-06-03T09:12:44.120Z", "2030-06-03T14:12:44.121+05:00"]
    ms = to_ms(text)
    assert ms[1] - ms[0] == 1
    back = from_ms(ms)
    assert back[0] == pd.Timestamp("2030-06-03T09:12:44.120Z")


def test_to_ms_rejects_missing_values():
    with pytest.raises(ValueError):
        to_ms(["2030-06-03T09:12:44Z", None])


def _grid(s: IntervalSet, n: int) -> np.ndarray:
    g = np.zeros(n, dtype=bool)
    for a, b in zip(s.starts, s.ends):
        g[a:b] = True
    return g


def _random_set(rng: np.random.Generator, n: int) -> IntervalSet:
    k = rng.integers(0, 8)
    starts = rng.integers(0, n, size=k)
    lengths = rng.integers(0, 15, size=k)
    return IntervalSet(starts, np.minimum(starts + lengths, n))


def test_set_operations_match_boolean_grid():
    rng = np.random.default_rng(1159)
    n = 120
    for _ in range(500):
        a, b = _random_set(rng, n), _random_set(rng, n)
        ga, gb = _grid(a, n), _grid(b, n)
        assert np.array_equal(_grid(a.union(b), n), ga | gb)
        assert np.array_equal(_grid(a.intersection(b), n), ga & gb)
        assert np.array_equal(_grid(a.difference(b), n), ga & ~gb)
        assert np.array_equal(_grid(a.complement(0, n), n), ~ga)
        assert a.total_ms() == int(ga.sum())
        # Normal form: sorted, disjoint and non-touching.
        assert np.all(a.ends > a.starts)
        assert np.all(a.starts[1:] > a.ends[:-1])

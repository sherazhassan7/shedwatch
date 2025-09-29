"""Schedule expansion and the actual-versus-scheduled metrics."""

from __future__ import annotations

import math

import pandas as pd
import pytest

from shedwatch_analysis import io, schema
from shedwatch_analysis.coverage import feeder_states, logger_interruptions, logger_observation
from shedwatch_analysis.intervals import MS_PER_HOUR, IntervalSet, to_ms
from shedwatch_analysis.schedule import (
    bootstrap_excess_ratio,
    bootstrap_ratio,
    compare,
    daily_breakdown,
    expand_schedules,
    parse_days,
    pooled,
    schedule_coverage,
    scheduled_set,
)

H = MS_PER_HOUR
HEADER = ",".join(schema.SCHEDULE_COLUMNS)


def schedules_from_rows(tmp_path, rows: list[str]) -> pd.DataFrame:
    """Writes schedule rows to CSV and loads them through the normal loader."""
    path = tmp_path / "schedules.csv"
    path.write_text(HEADER + "\n" + "\n".join(rows) + "\n", encoding="utf-8")
    return io.load_schedules(path)


def row(sid, feeder, published, retrieved, start, end, days, w0, w1):
    return f"{sid},{feeder},test notice,ref,{published},{retrieved},{start},{end},{days},{w0},{w1},Asia/Karachi,"


def hours(*pairs) -> IntervalSet:
    return IntervalSet([int(a * H) for a, _ in pairs], [int(b * H) for _, b in pairs])


# ------------------------------------------------------------------ parsing
@pytest.mark.parametrize(
    "spec, expected",
    [
        ("DAILY", set(range(7))),
        ("MON-FRI", {0, 1, 2, 3, 4}),
        ("MON-SAT", {0, 1, 2, 3, 4, 5}),
        ("SAT-MON", {5, 6, 0}),
        ("MON|WED|FRI", {0, 2, 4}),
        ("sun", {6}),
    ],
)
def test_parse_days(spec, expected):
    assert parse_days(spec) == expected


def test_parse_days_rejects_unknown_day():
    with pytest.raises(KeyError):
        parse_days("MON-FUN")


# ---------------------------------------------------------------- expansion
def test_local_window_is_converted_to_utc(tmp_path):
    sch = schedules_from_rows(tmp_path, [row("S1", "F1", "2030-05-30", "2030-05-31", "2030-06-03", "2030-06-03",
                                             "DAILY", "09:00", "11:00")])
    w = expand_schedules(sch)
    assert len(w) == 1
    # PKT is UTC+05:00 with no daylight saving time.
    assert w.loc[0, "window_start"] == pd.Timestamp("2030-06-03T04:00:00Z")
    assert w.loc[0, "window_end"] == pd.Timestamp("2030-06-03T06:00:00Z")


def test_window_crossing_midnight_ends_next_local_day(tmp_path):
    sch = schedules_from_rows(tmp_path, [row("S1", "F1", "2030-05-30", "2030-05-31", "2030-06-03", "2030-06-03",
                                             "DAILY", "23:30", "00:30")])
    w = expand_schedules(sch)
    assert w.loc[0, "window_start"] == pd.Timestamp("2030-06-03T18:30:00Z")
    assert w.loc[0, "window_end"] == pd.Timestamp("2030-06-03T19:30:00Z")
    assert (w["window_end"] - w["window_start"]).iloc[0] == pd.Timedelta(hours=1)


def test_days_of_week_filter(tmp_path):
    # 2030-06-02 is a Sunday.
    assert pd.Timestamp("2030-06-02").weekday() == 6
    sch = schedules_from_rows(tmp_path, [row("S1", "F1", "2030-05-30", "2030-05-31", "2030-06-01", "2030-06-07",
                                             "MON-SAT", "14:00", "16:00")])
    w = expand_schedules(sch)
    assert len(w) == 6
    assert pd.Timestamp("2030-06-02").date() not in set(w["local_date"])


def test_later_publication_supersedes_earlier_for_overlapping_dates(tmp_path):
    sch = schedules_from_rows(tmp_path, [
        row("S1", "F1", "2030-05-30", "2030-05-31", "2030-06-01", "2030-06-10", "DAILY", "09:00", "11:00"),
        row("S2", "F1", "2030-06-05", "2030-06-05", "2030-06-06", "2030-06-12", "DAILY", "10:00", "12:00"),
    ])
    w = expand_schedules(sch)
    by_date = w.set_index("local_date")["schedule_id"]
    assert by_date[pd.Timestamp("2030-06-05").date()] == "S1"
    assert by_date[pd.Timestamp("2030-06-06").date()] == "S2"
    assert by_date[pd.Timestamp("2030-06-10").date()] == "S2"
    assert len(w) == 12  # one window per local day, never two


def test_schedule_coverage_is_local_days(tmp_path):
    sch = schedules_from_rows(tmp_path, [row("S1", "F1", "2030-05-30", "2030-05-31", "2030-06-01", "2030-06-03",
                                             "DAILY", "09:00", "11:00")])
    cov = schedule_coverage(sch, "F1")
    assert len(cov) == 1
    assert cov.starts[0] == to_ms(["2030-05-31T19:00:00Z"])[0]
    assert cov.ends[0] == to_ms(["2030-06-03T19:00:00Z"])[0]
    assert cov.total_hours() == pytest.approx(72.0)
    assert schedule_coverage(sch, "OTHER") == IntervalSet.empty()


# ------------------------------------------------------------------ metrics
def fifty_windows() -> IntervalSet:
    """Fifty scheduled two-hour windows, one per day: |S| = 100 h."""
    return hours(*[(24 * d + 10, 24 * d + 12) for d in range(50)])


def test_worked_example_full_overlap():
    """|S| = 100 h and |A| = 134 h with every scheduled hour realised."""
    domain = hours((0, 24 * 50))
    s = fifty_windows()
    extra = hours(*[(24 * d + 18, 24 * d + 18 + 34 / 17) for d in range(17)])  # 34 h outside windows
    a = s.union(extra)
    r = compare("F", domain, domain, s, a)
    assert r.scheduled_hours == pytest.approx(100.0)
    assert r.actual_hours == pytest.approx(134.0)
    assert r.excess_ratio == pytest.approx(0.34)
    assert r.adherence == pytest.approx(1.0)
    assert r.unscheduled_share == pytest.approx(34 / 134)  # 25.4 %


def test_worked_example_partial_overlap():
    """Same R = 0.34 with only 80 h of the schedule realised: U rises to 40.3 %."""
    domain = hours((0, 24 * 50))
    s = fifty_windows()
    realised = hours(*[(24 * d + 10, 24 * d + 12) for d in range(40)])            # 80 h inside windows
    extra = hours(*[(24 * d + 18, 24 * d + 18 + 54 / 27) for d in range(27)])     # 54 h outside
    a = realised.union(extra)
    r = compare("F", domain, domain, s, a)
    assert r.excess_ratio == pytest.approx(0.34)
    assert r.adherence == pytest.approx(0.8)
    assert r.unscheduled_share == pytest.approx(54 / 134)
    assert r.unrealised_hours == pytest.approx(20.0)
    # Identity R = H + |(A∩D)\S| / |S∩D| - 1
    assert r.excess_ratio == pytest.approx(r.adherence + r.unscheduled_hours / r.scheduled_hours - 1)
    assert r.jaccard == pytest.approx(80 / (134 + 100 - 80))


def test_comparison_is_restricted_to_observed_and_scheduled_days():
    s = hours((10, 12), (34, 36))
    a = hours((10, 13), (34, 36), (60, 70))  # 60-70 h lies on a day with no schedule
    observed = hours((0, 48), (72, 96))
    coverage = hours((0, 48))
    r = compare("F", observed, coverage, s, a)
    assert r.domain_hours == pytest.approx(48)
    assert r.actual_hours == pytest.approx(5)
    assert r.scheduled_hours == pytest.approx(4)
    assert r.excess_ratio == pytest.approx(0.25)
    assert r.n_scheduled_windows == 2
    assert r.n_actual_interruptions == 2

    # A logger gap over the second window removes it from both S and A.
    observed_gap = hours((0, 30), (40, 48))
    r2 = compare("F", observed_gap, coverage, s, a)
    assert r2.scheduled_hours == pytest.approx(2)
    assert r2.actual_hours == pytest.approx(3)
    assert r2.n_scheduled_windows == 1


def test_ratio_is_undefined_without_scheduled_time():
    domain = hours((0, 24))
    r = compare("F", domain, domain, IntervalSet.empty(), hours((1, 2)))
    assert math.isnan(r.excess_ratio)
    assert math.isnan(r.adherence)
    assert r.unscheduled_share == pytest.approx(1.0)


def test_pooled_is_ratio_of_sums():
    d = hours((0, 1000))
    r1 = compare("F1", d, d, hours((0, 10)), hours((0, 20)))   # R = 1.0
    r2 = compare("F2", d, d, hours((0, 90)), hours((0, 90)))   # R = 0.0
    p = pooled([r1, r2])
    assert p.feeder_id == "ALL"
    assert p.excess_ratio == pytest.approx((110 - 100) / 100)  # not the mean of 1.0 and 0.0


# --------------------------------------------------- synthetic-data checks
@pytest.fixture(scope="module")
def synthetic_inputs(synthetic):
    obs = logger_observation(synthetic.loggers, synthetic.downtime)
    states = feeder_states(synthetic.loggers, obs, logger_interruptions(synthetic.outages))
    windows = expand_schedules(synthetic.schedules)
    out = {}
    for fid, st in states.items():
        out[fid] = (
            st.observed,
            schedule_coverage(synthetic.schedules, fid),
            scheduled_set(windows, fid),
            st.off_consensus.drop_shorter(int(schema.SUSTAINED_INTERRUPTION_S * 1000)),
        )
    return out


def test_daily_breakdown_sums_to_comparison_totals(synthetic_inputs):
    for fid, (o, p, s, a) in synthetic_inputs.items():
        r = compare(fid, o, p, s, a)
        daily = daily_breakdown(fid, o, p, s, a)
        assert daily["domain_hours"].sum() == pytest.approx(r.domain_hours)
        assert daily["scheduled_hours"].sum() == pytest.approx(r.scheduled_hours)
        assert daily["actual_hours"].sum() == pytest.approx(r.actual_hours)
        assert daily["overlap_hours"].sum() == pytest.approx(r.overlap_hours)
        assert daily["unscheduled_hours"].sum() == pytest.approx(r.unscheduled_hours)


def test_bootstrap_is_deterministic_and_brackets_point_estimate(synthetic_inputs):
    daily = pd.concat([daily_breakdown(fid, *v) for fid, v in synthetic_inputs.items()], ignore_index=True)
    point, lo, hi = bootstrap_excess_ratio(daily, n_resamples=2000)
    assert (point, lo, hi) == bootstrap_excess_ratio(daily, n_resamples=2000)
    assert lo <= point <= hi
    results = [compare(fid, *v) for fid, v in synthetic_inputs.items()]
    assert point == pytest.approx(pooled(results).excess_ratio)


def test_bootstrap_without_scheduled_time_returns_nan():
    daily = pd.DataFrame({"actual_hours": [1.0, 2.0], "scheduled_hours": [0.0, 0.0]})
    assert all(math.isnan(x) for x in bootstrap_excess_ratio(daily, n_resamples=10))


def test_bootstrap_ratio_point_and_interval():
    num = [1.0, 2.0, 3.0, 4.0]
    den = [2.0, 2.0, 2.0, 2.0]
    point, lo, hi = bootstrap_ratio(num, den, n_resamples=3000)
    assert point == pytest.approx(10 / 8)
    assert 0.5 <= lo <= point <= hi <= 2.0
    with pytest.raises(ValueError):
        bootstrap_ratio([1.0], [1.0, 2.0])

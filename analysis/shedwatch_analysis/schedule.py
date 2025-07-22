"""Schedule expansion and actual-versus-scheduled comparison.

Notation for one feeder f (all sets are unions of time intervals; |X| is
total duration):

  O  observed time: at least one logger on f observing
  P  schedule-covered time: local days for which a published schedule applies
  D  = O ∩ P, the comparison domain
  S  scheduled interruption windows (expanded to UTC, latest publication wins)
  A  actual feeder-level interruptions (sustained, > 5 min by default)

Metrics, all restricted to D:

  excess ratio        R = (|A∩D| - |S∩D|) / |S∩D|
  unscheduled share   U = |(A∩D) \\ S| / |A∩D|
  schedule adherence  H = |A∩S∩D| / |S∩D|
  Jaccard overlap     J = |A∩S∩D| / |(A∪S)∩D|

R is the reading under which "actual interruptions were 34 % higher than
scheduled" means R = 0.34. U answers a different question (how much of the
actual interruption time fell outside any posted window); the identity
R = H + |(A∩D)\\S| / |S∩D| - 1 shows why R and U are not interchangeable.
"""

from __future__ import annotations

from dataclasses import asdict, dataclass

import numpy as np
import pandas as pd

from . import schema
from .intervals import MS_PER_HOUR, IntervalSet, to_ms, union_all

_DAY_INDEX = {d: i for i, d in enumerate(schema.DAYS_OF_WEEK)}


def parse_days(spec: str) -> set[int]:
    """'DAILY', 'MON-FRI', 'MON|WED|FRI' -> weekday indices (Monday = 0)."""
    spec = str(spec).strip().upper()
    if spec == "DAILY":
        return set(range(7))
    days: set[int] = set()
    for part in spec.split("|"):
        if "-" in part:
            a, b = part.split("-", 1)
            i, j = _DAY_INDEX[a], _DAY_INDEX[b]
            days.update(range(i, j + 1) if i <= j else list(range(i, 7)) + list(range(0, j + 1)))
        else:
            days.add(_DAY_INDEX[part])
    return days


def expand_schedules(schedules: pd.DataFrame, start=None, end=None) -> pd.DataFrame:
    """Expands schedule rules into concrete UTC windows.

    When several publications apply to the same feeder and local date, only
    windows from the most recently published one are kept (a newer notice
    supersedes an older one for the dates it covers). Windows whose local end
    time is not after the start cross midnight and end on the next day.
    """
    rows = []
    for r in schedules.itertuples(index=False):
        days = parse_days(r.days_of_week)
        tz = r.timezone or schema.LOCAL_TIMEZONE
        for d in pd.date_range(r.applicable_from, r.applicable_to, freq="D"):
            if d.weekday() not in days:
                continue
            ws = pd.Timestamp(f"{d.date()} {r.window_start_local}").tz_localize(tz)
            we = pd.Timestamp(f"{d.date()} {r.window_end_local}").tz_localize(tz)
            if we <= ws:
                we += pd.Timedelta(days=1)
            rows.append(
                {
                    "feeder_id": r.feeder_id,
                    "schedule_id": r.schedule_id,
                    "local_date": d.date(),
                    "publication_date": r.publication_date,
                    "window_start": ws.tz_convert("UTC"),
                    "window_end": we.tz_convert("UTC"),
                }
            )
    cols = ["feeder_id", "schedule_id", "local_date", "publication_date", "window_start", "window_end"]
    windows = pd.DataFrame(rows, columns=cols)
    if windows.empty:
        return windows
    latest = windows.groupby(["feeder_id", "local_date"])["publication_date"].transform("max")
    windows = windows[windows["publication_date"] == latest]
    if start is not None:
        windows = windows[windows["window_end"] > pd.Timestamp(start)]
    if end is not None:
        windows = windows[windows["window_start"] < pd.Timestamp(end)]
    return windows.sort_values(["feeder_id", "window_start"]).reset_index(drop=True)


def schedule_coverage(schedules: pd.DataFrame, feeder_id: str) -> IntervalSet:
    """P: local calendar days for which any schedule applies to the feeder."""
    sub = schedules[schedules["feeder_id"] == feeder_id]
    days = set()
    for r in sub.itertuples(index=False):
        for d in pd.date_range(r.applicable_from, r.applicable_to, freq="D"):
            days.add(d.date())
    if not days:
        return IntervalSet.empty()
    tz = schema.LOCAL_TIMEZONE
    starts = [pd.Timestamp(str(d)).tz_localize(tz) for d in sorted(days)]
    ends = [s + pd.Timedelta(days=1) for s in starts]
    return IntervalSet(to_ms(starts), to_ms(ends))


def scheduled_set(windows: pd.DataFrame, feeder_id: str) -> IntervalSet:
    w = windows[windows["feeder_id"] == feeder_id]
    return IntervalSet.from_frame(w, "window_start", "window_end")


@dataclass(frozen=True)
class ComparisonResult:
    feeder_id: str
    domain_hours: float          # |D|
    scheduled_hours: float       # |S ∩ D|
    actual_hours: float          # |A ∩ D|
    overlap_hours: float         # |A ∩ S ∩ D|
    unscheduled_hours: float     # |(A ∩ D) \ S|
    unrealised_hours: float      # |(S ∩ D) \ A|
    n_scheduled_windows: int     # windows lying entirely inside D
    n_actual_interruptions: int  # interruptions starting inside D

    @property
    def excess_ratio(self) -> float:
        return _ratio(self.actual_hours - self.scheduled_hours, self.scheduled_hours)

    @property
    def unscheduled_share(self) -> float:
        return _ratio(self.unscheduled_hours, self.actual_hours)

    @property
    def adherence(self) -> float:
        return _ratio(self.overlap_hours, self.scheduled_hours)

    @property
    def jaccard(self) -> float:
        return _ratio(self.overlap_hours, self.actual_hours + self.scheduled_hours - self.overlap_hours)

    def as_dict(self) -> dict:
        d = asdict(self)
        d.update(
            excess_ratio=self.excess_ratio,
            unscheduled_share=self.unscheduled_share,
            adherence=self.adherence,
            jaccard=self.jaccard,
        )
        return d


def _ratio(num: float, den: float) -> float:
    return float(num / den) if den > 0 else float("nan")


def compare(feeder_id: str, observed: IntervalSet, coverage: IntervalSet, scheduled: IntervalSet,
            actual: IntervalSet) -> ComparisonResult:
    d = observed.intersection(coverage)
    s = scheduled.intersection(d)
    a = actual.intersection(d)
    overlap = a.intersection(s)
    full_windows = sum(1 for ws, we in zip(scheduled.starts, scheduled.ends)
                       if d.intersection(IntervalSet([ws], [we])).total_ms() == we - ws)
    n_actual = int(d.contains(actual.starts).sum())
    return ComparisonResult(
        feeder_id=feeder_id,
        domain_hours=d.total_hours(),
        scheduled_hours=s.total_hours(),
        actual_hours=a.total_hours(),
        overlap_hours=overlap.total_hours(),
        unscheduled_hours=a.difference(s).total_hours(),
        unrealised_hours=s.difference(a).total_hours(),
        n_scheduled_windows=full_windows,
        n_actual_interruptions=n_actual,
    )


def pooled(results: list[ComparisonResult]) -> ComparisonResult:
    """Pooled (ratio-of-sums) result across feeders."""
    def total(attr):
        return float(sum(getattr(r, attr) for r in results))
    return ComparisonResult(
        feeder_id="ALL",
        domain_hours=total("domain_hours"),
        scheduled_hours=total("scheduled_hours"),
        actual_hours=total("actual_hours"),
        overlap_hours=total("overlap_hours"),
        unscheduled_hours=total("unscheduled_hours"),
        unrealised_hours=total("unrealised_hours"),
        n_scheduled_windows=int(total("n_scheduled_windows")),
        n_actual_interruptions=int(total("n_actual_interruptions")),
    )


def daily_breakdown(feeder_id: str, observed: IntervalSet, coverage: IntervalSet, scheduled: IntervalSet,
                    actual: IntervalSet, tz: str = schema.LOCAL_TIMEZONE) -> pd.DataFrame:
    """Per local day: the hours behind every metric (inputs to the day bootstrap).

    Columns: domain_hours |D_d|, scheduled_hours |S∩D_d|, actual_hours |A∩D_d|,
    overlap_hours |A∩S∩D_d| and unscheduled_hours |(A∩D_d)\\S|, where D_d is
    the part of the comparison domain on local day d.
    """
    columns = ["feeder_id", "local_date", "domain_hours", "scheduled_hours", "actual_hours", "overlap_hours",
               "unscheduled_hours"]
    d = observed.intersection(coverage)
    if not d:
        return pd.DataFrame(columns=columns)
    lo, hi = d.bounds()
    first = pd.Timestamp(lo, unit="ms", tz="UTC").tz_convert(tz).normalize()
    last = pd.Timestamp(hi, unit="ms", tz="UTC").tz_convert(tz).normalize()
    rows = []
    for day in pd.date_range(first, last, freq="D"):
        day_set = IntervalSet(to_ms([day]), to_ms([day + pd.Timedelta(days=1)]))
        dd = d.intersection(day_set)
        if not dd:
            continue
        s = scheduled.intersection(dd)
        a = actual.intersection(dd)
        rows.append(
            {
                "feeder_id": feeder_id,
                "local_date": day.date(),
                "domain_hours": dd.total_hours(),
                "scheduled_hours": s.total_hours(),
                "actual_hours": a.total_hours(),
                "overlap_hours": a.intersection(s).total_hours(),
                "unscheduled_hours": a.difference(s).total_hours(),
            }
        )
    return pd.DataFrame(rows, columns=columns)


def bootstrap_ratio(numerator, denominator, n_resamples: int = 5000, seed: int = 20250201,
                    confidence: float = 0.95) -> tuple[float, float, float]:
    """Point estimate and percentile bootstrap interval for sum(numerator) / sum(denominator).

    Paired (numerator, denominator) values, typically one pair per local day,
    are resampled with replacement. Resamples with a zero denominator are
    discarded. Returns (point, lower, upper); NaN when the denominator sums
    to zero.
    """
    num = np.asarray(numerator, dtype=float)
    den = np.asarray(denominator, dtype=float)
    if num.shape != den.shape:
        raise ValueError("numerator and denominator must have the same length")
    if den.sum() <= 0:
        return float("nan"), float("nan"), float("nan")
    rng = np.random.default_rng(seed)
    idx = rng.integers(0, len(num), size=(n_resamples, len(num)))
    num_star = num[idx].sum(axis=1)
    den_star = den[idx].sum(axis=1)
    valid = den_star > 0
    stats = num_star[valid] / den_star[valid]
    alpha = (1 - confidence) / 2
    lo, hi = np.quantile(stats, [alpha, 1 - alpha])
    return float(num.sum() / den.sum()), float(lo), float(hi)


def bootstrap_excess_ratio(daily: pd.DataFrame, n_resamples: int = 5000, seed: int = 20250201,
                           confidence: float = 0.95) -> tuple[float, float, float]:
    """Percentile bootstrap CI for the pooled excess ratio R, resampling days.

    Days are treated as exchangeable, which ignores day-to-day dependence
    (e.g. multi-day load-management regimes); the interval is therefore
    optimistic and is reported as descriptive, not inferential, uncertainty.
    """
    point, lo, hi = bootstrap_ratio(daily["actual_hours"], daily["scheduled_hours"], n_resamples, seed, confidence)
    return point - 1.0, lo - 1.0, hi - 1.0


__all__ = [
    "ComparisonResult",
    "bootstrap_excess_ratio",
    "bootstrap_ratio",
    "compare",
    "daily_breakdown",
    "expand_schedules",
    "parse_days",
    "pooled",
    "schedule_coverage",
    "scheduled_set",
    "union_all",
    "MS_PER_HOUR",
]

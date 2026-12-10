#!/usr/bin/env python3
"""Estimate a 1s LOW cycle from supplied board logs, not host execution speed."""
import json
from decimal import Decimal
from pathlib import Path

period_ms = 1000
budget_ms = 100
# Same MCLK printk point in successive resumes. The supplied logs show that
# this kernel clock excludes STR sleep. These are NOT electrical GPIO edges.
samples = [
    ("current", 8943, 8944, "4199.945753", "4200.095727", "ordinary TIMER"),
    ("current", 8946, 8947, "4206.145685", "4206.313892", "first TIMER after mode transition"),
    ("current", 9149, 9150, "4250.221063", "4250.371040", "first TIMER after mode transition"),
    ("current", 9150, 9151, "4250.371040", "4250.521016", "ordinary TIMER"),
    # Earlier board application used a 1s timer but a different WDT lifecycle.
    # It corroborates the order of magnitude, not the current binary's timing.
    ("older_1s", 2, 3, "95.698165", "95.868136", "earlier implementation"),
    ("older_1s", 3, 4, "95.868136", "96.018109", "earlier implementation"),
    ("older_1s", 4, 5, "96.018109", "96.168093", "earlier implementation"),
    ("older_1s", 5, 6, "96.168093", "96.318063", "earlier implementation"),
    ("older_1s", 6, 7, "96.318063", "96.467814", "earlier implementation"),
    ("older_1s", 7, 8, "96.467814", "96.618033", "earlier implementation"),
    ("older_1s", 8, 9, "96.618033", "96.767995", "earlier implementation"),
    ("older_1s", 9, 10, "96.767995", "96.917967", "earlier implementation"),
]
rows = []
for version, begin_cycle, end_cycle, begin, end, context in samples:
    gap_ms = (Decimal(end) - Decimal(begin)) * 1000
    rows.append(dict(version=version, from_cycle=begin_cycle, to_cycle=end_cycle,
                     begin_kernel_s=begin, end_kernel_s=end,
                     kernel_awake_interval_estimate_ms=float(gap_ms), context=context))

current = [r["kernel_awake_interval_estimate_ms"] for r in rows if r["version"] == "current"]
ordinary = [r["kernel_awake_interval_estimate_ms"] for r in rows if r["context"] == "ordinary TIMER"]
scenarios = []
for label, active_ms in (("ordinary observed estimate", sum(ordinary) / len(ordinary)),
                         ("largest supplied current estimate", max(current)),
                         ("100ms target, hypothetical", budget_ms)):
    scenarios.append(dict(label=label, assumed_active_ms=round(active_ms, 3),
                          nominal_period_ms=period_ms,
                          implied_sleep_ms=round(period_ms - active_ms, 3),
                          implied_active_duty_percent=round(active_ms / period_ms * 100, 3),
                          reduction_needed_ms=round(max(0, active_ms - budget_ms), 3)))

result = dict(
    method="analytical scenario using board kernel timestamp gaps",
    samples=rows, scenarios=scenarios,
    first_low_empty_stream_poll_timeout_ms=100,
    measured_console_drain_ms=[14, 15, 16, 17, 20, 21],
    unmeasured=["per-stage AI and frame wait", "SD resume and sync separately",
                "firmware and electrical active edges", "worst-case SD latency"],
    assumptions=["Nominal wake-to-wake period is 1000ms; actual period still needs measurement.",
                 "Changing 5s to 1s is assumed not to change normal per-cycle work.",
                 "Kernel gaps estimate Linux awake intervals; they are not physical high-pulse widths.",
                 "No per-stage hardware latency is invented; console drain can overlap other UART work.",
                 "These few selected samples cannot establish a latency percentile or worst-case bound."])
path = Path(__file__).with_name("estimate.json")
path.write_text(json.dumps(result, indent=2) + "\n")
print(json.dumps(dict(current_gap_range_ms=[min(current), max(current)],
                     ordinary_mean_ms=sum(ordinary) / len(ordinary), scenarios=scenarios), indent=2))

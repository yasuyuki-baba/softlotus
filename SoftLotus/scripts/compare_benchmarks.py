#!/usr/bin/env python3
import argparse
import csv
import math
from pathlib import Path
import sys


def nonnegative(text: str) -> float:
    value = float(text)
    if not math.isfinite(value) or value < 0:
        raise ValueError("Expected a finite nonnegative value")
    return value


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description="Compare benchmark CSV files and detect regressions.")
    parser.add_argument("--current", required=True, help="Path to current metrics.csv")
    parser.add_argument("--previous", required=True, help="Path to previous metrics.csv")
    parser.add_argument("--report", required=True, help="Path to markdown report output")
    parser.add_argument("--avg-ratio", type=nonnegative, default=1.20, help="Allowed avg CPU regression ratio")
    parser.add_argument("--p99-ratio", "--peak-ratio", type=nonnegative, default=1.20,
                        help="Allowed regression ratio for the 99th percentile of elapsed block time")
    parser.add_argument("--latency-ms", type=nonnegative, default=1.0, help="Allowed latency increase in milliseconds")
    return parser.parse_args()


def read_metrics(path: Path) -> dict[str, list[dict[str, float]]]:
    rows: dict[str, list[dict[str, float]]] = {}
    fields = ("avg_cpu_percent", "wall_p99_percent", "peak_cpu_percent", "latency_ms", "overruns")
    with path.open(newline="", encoding="utf-8") as handle:
        reader = csv.DictReader(handle)
        for field in ("case", *fields):
            if (reader.fieldnames or []).count(field) != 1:
                raise ValueError(f"{path} needs exactly one {field} column. Regenerate this benchmark CSV.")
        for row in reader:
            case = (row["case"] or "").strip()
            if not case:
                raise ValueError(f"Missing case at line {reader.line_num} in {path}")
            metrics = {}
            for field in fields:
                try:
                    value = nonnegative(row[field])
                    if field == "overruns" and not value.is_integer():
                        raise ValueError
                except (TypeError, ValueError):
                    raise ValueError(f"Invalid {field} for {case} at line {reader.line_num} in {path}") from None
                metrics[field] = value
            rows.setdefault(case, []).append(metrics)
    return rows


def comparison_rows(current, previous):
    common = sorted(current.keys() & previous.keys())
    if not common:
        raise ValueError("No overlapping benchmark cases between current and previous artifacts.")
    for name in common:
        before, after = previous[name], current[name]
        # A single baseline applies to all repeats. Otherwise pair rounds in CSV order.
        if len(before) not in (1, len(after)):
            raise ValueError(f"Cannot match {name} repeats ({len(before)} previous, {len(after)} current)")
        for i, now in enumerate(after):
            label = f"{name} (run {i + 1})" if len(after) > 1 else name
            yield label, before[0 if len(before) == 1 else i], now


def main() -> int:
    args = parse_args()
    current_path = Path(args.current)
    previous_path = Path(args.previous)
    report_path = Path(args.report)
    report_path.parent.mkdir(parents=True, exist_ok=True)

    if not previous_path.exists():
        report_path.write_text(
            "# Benchmark comparison\n\nNo previous benchmark artifact was found. Skipping regression comparison.\n",
            encoding="utf-8",
        )
        print("No previous metrics found; skipping comparison.")
        return 0

    try:
        current = read_metrics(current_path)
        previous = read_metrics(previous_path)
        cases = list(comparison_rows(current, previous))
    except (OSError, ValueError, csv.Error) as error:
        print(error, file=sys.stderr)
        return 1

    regressions: list[str] = []
    lines = [
        "# Benchmark comparison",
        "",
        "| case | avg CPU | wall P99 | peak CPU (diagnostic) | latency | overruns |",
        "|---|---:|---:|---:|---:|---:|",
    ]

    for case_name, old, now in cases:
        latency_delta = now["latency_ms"] - old["latency_ms"]
        overruns_delta = now["overruns"] - old["overruns"]

        lines.append(
            f"| {case_name} | {old['avg_cpu_percent']:.4f} -> {now['avg_cpu_percent']:.4f} | "
            f"{old['wall_p99_percent']:.4f} -> {now['wall_p99_percent']:.4f} | "
            f"{old['peak_cpu_percent']:.4f} -> {now['peak_cpu_percent']:.4f} | "
            f"{old['latency_ms']:.4f} -> {now['latency_ms']:.4f} | "
            f"{int(old['overruns'])} -> {int(now['overruns'])} |"
        )

        if old["avg_cpu_percent"] > 0 and now["avg_cpu_percent"] > old["avg_cpu_percent"] * args.avg_ratio:
            regressions.append(
                f"{case_name}: avg CPU regression ({old['avg_cpu_percent']:.4f} -> {now['avg_cpu_percent']:.4f})"
            )
        if old["wall_p99_percent"] > 0 and now["wall_p99_percent"] > old["wall_p99_percent"] * args.p99_ratio:
            regressions.append(
                f"{case_name} wall P99 regression ({old['wall_p99_percent']:.4f} -> {now['wall_p99_percent']:.4f})"
            )
        if latency_delta > args.latency_ms:
            regressions.append(
                f"{case_name}: latency regression ({old['latency_ms']:.4f} -> {now['latency_ms']:.4f})"
            )
        if overruns_delta > 0:
            regressions.append(
                f"{case_name}: overruns increased ({int(old['overruns'])} -> {int(now['overruns'])})"
            )

    if regressions:
        lines.extend(["", "## Regressions", ""])
        lines.extend([f"- {item}" for item in regressions])
    else:
        lines.extend(["", "No regressions detected."])

    report_path.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))
    return 2 if regressions else 0


if __name__ == "__main__":
    raise SystemExit(main())

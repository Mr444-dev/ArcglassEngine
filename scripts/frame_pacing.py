"""Summarize an Arcglass capture using nearest-rank percentiles."""
import csv
import math
import statistics
import sys
from pathlib import Path


def summarize(path):
    with path.open(encoding="utf-8", newline="") as stream:
        samples = []
        for index, row in enumerate(csv.DictReader(stream), 1):
            value = float(row["wall_ms"])
            if int(row["frame"]) != index or not math.isfinite(value) or value <= 0:
                raise ValueError(f"{path}: invalid sample {index}")
            samples.append(value)
    if len(samples) != 300:
        raise ValueError(f"{path}: expected 300 frames, found {len(samples)}")
    samples.sort()
    median = statistics.median(samples)
    p95 = samples[math.ceil(0.95 * len(samples)) - 1]
    slow = sum(value > 20 for value in samples)
    print(f"| {path.name} | {median:.3f} | {p95:.3f} | {max(samples):.3f} | {slow} |")


if __name__ == "__main__":
    print("| Capture | Median ms | p95 ms | Maximum ms | Over 20 ms |")
    print("| --- | ---: | ---: | ---: | ---: |")
    for arg in sys.argv[1:]:
        summarize(Path(arg))

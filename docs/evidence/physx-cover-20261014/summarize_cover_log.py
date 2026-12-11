#!/usr/bin/env python3
"""Recompute interval evidence; counts are observations, not unique actors."""
import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path
import re
import statistics


def values(line):
    return dict(re.findall(r"(\w+)=([^ ]+)", line))


def stats(rows, key):
    numbers = sorted(float(row[key]) for row in rows if key in row)
    if not numbers:
        return {}
    return {"n": len(numbers), "min": numbers[0],
            "median": statistics.median(numbers),
            "p95": numbers[min(len(numbers) - 1, int(len(numbers) * 0.95))],
            "max": numbers[-1]}


def summarize(path):
    raw = path.read_bytes()
    lines = raw.decode().splitlines()
    frames = [values(line) for line in lines if line.startswith("fps=")]
    ready = [row for row in frames if row.get("cover_ready") == "1"]
    unavailable = [row for row in frames if row.get("cover_ready") == "0"]
    transient = []
    for index, line in enumerate(lines):
        if "cover_error=" not in line:
            continue
        error = line.split("cover_error=", 1)[1]
        if error == "Cover scene unavailable":
            continue
        following = next((values(item) for item in lines[index + 1:]
                          if item.startswith("fps=")), {})
        transient.append({"line": index + 1, "error": error,
                          "next_logged_cover_ready": following.get("cover_ready")})
    errors = Counter(line.split("cover_error=", 1)[1] for line in lines
                     if "cover_error=" in line)
    return {
        "source": path.name, "source_sha256": hashlib.sha256(raw).hexdigest(),
        "intervals": len(frames), "valid_game_intervals": sum(row.get("valid") == "1" for row in frames),
        "cover_ready_intervals": len(ready), "cover_unavailable_intervals": len(unavailable),
        "sampled_error_counts": dict(errors),
        "nonzero_targets_when_cover_unavailable": sum(row.get("aim_target", "0") != "0" for row in unavailable),
        "nonzero_target_intervals": sum(row.get("aim_target", "0") != "0" for row in frames),
        "fallback_intervals": sum(row.get("cover_fallback") == "1" for row in frames),
        "ready_interval_stats": {key: stats(ready, key) for key in (
            "fps", "sample_hz", "sample_ms", "sample_age_ms", "cover_hz", "cover_ms", "cover_age_ms")},
        "last_interval": frames[-1] if frames else {},
        "last_menu_config": next((values(line) for line in reversed(lines)
                                  if line.startswith("draw_config ")), {}),
        "transient_error_observations": transient,
        "limits": ["One-second interval samples do not enumerate every worker update or gyro packet.",
                   "Nonzero target and fallback counts are observations, not unique players.",
                   "FPS is the overlay presentation loop rate, not game FPS or physical scanout rate.",
                   "cover_hz is successful collision updates per interval; cover_ms is the last attempted update."]
    }


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("log", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    result = json.dumps(summarize(args.log), ensure_ascii=False, indent=2) + "\n"
    if args.output:
        args.output.write_text(result, encoding="utf-8")
    else:
        print(result, end="")

import json
import pathlib
import sys

ALLOWED_MEDIAN_MS = {"kms": 5.0}
ALLOWED_P95_MS = {"kms": 12.0}
PANEL_MEDIAN_MS = 2.0
PANEL_P95_MS = 5.0
SLOWEST_MEDIAN_PRESS_MS = 60.0


def rows(paths):
    return [json.loads(line.replace(":nan", ":NaN")) for path in paths for line in pathlib.Path(path).read_text().splitlines() if line.startswith("{")]


def nan_free(value):
    return value == value


build = pathlib.Path(sys.argv[1])
before = {r["path"]: r for r in rows(sorted(build.glob("*before.jsonl")))}
after = rows(sorted(build.glob("*after.jsonl")))
columns = ["median_ms", "min_ms", "max_ms", "p95_abs_ms", "missed", "beats", "press_to_screen_median_ms", "cpu_us_per_s", "wakeups_per_s"]
print("| path | version | " + " | ".join(columns) + " |")
print("|---" * (len(columns) + 2) + "|")
problems = []
for r in after:
    for name, row in (("before", before.get(r["path"])), ("after", r)):
        if row:
            print(f"| {r['path']} | {name} | " + " | ".join(str(row[c]) for c in columns) + " |")
    path = r["path"]
    if r["beats"] < 10:
        problems.append(f"{path}: only {r['beats']} beats seen")
    if r["missed"]:
        problems.append(f"{path}: {r['missed']} beats never shown")
    if abs(r["median_ms"]) > ALLOWED_MEDIAN_MS.get(path, PANEL_MEDIAN_MS):
        problems.append(f"{path}: median error {r['median_ms']} ms")
    if r["p95_abs_ms"] > ALLOWED_P95_MS.get(path, PANEL_P95_MS):
        problems.append(f"{path}: 95 % of beats within {r['p95_abs_ms']} ms only")
    press = r["press_to_screen_median_ms"]
    if nan_free(press) and press > SLOWEST_MEDIAN_PRESS_MS:
        problems.append(f"{path}: a press takes {press} ms to show")
if not after:
    problems.append("no measurement")
for problem in problems:
    print(f"\nFAIL {problem}")
sys.exit(1 if problems else 0)

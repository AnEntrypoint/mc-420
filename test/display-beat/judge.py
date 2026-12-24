import json
import pathlib
import sys

ALLOWED_MEDIAN_MS = {"kms": 5.0}
ALLOWED_P95_MS = {"kms": 12.0}
PANEL_MEDIAN_MS = 2.0
PANEL_P95_MS = 5.0
SLOWEST_MEDIAN_PRESS_MS = 35.0
PLAYING_WAKEUPS = {"kms": 8.0, "matrix": 8.0, "matrix at 115200": 8.0, "crystalfontz": 25.0, "hd44780": 18.0, "oled": 48.0}
RESTING_WAKEUPS = 4.0
VERSIONS = ["quarter", "polled", "after"]


def rows(path):
    return [json.loads(line.replace(":nan", ":NaN")) for line in path.read_text().splitlines() if line.startswith("{")]


def nan_free(value):
    return value == value


build = pathlib.Path(sys.argv[1])
seen = {(version, r["path"], r["scene"]): r for version in VERSIONS for path in build.glob(f"*{version}.jsonl") for r in rows(path)}
after = [r for (version, _, _), r in seen.items() if version == "after"]
columns = ["median_ms", "min_ms", "max_ms", "p95_abs_ms", "missed", "beats", "press_to_screen_median_ms", "cpu_us_per_s", "wakeups_per_s", "bare_sleep_p95_ms", "bare_sleep_max_ms"]
print("| path | scene | version | " + " | ".join(columns) + " |")
print("|---" * (len(columns) + 3) + "|")
problems = []
for r in after:
    path, scene = r["path"], r["scene"]
    for version in VERSIONS:
        row = seen.get((version, path, scene))
        if row:
            print(f"| {path} | {scene} | {version} | " + " | ".join(str(row[c]) for c in columns) + " |")
    halting = path.endswith(", halting cpus")
    ceiling = PLAYING_WAKEUPS[path.removesuffix(", halting cpus")] if scene == "playing" else RESTING_WAKEUPS
    if r["wakeups_per_s"] > ceiling:
        problems.append(f"{path} {scene}: {r['wakeups_per_s']} wakeups a second, at most {ceiling}")
    if scene != "playing":
        continue
    if r["beats"] < 10:
        problems.append(f"{path}: only {r['beats']} beats seen")
    if r["missed"]:
        problems.append(f"{path}: {r['missed']} beats never shown")
    if abs(r["median_ms"]) > ALLOWED_MEDIAN_MS.get(path, PANEL_MEDIAN_MS):
        problems.append(f"{path}: median error {r['median_ms']} ms")
    if r["p95_abs_ms"] > ALLOWED_P95_MS.get(path, PANEL_P95_MS) + (2.0 * r["bare_sleep_max_ms"] if halting else 0.0):
        problems.append(f"{path}: 95 % of beats within {r['p95_abs_ms']} ms only")
    press = r["press_to_screen_median_ms"]
    if nan_free(press) and press > SLOWEST_MEDIAN_PRESS_MS:
        problems.append(f"{path}: a press takes {press} ms to show")
if not after:
    problems.append("no measurement")
for problem in problems:
    print(f"\nFAIL {problem}")
sys.exit(1 if problems else 0)

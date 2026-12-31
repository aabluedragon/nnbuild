"""Verify the rendered E1M1 vase through prediction and confirmation."""
from pathlib import Path
import re
import sys

log = Path(sys.argv[1]).read_text(errors="replace")
reports = re.findall(r"; (\d+) ticks differed", log)
assert reports and set(reports) == {"0"}, "missing or divergent match states"
assert "ahead: sprite 306 (tile 537) touched" in log, "no predicted hits on the vase"

frames = []
in_chapel = False
for line in log.splitlines():
    if line.startswith("viewlog: at "):
        in_chapel = "xy 10752 23552 " in line
        if in_chapel:
            frames.append([float(line.split()[2]), False])
    elif in_chapel and line.startswith("tswatch: ") and " sprite 306 " in line and " tile 537 " in line:
        frames[-1][1] = True

visible = [t for t, drawn in frames if drawn]
assert "xy 10752 23552 ang 294.000 " in log, "view did not settle at the intended angle"
assert visible and visible[-1] - visible[0] > 100, "vase missing before the lethal blast"
assert frames[-1][0] - visible[-1] > 1000, "vase never stayed broken"
assert not any(not drawn and visible[0] < t < visible[-1] for t, drawn in frames), "the broken vase reappeared"
print(f"Blood: vase shattered once and stayed gone over {len(frames)} frames")

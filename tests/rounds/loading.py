"""Verify the frames drawn between two multiplayer levels with NNB_LOADLOG."""
import re


def check_loading(text, title=None):
    frames = re.findall(r"level progress: load .*?(\d+)%.*? for (.+)", text)
    if not frames:
        raise ValueError("no named loading frames between levels")
    title = title or frames[-1][1].strip()
    if any(name.strip().casefold() != title.casefold() for _, name in frames):
        raise ValueError(f"expected only {title} during the transition, got {frames}")
    values = [int(p) for p, _ in frames]
    if values != sorted(values) or values[0] != 0 or values[-1] != 100 or len(set(values)) < 3:
        raise ValueError(f"missing or backwards progress for {title}: {values}")
    return title

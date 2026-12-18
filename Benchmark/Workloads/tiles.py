"""Independent, byte-exact oracle for the layout.tiles@1 fixture."""

from functools import lru_cache
import struct


def check_manifest(case: dict) -> None:
    if (case["revision"] != 1 or case["axis"] != {
            "name": "tiles", "unit": "visible rectangles", "quantum": 1}
            or case["surface"] != {"width": 1280, "height": 840, "scale": 1}
            or case["parameters"] != {"columns": 64, "pitchX": 18, "pitchY": 12}
            or case["maximum"] != 4096
            or case["checks"] != ["all_tiles_visible", "stable_ids", "pulse_sequence", "no_errors"]):
        raise ValueError("fixture does not match layout.tiles@1")


def _rectangle(index: int, seed: int) -> tuple[int, ...]:
    row, column = divmod(index, 64)
    return (64 + column * 18, 36 + row * 12, 16, 10, 48 + (31 * column + seed) % 192,
            48 + (13 * row + 3 * seed) % 192, 32 + (29 * index + 7 * seed) % 192, 255)


def fixture_bytes(load: int, seed: int) -> bytes:
    """Canonical little-endian fixture, independent of C++ layout and padding."""
    return b"".join(struct.pack("<IHH6B", index, *_rectangle(index, seed))
                    for index in range(load))


def _fnv64(value: int, command: bytes) -> int:
    for byte in command:
        value = ((value ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return value


@lru_cache(maxsize=128)
def _prefix(load: int, seed: int) -> int:
    background = struct.pack("<4H4B", 0, 0, 1280, 840, 16, 24, 32, 255)
    value = _fnv64(14695981039346656037, background)
    for index in range(1, load):
        value = _fnv64(value, struct.pack("<4H4B", *_rectangle(index, seed)))
    return value


def expected_digest(load: int, seed: int, action_index: int) -> int:
    """Semantic primitive digest with the pulsing first tile folded in last."""
    pulse = struct.pack("<4H4B", 64, 36, 16, 10, 240 + action_index % 16,
                        (action_index >> 4) & 255, (action_index >> 12) & 255, 255)
    return _fnv64(_prefix(load, seed), pulse)


def estimate(load: int, frames: int) -> dict:
    """Conservative per-step accounting for this untextured single-window fixture."""
    return {"nodes": load + 66, "windows": 1, "additionalDescriptors": 0,
            "commandsPerFrame": load + 1,
            "recordingBytes": (frames + 1) * (4096 + (load + 1) * 512)}


SOURCES = ("Tiles.hpp", "Tiles.cpp", "tiles.py")

"""Independent oracles for the single-window synthetic frame families."""
from dataclasses import dataclass
import struct

VARIANTS = {
    "gpu.pixels": ("quads", "tiles", "glyphs"),
    "theme.switch": ("token", "swap", "same"),
    "list.filter": ("apply", "clear", "reverse"),
    "controls.buttons": ("enabled", "disabled", "active"),
    "controls.mixed": ("stable", "changing", "rolling"),
    "input.hover": ("fixed", "moving"),
    "text.labels": ("unique", "repeated", "changing"),
    "text.wrap": ("fixed", "alternating"),
    "gpu.overdraw": ("alpha", "opaque"),
}

PIXELS = {width * height: (width, height) for width, height in
          ((640, 420), (1280, 840), (1920, 1080), (2560, 1440), (3840, 2160))}
CONTRACTS = {
    "gpu.pixels": ("pixels", 8294400, {"layers": 8}),
    "image.capacity": ("requests", 256, {"side": 128, "pool": 256}),
    "image.resident": ("images", 255, {"side": 128, "pool": 256}),
    "image.stream": ("images", 64, {"side": 128, "pool": 256}),
    "frame.empty": ("children", 0, {}),
    "layout.width": ("children", 4096, {"pitch": 16}),
    "layout.depth": ("depth", 128, {"size": 128}),
    "layout.clip": ("clips", 32, {"tiles": 256}),
    "controls.buttons": ("buttons", 512, {"columns": 16}),
    "controls.mixed": ("rows", 128, {"controls": 4}),
    "theme.switch": ("rows", 64, {"controls": 4}),
    "viewport.common": ("pixels", 2048, {"previewSize": 128}),
    "viewport.native": ("pixels", 2048, {"previewSize": 128}),
    "viewport.resize": ("resizes", 32, {"small": 512, "large": 1024}),
    **{"list." + kind: ("rows", 2048 if kind == "full" else 100000,
                        {"rowHeight": 28, "viewportHeight": 560, "overscan": 3})
       for kind in ("full", "culled", "scroll", "filter")},
    "input.hover": ("regions", 2048, {"columns": 64}),
    "input.passthrough": ("observers", 64, {"size": 160}),
    "input.drag": ("moves", 2048, {"trackWidth": 640}),
    "text.labels": ("labels", 1024, {"characters": 24}),
    "text.wrap": ("words", 4096, {"columnWidth": 480}),
    "gpu.glyphs": ("glyphs", 4096, {"columns": 64}),
    "gpu.overdraw": ("layers", 64, {"alpha": 96}),
}


@dataclass(frozen=True)
class Scene:
    name: str
    variant: str = ""

    SOURCES = ("Scene.cpp", "Scene.hpp", "PixelExtent.hpp", "scenes.py")

    def for_variant(self, variant: str):
        choices = VARIANTS.get(self.name, ("",))
        if variant and variant not in choices:
            raise ValueError(f"unknown {self.name} variant {variant}")
        return Scene(self.name, variant or choices[0])

    def check_manifest(self, case: dict) -> None:
        axis, maximum, parameters = CONTRACTS[self.name]
        if (case["revision"] != 1 or case["axis"]["name"] != axis
                or case["axis"]["quantum"] != 1 or not case["axis"]["unit"]
                or case["surface"] != {"width": 1280, "height": 840, "scale": 1}
                or case["maximum"] != maximum or case["parameters"] != parameters
                or case.get("variants", []) != list(VARIANTS.get(self.name, ()))
                or type(case["checks"]) is not list or "no_errors" not in case["checks"]):
            raise ValueError(f"fixture does not match {self.name}@1")

    def counts(self, load: int, action: int) -> tuple[int, int, int]:
        if self.name == "image.capacity":
            return min(load, 255), min(load, 255), 0
        if self.name.startswith("list."):
            point = action % 600 if self.name == "list.scroll" else 0
            first = min(point, 600 - point)
            if self.name == "list.filter" and self.filtered(action):
                load = (load + 1) // 2
            submitted = (load if self.name == "list.full" else
                         min(load, first + 23) - max(0, first - 3))
            return submitted, min(20, load - first), first
        if self.name == "layout.width":
            return load, min(80, load), 0
        if self.name in ("controls.mixed", "theme.switch"):
            return load, min(30, load), 0
        if self.name == "text.labels":
            return load, min(600, load), 0
        return load, load, 0

    def filtered(self, action):
        return (self.variant == "apply" and action % 2 == 1 or
                self.variant == "clear" and action % 2 == 0)

    def filter_digest(self, load, action):
        order = (range(load - 1, -1, -1) if self.variant == "reverse" and action % 2 else
                 range(0, load, 2 if self.filtered(action) else 1))
        value = 14695981039346656037
        for index in order:
            value = ((value ^ index) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
        return len(order), value

    def fixture_bytes(self, load: int, seed: int) -> bytes:
        # Encode the fixed initialization parameters and the active prefix of model IDs.
        prefix = (self.name + "/" + self.variant).encode("ascii") + struct.pack("<I", seed)
        if self.name == "gpu.pixels":
            return prefix + struct.pack("<II", *PIXELS[load])
        if self.name.startswith("image."):
            count = 256 if self.name == "image.stream" else load
            # Every source is a binary PPM with this one RGB triplet repeated 128² times.
            prefix += b"P6\n128 128\n255\n" + bytes(channel for index in range(count) for channel in (
                index, (seed + index * 17) % 256, (seed + index * 73) % 256))
        return prefix + struct.pack(f"<{load}I", *range(load))

    def expected_digest(self, load: int, seed: int, action: int) -> int:
        values = (seed, load, action, *self.counts(load, action))
        data = (self.name + "/" + self.variant).encode("ascii") + struct.pack("<6I", *values)
        digest = 14695981039346656037
        for byte in data:
            digest = ((digest ^ byte) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
        return digest

    def estimate(self, load: int, frames: int) -> dict:
        if self.name.startswith("viewport."):
            return {"nodes": 3, "windows": 1, "additionalDescriptors": 8,
                    "commandsPerFrame": 4, "recordingBytes": (frames + 1) * 8192,
                    "outputBytesAtEightSlots": (1024 if self.name == "viewport.resize" else load) ** 2 * 4 * 8}
        if self.name == "gpu.pixels":
            if load not in PIXELS:
                raise ValueError("unapproved framebuffer extent")
            if self.variant in ("glyphs", "tiles") and load not in (2073600,8294400):
                raise ValueError("tile and glyph framebuffer controls use 1080p and 4K")
            return {"nodes": {"tiles":4162,"glyphs":130}.get(self.variant,10),
                    "windows": 1, "additionalDescriptors": 0,
                    "framebufferBytesAtEightSlots": load * 4 * 8,
                    "commandsPerFrame":4097 if self.variant in ("tiles","glyphs") else 9,
                    "recordingBytes": 0}
        submitted, visible, _ = self.counts(load, 3)
        nodes = {"layout.clip": 272 + load, "controls.buttons": 8 * load + 32,
                 "controls.mixed": 36 * load, "text.wrap": 2, "gpu.glyphs": 128,
                 "input.drag": 2, "theme.switch": 36 * load, "viewport.common": 2}.get(self.name, 2 * submitted if self.name == "text.labels"
                    or self.name.startswith("list.") else submitted + 64)
        commands = {"layout.clip": 256, "controls.buttons": 8 * load, "controls.mixed": 30 * visible,
                    "text.labels": 24 * visible, "text.wrap": min(4096, 4 * load),
                    "input.drag": 2, "theme.switch": 36 * load, "viewport.common": 2}.get(self.name, 25 * visible if self.name.startswith("list.")
                                        else visible)
        bytes_per_command = 208 if self.name == "text.labels" else 512
        images = self.name.startswith("image.")
        return {"nodes": nodes + 3, "windows": 1, "additionalDescriptors": load if images else 0,
                "fixtureBytes": 256 * 49167 if images else 0,
                "commandsPerFrame": commands + 1,
                "recordingBytes": (frames + 1) * (8192 + (commands + 1) * bytes_per_command)}

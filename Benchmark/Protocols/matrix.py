"""Declared release obligations. Every expansion retains unavailable assignments."""

from flowbench.catalog import require

SUITES = ("pilot", "smoke", "core", "portable", "limits", "diagnostics", "browser", "full")
CORE = (
    "frame.empty layout.tiles controls.mixed list.full list.culled list.scroll input.hover "
    "input.drag input.rate text.labels text.edit image.stream gpu.overdraw viewport.common "
    "windows.concurrent"
).split()
SMOKE = "frame.empty layout.tiles controls.buttons input.hover text.labels".split()
ORDINARY = {
    "frame.empty": 0,
    "layout.tiles": 256,
    "layout.width": 100,
    "layout.depth": 16,
    "layout.clip": 4,
    "controls.buttons": 32,
    "controls.mixed": 8,
    "list.full": 100,
    "list.culled": 100,
    "list.scroll": 1000,
    "input.hover": 100,
    "input.drag": 8,
    "input.passthrough": 4,
    "text.labels": 64,
    "text.wrap": 512,
    "gpu.overdraw": 4,
    "gpu.glyphs": 512,
    "theme.switch": 8,
    "list.filter": 1000,
    "viewport.common": 512,
    "image.stream": 8,
    "image.resident": 32,
    "image.capacity": 255,
    "gpu.pixels": 1075200,
    "viewport.native": 512,
    "viewport.resize": 8,
}
WEB = set(
    "frame.empty layout.tiles layout.width layout.depth layout.clip controls.buttons "
    "controls.mixed list.full list.culled list.scroll input.hover text.labels text.wrap "
    "gpu.overdraw gpu.glyphs gpu.pixels theme.switch list.filter viewport.common image.stream".split()
)
# Case, hosts, axis, ordinary point, full ladder, variants. C is calibrated on the target.
EXTRA = """
input.rate NB moves/s 125 60,125,250,500,1000,2000,4000
input.wheel NB wheels/s 60 15,30,60,120,240
input.overflow RN events C C-1,C,C+1
interaction.popup NRB items 16 4,16,32,64,128
interaction.shortcuts NR actions 8 1,8,16,32,64,128
text.edit NR lines 128 16,128,512,1024,2048,4096 ascii,multibyte
text.paste RN bytes 4096 16,128,512,1024,4096,16384 ascii,multibyte
font.first NB glyphs 64 8,16,32,64,128 cold,reuse
icon.raster NB icons 16 1,4,8,16,32,64 16px,48px
lifecycle.start NRB tiles 256 0,64,256,1024,4096 first,repeat,reopen
lifecycle.idle NB tiles 256 0,256,1024,4096
windows.concurrent NR windows 1 1,2,3,4
windows.restore NR cycles 4 1,4,8,16
windows.churn NR cycles 10 1,10,25,50,100
pressure.recover N tiles 256 256,512,1024,2048,4096 tiles,images
pressure.soak N level ordinary ordinary,confirmed list.scroll,input.drag,image.stream
dev.observer P tiles 256 64,256,1024,4096
dev.inspect P nodes 64 16,64,256,512,1024 inspect,catalogue
dev.history P ticks 64 16,64,256,512,1024 timeline
dev.theme P edits 8 1,8,32,64 unchanged,changed
micro.utf8 M bytes 256 16,64,256,1024,4096,16384 ascii,multibyte
micro.wrap M clusters 256 16,64,256,1024,4096 clusters
micro.keys M keys 256 1,16,256,1024,4096 shared,local,mismatch
micro.enqueue M events 8 1,8,32,128,512,1000,2048 moves
micro.hits M regions 100 1,16,100,256,512,1000 ends
build.cost X builds 1 1 static,shared,symbols,baker
"""
PROFILES = {
    "R": "recording",
    "N": "native-immediate",
    "B": "browser",
    "P": "profile-balanced",
    "M": "micro",
    "X": "build",
}


def inventory(catalog):
    result = {}
    number = lambda value: int(value) if value.isdecimal() else value
    for line in EXTRA.strip().splitlines():
        case, hosts, axis, ordinary, ladder, *variants = line.split()
        result[case] = dict(
            id=case,
            hosts=[PROFILES[key] for key in hosts],
            axis=axis,
            levels=[number(value) for value in ladder.split(",")],
            ordinary=number(ordinary),
            variants=variants[0].split(",") if variants else [None],
            revision=1,
        )
    for name, case in catalog.cases.items():
        hosts = [
            PROFILES[key]
            for key, host in (("N", "native"), ("R", "recording"))
            if host in case["hosts"]
        ]
        if name in WEB:
            hosts.append("browser")
        result[name] = dict(
            id=name,
            hosts=hosts,
            variants=case.get("variants", [None]),
            axis=case["axis"]["name"],
            revision=case["revision"],
            levels=case["levels"],
            ordinary=ORDINARY.get(name, case["levels"][0]),
        )
    return result


def selection(catalog, suite, profile_filter=None):
    """Deduplicate identical executions, keeping the names of all requesting suites."""
    require(suite in SUITES, "unknown suite")
    cases = inventory(catalog)
    selected = {}

    def add(group, name, profile, protocol, variant=None, dimension="reference", ordinary=False):
        if dimension in (
            "slots-1",
            "slots-3",
            "no-fsel",
            "no-icons",
            "neither",
            "shared",
            "runtime-baking",
        ):
            profile = "native-" + dimension
        if profile_filter and profile != profile_filter:
            return
        definition = cases[name]
        levels = [definition["ordinary"]] if ordinary else definition["levels"]
        variant = variant or definition["variants"][0]
        if protocol == "smoke":
            levels = levels[:2]
        if name == "pressure.recover":
            # A single point cannot exercise recovery, even on consumer defaults.
            levels = [8, 16, 32, 64] if variant == "images" else definition["levels"]
        if name == "gpu.pixels" and variant in ("tiles", "glyphs"):
            levels = [2073600] if ordinary else [2073600, 8294400]
        key = name, profile, variant, protocol, tuple(levels), dimension
        row = selected.setdefault(
            key,
            dict(
                case=name,
                revision=definition["revision"],
                profile=profile,
                protocol=protocol,
                variant=variant,
                loads=levels,
                dimension=dimension,
                obligations=[],
            ),
        )
        if group not in row["obligations"]:
            row["obligations"].append(group)

    groups = SUITES if suite == "full" else [suite]
    if "pilot" in groups:
        add("pilot", "layout.tiles", "native-immediate", "survey")
    if "smoke" in groups:
        for name in SMOKE:
            add("smoke", name, "recording", "smoke")
        for name, case in cases.items():
            if name.startswith("micro."):
                for variant in case["variants"]:
                    add("smoke", name, "micro", "smoke", variant)
    if "core" in groups:
        for name in CORE:
            add("core", name, "native-immediate", "survey")
    if "limits" in groups:
        for name in CORE:
            add("limits", name, "native-immediate", "refine")
        for name in ("input.overflow", "image.capacity", "pressure.recover", "pressure.soak"):
            for variant in cases[name]["variants"]:
                add("limits", name, "native-immediate", "operations", variant)
    if "diagnostics" in groups:
        for name in CORE:
            for mode in ("performance", "memory", "visual"):
                add("diagnostics", name, "profile-balanced", mode)
        for name in cases:
            if name.startswith("dev."):
                for variant in cases[name]["variants"]:
                    add("diagnostics", name, "profile-balanced", "operations", variant)
    for name, row in cases.items():
        for variant in row["variants"]:
            if "portable" in groups:
                for profile in ("recording", "micro"):
                    if profile in row["hosts"]:
                        add(
                            "portable",
                            name,
                            profile,
                            "recording" if profile == "recording" else "operations",
                            variant,
                        )
            if "browser" in groups and "browser" in row["hosts"]:
                add("browser", name, "browser", "survey", variant)
            if suite != "full":
                continue
            if name == "build.cost":
                add("full", name, "build", "operations", variant)
            if "native-immediate" in row["hosts"]:
                protocol = (
                    "operations"
                    if name.startswith("pressure.") or name in ("input.overflow", "image.capacity")
                    else "survey"
                )
                add("full", name, "native-immediate", protocol, variant)
                add("defaults", name, "native-defaults", protocol, variant, ordinary=True)
    if "browser" in groups:
        add("browser", "viewport.resize", "browser", "survey")
    if suite == "full":
        for name in CORE:
            add("fifo", name, "native-fifo", "survey")
            for dimension in (
                "slots-1",
                "slots-2",
                "slots-3",
                "shared",
                "lto",
                "linux-clang",
                "windows-msvc",
            ):
                add(
                    "secondary",
                    name,
                    "native-immediate",
                    "survey",
                    dimension=dimension,
                    ordinary=dimension not in ("linux-clang", "windows-msvc"),
                )
            add("secondary", name, "symbols", "survey", ordinary=True)
        for dimension, subset in {
            "installed-sdk": "lifecycle.start frame.empty",
            "no-fsel": "layout.tiles layout.width layout.depth input.hover",
            "no-icons": "controls.buttons text.labels",
            "neither": "layout.tiles",
            "runtime-baking": "lifecycle.start text.labels font.first",
            "interop": "viewport.common viewport.native",
            "baked-changes": "lifecycle.start controls.mixed",
            "sanitizer": "layout.tiles input.overflow",
        }.items():
            for name in subset.split():
                add("secondary", name, "native-immediate", "smoke", dimension=dimension)
        for level, observer_profile in (
            ("off", "native-immediate"),
            ("0", "profile-minimal"),
            ("1", "profile-summary"),
            ("2", "profile-balanced"),
            ("3", "profile-deep"),
            ("clay", "profile-tools"),
            ("errors", "profile-balanced"),
            ("gpu", "profile-balanced"),
            ("memory", "profile-balanced"),
        ):
            add(
                "observers",
                "dev.observer",
                observer_profile,
                "operations",
                dimension="timing-" + level,
            )
        for name in SMOKE:
            add("correctness", name, "debug", "smoke")
        for dimension in ("linux-clang", "windows-msvc"):
            for row in list(selected.values()):
                if (
                    "portable" in row["obligations"]
                    or row["case"] in ("lifecycle.start", "build.cost")
                    and row["dimension"] == "reference"
                ):
                    add(
                        "secondary",
                        row["case"],
                        row["profile"],
                        row["protocol"],
                        row["variant"],
                        dimension,
                    )
    require(selected, "empty suite for this profile")
    return list(selected.values())

"""Expand a protocol into independent process visits in a reproducible order."""

from flowbench.catalog import canonical, integer, require, sha256


def geometric_loads(start: int, maximum: int, factor: int, quantum: int) -> list[int]:
    require(integer(start) and integer(maximum, start) and integer(quantum)
            and maximum % quantum == 0 and integer(factor, 2), "invalid ramp range")
    current = (start + quantum - 1) // quantum * quantum
    result = []
    while current < maximum:
        result.append(current)
        current = min(maximum, current * factor)
    return [*result, maximum]


def sweeps(loads, protocol, host, seed):
    sequence = protocol["sequence"]
    if sequence == "smoke":
        loads = loads[:2]
    if sequence == "timed":
        require(len(loads) <= 2, "choose at most two confirmed soak loads")
    ascending = [(load, "ascending") for load in loads]
    for repeat in range(protocol["repeats"]):
        if host == "recording" or sequence in ("isolated", "balanced", "timed"):
            order = reversed(loads) if sequence == "balanced" and repeat % 2 else loads
            for load in order:
                yield [(load, "isolated")]
        elif sequence == "staircases":
            require(len(loads) >= 2, "recovery requires two or more levels")
            yield (ascending + [(loads[0], "recovery")]) * 3
        elif sequence == "history":
            yield ascending + [(load, "descending") for load in loads[-2::-1]]
            # Hash sorting is portable across Python versions and uses no global RNG.
            order = sorted(loads, key=lambda load: sha256(canonical([seed, repeat, load])))
            yield [(load, "permuted") for load in order]
        elif sequence == "ramp-recover":
            yield ascending + [(loads[0], "recovery")]
        else:
            yield ascending

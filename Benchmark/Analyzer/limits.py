"""Report only tested bounds and propose fresh independent confirmation loads."""

from statistics import median

from flowbench.catalog import require


def _bends(points):
    history, bends = [], []
    for item in points:
        slope = item.get("marginalUs")
        if slope is None or slope <= 0:
            history.clear()
            continue
        if len(history) >= 4 and min(slope, history[-1]) >= 2 * median(history[-4:-1]):
            bends.append(item["load"])
        history.append(slope)
    return bends


def limits(points, *, eligible=True):
    """Describe the primary series without interpolating across missing or mixed repeats."""
    rows = sorted(points, key=lambda row: row["load"])
    require(len({row["load"] for row in rows}) == len(rows), "select one limit series")
    complete = [p["load"] for p in rows if p["status"] == "complete"]
    above, below, prefix, brackets = [], [], [], []
    unresolved = []
    previous = None
    reversal = False
    for index, row in enumerate(rows):
        value = row["load"]
        verdict = row["throughput"]
        if verdict == "above":
            reversal |= bool(below)
            above.append(value)
            if index == len(prefix):
                prefix.append(value)
        elif verdict == "below":
            below.append(value)
            if previous and previous["throughput"] == "above":
                brackets.append([previous["load"], value])
        else:
            unresolved.append(value)
        previous = row
    if not eligible or not rows:
        status = "unavailable"
    elif reversal:
        status = "non_monotonic"
    elif unresolved:
        status = "unresolved"
    elif brackets:
        status = "bracketed"
    elif above:
        status = "at_least"
    else:
        status = "below_minimum"
    failure = next((p for p in rows if p["status"] != "complete"), None)
    return {"schemaVersion": 1, "status": status, "brackets": brackets if eligible else [],
            "highestPass": above[-1] if above and eligible else None,
            "lastPass": prefix[-1] if prefix and eligible else None,
            "firstBelow": below[0] if below and eligible else None,
            "largestComplete": complete[-1] if complete else None,
            "firstHitch": next((p["load"] for p in rows if p.get("late")), None),
            "firstFailure": failure["load"] if failure else None,
            "failureReason": failure.get("reason") if failure else None,
            "unresolved": unresolved if eligible else [],
            "firstTerminalDecline": next((p["load"] for p in rows if p["throughput"] == "above"
                                          and p.get("terminal") in ("below", "mixed")), None),
            "candidateBends": _bends(rows), "displayPacing": "unavailable"}


def refinement(limits, quantum=1, iteration=0, allowed=None):
    """First confirm both endpoints. Subsequent calls require the latest confirmed bracket."""
    require(quantum > 0 and iteration >= 0, "invalid refinement settings")
    if limits["status"] != "bracketed" or len(limits["brackets"]) != 1:
        return []
    low, high = limits["brackets"][0]
    require(0 <= low < high and low % quantum == high % quantum == 0,
            "invalid endpoint quantization")
    if not iteration:
        return [low, high]
    if iteration > 6 or high - low <= quantum or (high - low) * 20 <= low:
        return []
    if allowed is not None:
        candidates = [value for value in allowed if low < value < high and not value % quantum]
        if not candidates:
            return []
        return [min(candidates, key=lambda value: (abs(value * 2 - low - high), value))]
    return [((low + high) // (2 * quantum)) * quantum]

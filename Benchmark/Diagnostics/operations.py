"""Recompute developer tool and first-use reports from checked raw streams."""
from . import resources, tools
from flowbench.catalog import canonical, decode, require, sha256


def replay(folder):
    asset = (folder / "resources.json").is_file()
    request = decode((folder / ("resources.json" if asset else "journey.json")).read_bytes())
    name = request["case"]
    implementation = resources if asset else tools
    modes, approved = resources.CASES[name] if asset else reversed(tools.CASES[name])
    selected = request["variants" if asset else "modes"]
    loads = request["loads"]
    require(selected and len(set(selected)) == len(selected) and set(selected) <= set(modes)
            and loads and loads == sorted(set(loads)) and set(loads) <= set(approved),
            "invalid operation request")
    results = []
    code = 0
    for mode in selected:
        for load in loads:
            directory = folder / f"{mode}-{load}"
            item = decode((directory / "result.json").read_bytes())
            require(item["planHash"] == sha256(canonical(request))
                    and (name, mode, load) == (item["case"], item["variant"], item["load"]),
                    "operation identity changed")
            if item["status"] == "complete":
                checked = implementation.summarize(directory, mode, load)
                require(all(item[key] == value for key, value in checked.items()),
                        "operation observations changed")
            else:
                code = 4
            results.append(item)
    implementation.publish(folder, name, results)
    return code

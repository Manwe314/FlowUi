"""Independent process for static charts of native input deliveries and ingress capacity."""

from pathlib import Path
import sys

from plots import AMBER, NAVY, TEAL, np, plt, read


def plot(directory, title):
    rows = read(directory / "inputs.csv")
    loads = sorted({int(row["load"]) for row in rows})
    overflow = "reset" in rows[0]

    def values(field):
        return [np.median([float(item[field]) for item in rows if int(item["load"]) == value])
                for value in loads]

    fig, panels = plt.subplots(2, 1, figsize=(10, 7), sharex=True)
    top, bottom = panels
    try:
        fig.suptitle(f"{title} · {len(rows)} samples", weight="bold", fontsize=15)
        if "cycles" in rows[0]:
            top.plot(loads, values("p95CycleMs"), "o-", color=TEAL, label="Median p95")
            top.plot(loads, values("meanCycleMs"), "s--", color=NAVY, label="Median mean")
            top.set_ylabel("Cycle cost (ms)")
            for key, marker in zip([name for name in rows[0] if name.endswith("MeanUs")],
                                   ("o", "s", "^", "x", "D", "v")):
                bottom.plot(loads, values(key), marker=marker, label=key.removesuffix("MeanUs"))
            bottom.set_ylabel("Median mean (µs)")
            bottom.set_xlabel("Payload bytes" if "pasteMeanUs" in rows[0] else "Document lines")
            if len(loads) > 2:
                bottom.set_xscale("log", base=2)
        elif overflow:
            top.bar(loads, values("accepted"), color=TEAL, label="Accepted")
            top.set_ylabel("Events")
            bottom.bar(loads, values("rejected"), color=AMBER, label="Rejected")
            bottom.set_yticks([0, 1])
            bottom.set_xlabel("Burst size in events")
            bottom.set_ylabel("Events")
        else:
            top.plot(loads, values("p95ResponseMs"), "o-", color=TEAL, label="p95 newest")
            top.plot(loads, values("p99ResponseMs"), "s--", color=NAVY, label="p99 newest")
            top.plot(loads, values("p99OldestMs"), "^:", color=AMBER, label="p99 oldest")
            top.set_ylabel("Median response (ms)")
            bottom.plot(loads, values("fpsDuringDemand"), "o-", color=TEAL, label="During demand")
            bottom.plot(loads, values("fpsIncludingDrain"), "s--", color=NAVY, label="Including drain")
            bottom.set_ylabel("Median post-draw FPS")
            bottom.set_xlabel("Scheduled events / second")
            if len(loads) > 2:
                bottom.set_xscale("log", base=2)
        bottom.set_xticks(loads, [str(value) for value in loads])
        for panel in panels:
            panel.spines[["top", "right", "left"]].set_visible(False)
            panel.tick_params(length=0, pad=6)
            panel.set_ylim(bottom=0)
            panel.legend(loc="lower left", bbox_to_anchor=(0, 1.01), ncol=3, frameon=False)
        fig.tight_layout(pad=1.5)
        for extension in ("png", "svg"):
            fig.savefig(directory / f"inputs.{extension}", dpi=140)
    finally:
        plt.close(fig)


if __name__ == "__main__":
    plot(Path(sys.argv[1]), sys.argv[2])

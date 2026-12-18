"""Headless chart of elapsed time and installed bytes for a single build configuration."""

from pathlib import Path
import sys

from plots import AMBER, NAVY, TEAL, np, plt, read


def plot(directory, title):
    rows = read(directory / "phases.csv")
    phases = list(dict.fromkeys(row["phase"] for row in rows))
    values = np.array([[int(row["elapsedNs"]) / 1e9 for row in rows if row["phase"] == item]
                       for item in phases])
    fig, (wall, sizes) = plt.subplots(1, 2, figsize=(11, 5), gridspec_kw={"width_ratios": [2, 1]})
    try:
        fig.suptitle(f"{title}  ·  {values.shape[1]} samples", fontsize=15, weight="bold")
        seconds = np.median(values, axis=1)
        spread = (seconds - values.min(axis=1), values.max(axis=1) - seconds)
        bars = wall.barh(phases, seconds, xerr=spread, color=TEAL, ecolor=AMBER, capsize=3)
        wall.bar_label(bars, fmt="%.3f", padding=5)
        wall.set_xlabel("Median seconds  ·  bars span min–max")
        wall.set_xlim(right=1.28 * values.max())
        wall.invert_yaxis()
        fields = ["installedBytes", "assetBytes", "executableBytes"]
        asset_data = [np.median([int(row[field]) for row in rows]) / 2**20 for field in fields]
        bars = sizes.bar(["SDK", "Assets", "Consumer"], asset_data, color=[NAVY, TEAL, AMBER])
        sizes.bar_label(bars, fmt="%.2f", padding=4)
        sizes.set_ylim(top=1.15 * max(asset_data))
        sizes.set_ylabel("Median size (MiB)")
        for panel in (wall, sizes):
            panel.spines[["top", "right", "left"]].set_visible(False)
            panel.tick_params(length=0, pad=6)
        fig.tight_layout(pad=1.5)
        for extension in ("png", "svg"):
            fig.savefig(directory / f"build.{extension}", dpi=140)
    finally:
        plt.close(fig)


if __name__ == "__main__":
    plot(Path(sys.argv[1]), sys.argv[2])

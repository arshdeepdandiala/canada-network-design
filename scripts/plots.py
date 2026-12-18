#!/usr/bin/env python3
"""Draws the two README charts from the committed results.

    pip install matplotlib
    python3 scripts/plots.py          # results/scaling.svg and results/network_map.svg
"""

import csv
from pathlib import Path

import matplotlib.pyplot as plt

ROOT = Path(__file__).resolve().parent.parent
BLUE, ORANGE, AQUA, YELLOW, VIOLET = "#257de0", "#f47230", "#00b894", "#f2a600", "#6a4ce2"
TEXT, MUTED, GRID = "#191919", "#666666", "#e6e6e6"

plt.rcParams.update({"font.size": 10, "axes.edgecolor": MUTED, "axes.labelcolor": TEXT, "xtick.color": MUTED,
                     "ytick.color": MUTED, "axes.spines.top": False, "axes.spines.right": False,
                     "svg.fonttype": "none"})


def read(path):
    with path.open() as f:
        return list(csv.DictReader(f))


def scaling_chart():
    rows = read(ROOT / "results" / "scaling.csv")
    series = [("milp", "Full MILP in HiGHS", BLUE, "o"), ("benders-multi-t1", "Benders, 1 thread", ORANGE, "s"),
              ("benders-multi-t4", "Benders, 4 threads", AQUA, "D"),
              ("benders-single-t4", "Benders single-cut, 4 threads", VIOLET, "^")]
    fig, ax = plt.subplots(figsize=(7.2, 4.2))
    for method, label, color, marker in series:
        pts = [(int(r["scenarios"]), float(r["seconds"]), r["status"] == "Optimal") for r in rows
               if r["method"] == method]
        if not pts:
            continue
        xs, ys = [p[0] for p in pts], [p[1] for p in pts]
        ax.plot(xs, ys, color=color, lw=2, marker=marker, ms=6, label=label)
        for x, y, ok in pts:
            if not ok:
                ax.annotate("time limit", (x, y), textcoords="offset points", xytext=(4, 6), color=MUTED, fontsize=8)
    ax.set_xscale("log")
    ax.set_yscale("log")
    ax.set_xlabel("Demand scenarios")
    ax.set_ylabel("Seconds to a 0.01% gap")
    ax.grid(True, which="major", color=GRID, lw=0.8)
    ax.legend(frameon=False, loc="upper left")
    ax.set_title("Time to solve the network design model as scenarios grow", loc="left", color=TEXT)
    fig.tight_layout()
    fig.savefig(ROOT / "results" / "scaling.svg")
    print("wrote results/scaling.svg")


# Label positions (points) for the crowded Windsor-Quebec corridor.
LABEL_OFFSETS = {"Kitchener": (-6, -12, "right"), "Mississauga": (6, -12, "left"), "Barrie": (-6, 6, "right"),
                 "Ottawa": (-4, 8, "right"), "Montréal": (6, -10, "left"), "Québec": (4, 8, "left"),
                 "London": (-6, -12, "right"), "Kingston": (2, -13, "left")}


def map_chart():
    cities = read(ROOT / "data" / "canada" / "cities.csv")
    sites = {s["name"]: s for s in read(ROOT / "data" / "canada" / "sites.csv")}
    designs = {r["design_name"]: r["design"].split(", ") for r in read(ROOT / "results" / "designs_oos.csv")}
    today = designs["today's network"]
    new = next(v for k, v in designs.items() if k.startswith("stochastic"))
    fig, ax = plt.subplots(figsize=(9.0, 4.8))
    ax.scatter([float(c["lon"]) for c in cities], [float(c["lat"]) for c in cities],
               s=[3.0 + float(c["population"]) ** 0.5 / 6 for c in cities], color="#c9c9c9", lw=0,
               label="Cities (size = population)")
    groups = [("Kept", [n for n in new if n in today], BLUE), ("Added", [n for n in new if n not in today], ORANGE),
              ("Closed", [n for n in today if n not in new], MUTED)]
    for label, names, color in groups:
        if not names:
            continue
        ax.scatter([float(sites[n]["lon"]) for n in names], [float(sites[n]["lat"]) for n in names], s=70,
                   color=color, edgecolor="white", lw=1.5, marker="s", label=f"{label} DC", zorder=3)
        for n in names:
            dx, dy, ha = LABEL_OFFSETS.get(n, (6, 4, "left"))
            ax.annotate(n, (float(sites[n]["lon"]), float(sites[n]["lat"])), textcoords="offset points",
                        xytext=(dx, dy), fontsize=8, color=TEXT, ha=ha)
    ax.set_xlabel("Longitude")
    ax.set_ylabel("Latitude")
    ax.set_aspect(1.5)
    ax.grid(True, color=GRID, lw=0.8)
    ax.legend(frameon=False, loc="lower left", fontsize=8)
    ax.set_title("Today's network vs the design for year-5 demand", loc="left", color=TEXT)
    fig.tight_layout()
    fig.savefig(ROOT / "results" / "network_map.svg")
    print("wrote results/network_map.svg")


if __name__ == "__main__":
    map_chart()
    if (ROOT / "results" / "scaling.csv").exists():
        scaling_chart()

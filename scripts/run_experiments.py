#!/usr/bin/env python3
"""Runs the M5 experiments with the release build of `netdesign` and writes CSVs to results/.

    cmake --preset release && cmake --build --preset release
    python3 scripts/run_experiments.py --part scaling       # full MILP vs Benders as scenarios grow (~30 min)
    python3 scripts/run_experiments.py --part designs       # today's, mean-value and stochastic designs, out of sample
    python3 scripts/run_experiments.py --part sensitivity   # cost and demand changes, closing the Toronto-area DC

Each part prints a Markdown table. Only the standard library is needed.
"""

import argparse
import csv
import io
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INSTANCE = ROOT / "data" / "canada"
SOLVE_FIELDS = ["method", "demand", "scenarios", "objective", "bound", "gap", "seconds", "status", "design"]
EVAL_FIELDS = ["scenarios", "dcs", "fixed", "transport", "total", "p95_total", "third_party", "design"]


def run(binary, *args):
    out = subprocess.run([binary, *map(str, args)], capture_output=True, text=True, check=True).stdout
    return next(csv.reader(io.StringIO(out.strip().splitlines()[-1])))


def solve(binary, *args):
    return dict(zip(SOLVE_FIELDS, run(binary, "solve", INSTANCE, "--csv", *args)))


def evaluate(binary, design, *args):
    return dict(zip(EVAL_FIELDS, run(binary, "evaluate", INSTANCE, "--csv", "--open", design.replace(", ", ","),
                                     *args)))


def write(rows, path):
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()))
        w.writeheader()
        w.writerows(rows)
    print(f"wrote {path}")


def scaling(binary, args):
    rows = []
    milp_gave_up = args.no_milp
    benders = [("benders-multi-t1", ["--threads", 1]), ("benders-multi-t4", ["--threads", 4]),
               ("benders-single-t4", ["--single-cut", "--threads", 4]),
               ("benders-multi-nolp-t4", ["--no-lp-phase", "--threads", 4])]
    for s in args.scenarios:
        if not milp_gave_up:
            r = solve(binary, "--method", "milp", "--scenarios", s, "--time", args.milp_time)
            rows.append(r)
            print(r, flush=True)
            milp_gave_up = r["status"] != "Optimal"
        if s <= 10 and not args.no_milp:
            r = solve(binary, "--method", "milp", "--weak", "--scenarios", s, "--time", args.milp_time)
            rows.append(r)
            print(r, flush=True)
        for _, extra in benders:
            r = solve(binary, "--method", "benders", "--scenarios", s, "--time", args.milp_time, *extra)
            rows.append(r)
            print(r, flush=True)
    write(rows, ROOT / "results" / ("scaling_benders.csv" if args.no_milp else "scaling.csv"))
    print("\n| Scenarios | Method | Seconds | Gap | Objective |\n|---|---|---|---|---|")
    for r in rows:
        print(f"| {r['scenarios']} | {r['method']} | {float(r['seconds']):.1f} | {100 * float(r['gap']):.3f}% | "
              f"{float(r['objective']) / 1e6:.3f}M |")


def designs(binary, args):
    s = args.design_scenarios
    found = {
        "today's network": solve(binary, "--method", "milp", "--demand", "today"),
        "mean-value design": solve(binary, "--method", "milp", "--demand", "mean"),
        f"stochastic design ({s} scenarios)": solve(binary, "--method", "benders", "--scenarios", s,
                                                    "--threads", 4, "--history",
                                                    ROOT / "results" / "benders_history.csv"),
    }
    rows = []
    for name, r in found.items():
        e = evaluate(binary, r["design"], "--oos", "--threads", 4)
        rows.append({"design_name": name, **e})
    write(rows, ROOT / "results" / "designs_oos.csv")
    base = float(rows[0]["total"])
    print("\n| Design | DCs | Expected cost | 95th percentile | Third-party pallets | vs today's network |")
    print("|---|---|---|---|---|---|")
    for r in rows:
        print(f"| {r['design_name']} | {r['dcs']} | ${float(r['total']) / 1e6:.2f}M | "
              f"${float(r['p95_total']) / 1e6:.2f}M | {float(r['third_party']):,.0f} | "
              f"{100 * (float(r['total']) / base - 1):+.2f}% |")
        print(f"|  | {r['design']} | | | | |")


def sensitivity(binary, args):
    s = args.sensitivity_scenarios
    today = solve(binary, "--method", "milp", "--demand", "today")["design"]
    cases = [("base", []), ("fixed cost x0.5", ["--fixed-scale", 0.5]), ("fixed cost x2", ["--fixed-scale", 2]),
             ("transport x0.5", ["--transport-scale", 0.5]), ("transport x2", ["--transport-scale", 2]),
             ("demand +20%", ["--demand-scale", 1.2]), ("Mississauga unavailable", ["--close", "Mississauga"])]
    rows = []
    for name, flags in cases:
        r = solve(binary, "--method", "benders", "--scenarios", s, "--threads", 4, *flags)
        mean = solve(binary, "--method", "milp", "--demand", "mean", "--scenarios", s, *flags)
        mean_eval = evaluate(binary, mean["design"], "--scenarios", s, "--threads", 4,
                             *[f for f in flags if f != "--close" and f != "Mississauga"])
        keep = evaluate(binary, today, "--scenarios", s, "--threads", 4,
                        *[f for f in flags if f != "--close" and f != "Mississauga"])
        if "--close" in flags:  # today's network loses its Toronto-area DC
            keep = evaluate(binary, today.replace("Mississauga, ", ""), "--scenarios", s, "--threads", 4)
        rows.append({"case": name, "dcs": len(r["design"].split(", ")), "objective": r["objective"],
                     "today_network": keep["total"], "mean_value_design": mean_eval["total"],
                     "seconds": r["seconds"], "design": r["design"]})
        print(rows[-1], flush=True)
    write(rows, ROOT / "results" / "sensitivity.csv")
    print("\n| Case | DCs | Redesigned cost | Keeping today's network | Saving | VSS |\n|---|---|---|---|---|---|")
    for r in rows:
        o, k, m = float(r["objective"]), float(r["today_network"]), float(r["mean_value_design"])
        print(f"| {r['case']} | {r['dcs']} | ${o / 1e6:.1f}M | ${k / 1e6:.1f}M | ${(k - o) / 1e6:.1f}M | "
              f"${(m - o) / 1e6:.2f}M |")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--part", choices=["scaling", "designs", "sensitivity"], required=True)
    ap.add_argument("--binary", default=str(ROOT / "build" / "release" / "netdesign"))
    ap.add_argument("--scenarios", type=int, nargs="+", default=[5, 10, 25, 50, 100, 200, 500, 1000])
    ap.add_argument("--milp-time", type=float, default=900)
    ap.add_argument("--no-milp", action="store_true", help="scaling: Benders only (writes scaling_benders.csv)")
    ap.add_argument("--design-scenarios", type=int, default=1000)
    ap.add_argument("--sensitivity-scenarios", type=int, default=200)
    args = ap.parse_args()
    if not Path(args.binary).exists():
        print(f"{args.binary} not found: build the release preset first", file=sys.stderr)
        return 1
    {"scaling": scaling, "designs": designs, "sensitivity": sensitivity}[args.part](args.binary, args)
    return 0


if __name__ == "__main__":
    sys.exit(main())

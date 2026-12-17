#!/usr/bin/env python3
"""Builds a network design instance from public city data and stated, generic cost assumptions.

Demand zones are the Canadian cities with at least --min-pop people in GeoNames (via the geonamescache package,
MIT; GeoNames data CC BY 4.0). Candidate DC sites are a fixed list of logistics hubs. Year-5 demand scenarios are
sampled from a national x provincial x city lognormal model. No company data is used.

    pip install -r scripts/requirements.txt
    python3 scripts/make_instance.py --out data/canada            # the main instance (24 sites, 329 cities)
    python3 scripts/make_instance.py --out data/small --min-pop 150000 --scenarios 6 --oos 0 --seed 11 \
        --sites Surrey,Calgary,Winnipeg,Mississauga,Ottawa,Montréal,Québec,Halifax

Files written (all CSV): sites.csv, cities.csv, costs.csv (unit cost site x city), scenarios.csv (one row per
scenario: probability, then the demand of every city), scenarios_oos.csv (out-of-sample) and params.csv.
"""

import argparse
import csv
import math
from pathlib import Path

import geonamescache
import numpy as np

PROVINCES = {"01": "AB", "02": "BC", "03": "MB", "04": "NB", "05": "NL", "07": "NS", "08": "ON", "09": "PE",
             "10": "QC", "11": "SK", "12": "YT", "13": "NT", "14": "NU"}

# Candidate DC sites (GeoNames name, province) and a regional cost index for land, rent and labour.
SITES = [
    ("Surrey", "BC", 1.30), ("Kelowna", "BC", 1.00), ("Prince George", "BC", 0.85), ("Calgary", "AB", 1.00),
    ("Edmonton", "AB", 1.00), ("Saskatoon", "SK", 0.85), ("Regina", "SK", 0.85), ("Winnipeg", "MB", 0.90),
    ("Thunder Bay", "ON", 0.85), ("Greater Sudbury", "ON", 0.85), ("Mississauga", "ON", 1.30),
    ("Barrie", "ON", 1.10), ("Kitchener", "ON", 1.10), ("London", "ON", 1.00), ("Ottawa", "ON", 1.10),
    ("Kingston", "ON", 0.95), ("Montréal", "QC", 1.15), ("Québec", "QC", 0.95), ("Sherbrooke", "QC", 0.85),
    ("Saguenay", "QC", 0.85), ("Fredericton", "NB", 0.85), ("Moncton", "NB", 0.85), ("Halifax", "NS", 0.95),
    ("St. John's", "NL", 0.95),
]

PALLETS_PER_PERSON = 0.12  # pallets per person per year
FIXED_COST = 7.5e6  # $ per DC per year before the regional index (lease, equipment and fixed labour)
CAPACITY = 600_000  # pallets per DC per year
RATE_PER_KM = 0.12  # $ per pallet-km
HANDLING = 6.0  # $ per pallet through a DC
CIRCUITY = 1.25  # road km per great-circle km
PENALTY = 800.0  # $ per pallet bought from a third party

GROWTH_MEAN, GROWTH_SD = math.log(1.10), 0.05  # national demand growth over 5 years (log scale)
PROVINCE_SD = 0.08
CITY_SD = 0.05


def haversine_km(lat1, lon1, lat2, lon2):
    p1, p2 = math.radians(lat1), math.radians(lat2)
    dp, dl = p2 - p1, math.radians(lon2 - lon1)
    a = math.sin(dp / 2) ** 2 + math.cos(p1) * math.cos(p2) * math.sin(dl / 2) ** 2
    return 2 * 6371.0 * math.asin(math.sqrt(a))


def load_cities(min_pop):
    seen = {}
    for c in geonamescache.GeonamesCache(min_city_population=15000).get_cities().values():
        if c["countrycode"] != "CA" or c["population"] < min_pop:
            continue
        key = (c["name"], PROVINCES[c["admin1code"]])
        if key not in seen or c["population"] > seen[key]["population"]:
            seen[key] = c
    cities = [{"name": k[0], "province": k[1], "lat": v["latitude"], "lon": v["longitude"],
               "population": v["population"]} for k, v in seen.items()]
    cities.sort(key=lambda c: (-c["population"], c["name"]))
    return cities


def sample_scenarios(cities, n, rng):
    provinces = sorted({c["province"] for c in cities})
    base = np.array([PALLETS_PER_PERSON * c["population"] for c in cities])
    prov_index = np.array([provinces.index(c["province"]) for c in cities])
    growth = np.exp(rng.normal(GROWTH_MEAN, GROWTH_SD, size=(n, 1)))
    prov = np.exp(rng.normal(0.0, PROVINCE_SD, size=(n, len(provinces))))[:, prov_index]
    city = np.exp(rng.normal(0.0, CITY_SD, size=(n, len(cities))))
    return base * growth * prov * city


def write_scenarios(path, demand):
    with path.open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["scenario", "probability"] + [f"d{j}" for j in range(demand.shape[1])])
        for s, row in enumerate(demand):
            w.writerow([s, f"{1.0 / len(demand):.12g}"] + [f"{v:.1f}" for v in row])


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", required=True)
    ap.add_argument("--min-pop", type=int, default=15000)
    ap.add_argument("--sites", default="", help="comma-separated subset of the candidate site names (default: all)")
    ap.add_argument("--scenarios", type=int, default=1000)
    ap.add_argument("--oos", type=int, default=1000, help="out-of-sample scenarios (0: none)")
    ap.add_argument("--seed", type=int, default=2026)
    args = ap.parse_args()

    cities = load_cities(args.min_pop)
    by_name = {(c["name"], c["province"]): c for c in load_cities(15000)}
    sites = []
    wanted = [n.strip() for n in args.sites.split(",") if n.strip()]
    chosen = [s for s in SITES if not wanted or s[0] in wanted]
    if len(chosen) != (len(wanted) or len(SITES)):
        raise SystemExit(f"unknown site in --sites: {wanted}")
    for name, prov, index in chosen:
        c = by_name[(name, prov)]
        sites.append({"name": name, "province": prov, "lat": c["lat"], "lon": c["lon"],
                      "fixed_cost": round(FIXED_COST * index), "capacity": CAPACITY})

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    with (out / "sites.csv").open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["id", "name", "province", "lat", "lon", "fixed_cost", "capacity"])
        for i, s in enumerate(sites):
            w.writerow([i, s["name"], s["province"], s["lat"], s["lon"], s["fixed_cost"], s["capacity"]])
    with (out / "cities.csv").open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["id", "name", "province", "lat", "lon", "population", "base_demand"])
        for j, c in enumerate(cities):
            w.writerow([j, c["name"], c["province"], c["lat"], c["lon"], c["population"],
                        f"{PALLETS_PER_PERSON * c['population']:.1f}"])
    with (out / "costs.csv").open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["site"] + [f"c{j}" for j in range(len(cities))])
        for i, s in enumerate(sites):
            costs = [HANDLING + RATE_PER_KM * CIRCUITY * haversine_km(s["lat"], s["lon"], c["lat"], c["lon"])
                     for c in cities]
            w.writerow([i] + [f"{v:.4f}" for v in costs])
    with (out / "params.csv").open("w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["name", "value"])
        w.writerow(["penalty", PENALTY])

    rng = np.random.default_rng(args.seed)
    write_scenarios(out / "scenarios.csv", sample_scenarios(cities, args.scenarios, rng))
    if args.oos > 0:
        oos = sample_scenarios(cities, args.oos, np.random.default_rng(args.seed + 1))
        write_scenarios(out / "scenarios_oos.csv", oos)
    print(f"{out}: {len(sites)} sites, {len(cities)} cities, {args.scenarios} scenarios, {args.oos} out-of-sample")


if __name__ == "__main__":
    main()

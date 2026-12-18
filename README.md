# canada-network-design

[![CI](https://github.com/arshdeepdandiala/canada-network-design/actions/workflows/ci.yml/badge.svg)](https://github.com/arshdeepdandiala/canada-network-design/actions/workflows/ci.yml)
[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.cppreference.com/w/cpp/20)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

Choose which distribution centres a national distributor should run in Canada when demand five years out is
uncertain, region by region. The model is a two-stage stochastic facility location problem. It is solved in C++20 by
Benders decomposition, written from scratch, and checked against the full MILP in HiGHS.

> **Result (v1.0):** re-planning the network for year-5 demand (10 DCs instead of today's 8) costs
> **$151.9M a year instead of $167.7M**. That is **$15.8M (9.4%) less**, scored on 1,000 demand scenarios the
> model never saw, and the bad-year (95th percentile) cost falls from $220M to $161M. Benders proves the optimum
> **66 times faster** than HiGHS on the full model at 50 scenarios (3.8 s vs 254 s), and solves 1,000 scenarios
> in about 2 minutes, where the full model can't prove optimality for 100 in 15 minutes.

## 1. Business problem

A distributor of packaged goods serves every Canadian city of 15,000 people or more from regional DCs. Its leases
come up for renewal and it must decide which DCs to run for the next five years. A DC costs a fixed amount a year
whether it is busy or not. Every pallet then travels by road from a DC to a city. Demand in five years is
uncertain, and not evenly: Alberta can grow while Quebec stays flat. When a region outgrows its DCs, pallets travel
from far away or go to a third party at a premium.

The question: **which DCs should it open to minimise fixed plus expected transport cost, and how much does that
beat keeping today's network?**

## 2. Mathematical formulation

### Data (public or generated, no company data)

- **Cities:** 329 Canadian cities of 15,000+ people (28.4M people) with coordinates, from GeoNames via
  `geonamescache` 2.0.0. **Candidate DCs:** 24 logistics hubs in all ten provinces.
- **Year-5 demand:** 0.12 pallets per person per year today (3.4M pallets in all), times national growth (lognormal,
  mean +10%), a provincial shock (σ = 8%) and city noise (σ = 5%). That gives 1,000 in-sample and 1,000
  out-of-sample scenarios.
- **Costs** (generic, stated):
  - $7.5M a year per DC, times a regional index (1.3 for Toronto and Vancouver, down to 0.85).
  - 600,000 pallets a year of capacity per DC.
  - $0.12 per pallet-km on great-circle km × 1.25 road circuity, plus $6 handling.
  - $800 a pallet from a third party.

`scripts/make_instance.py` builds everything from a seed. CI rebuilds it and checks it matches the committed CSVs.

### Sets, parameters and variables

| Symbol | Meaning |
|---|---|
| $I$, $J$, $S$ | candidate DCs, cities, demand scenarios with probability $p_s$ |
| $f_i$, $u_i$ | fixed cost per year and capacity (pallets per year) of DC $i$ |
| $c_{ij}$ | cost per pallet from DC $i$ to city $j$ (transport and handling) |
| $d_{js}$, $\pi$ | demand of city $j$ in scenario $s$; third-party price per pallet |
| $y_i \in \{0,1\}$ | first stage: DC $i$ is open |
| $x_{ijs}, z_{js} \ge 0$ | second stage: pallets from DC $i$ to city $j$; pallets bought from a third party |

### Model

```math
\min\ \sum_{i} f_i y_i + \sum_{s} p_s \Big( \sum_{i,j} c_{ij} x_{ijs} + \pi \sum_j z_{js} \Big)
```

```math
\begin{aligned}
&\text{(1) Demand} && \textstyle\sum_i x_{ijs} + z_{js} = d_{js} && \forall j, s \\
&\text{(2) Capacity} && \textstyle\sum_j x_{ijs} \le u_i\, y_i && \forall i, s \\
&\text{(3) Linking} && x_{ijs} \le d_{js}\, y_i && \forall i, j, s
\end{aligned}
```

### Modelling choices

- **The DCs are chosen once, and the flows are chosen per scenario.** The lease decision can't wait for demand, but
  routing can.
- **Multi-sourcing:** a city can be served from several DCs. That keeps the second stage a linear program, which is
  what Benders needs.
- **(3) is redundant for integer $y$ but tightens the LP relaxation** (the "strong" form). The full MILP solves 2 to 3
  times faster with it.
- **$z$ gives complete recourse.** Every design has a feasible second stage, so Benders needs only optimality cuts.

### Baselines

- **Today's network:** the best network for today's demand (8 DCs), kept as it is. This is the "re-sign the
  leases" option.
- **Mean-value design:** the best network for average year-5 demand. Its gap to the stochastic design is the value
  of the stochastic solution (VSS).
- **The full MILP in HiGHS** as the solver baseline. Benders must find the same optimum.

## 3. Approach and solver choice

For fixed $y$ the model splits into one transportation LP per scenario. That is the textbook case for Benders, and
the full MILP grows to 1.6M variables and rows at 200 scenarios.

- **Master:** $y$ plus one $\theta_s$ per scenario (multi-cut), or one $\theta$ in total (single-cut). HiGHS
  re-solves it after each round of cuts, starting from the incumbent.
- **Cuts:** from each scenario LP's duals, $\theta_s \ge \sum_j d_{js} v_{js} + \sum_i \big(u_i w_{is} + \sum_j
  d_{js} t_{ijs}\big) y_i$. Here $v$, $w$ and $t$ are the duals of (1), (2) and the bound (3), which is the reduced
  cost of $x_{ijs}$.
- **LP phase first** (McDaniel and Devine): solve the master as an LP until the bound stops moving, round the result
  for a first incumbent, then switch integrality on.
- **Parallel scenario LPs:** a pool of `std::jthread` workers, each with its own HiGHS LP kept warm between solves.
- **Quality:** 27 GoogleTest tests under AddressSanitizer and UndefinedBehaviorSanitizer with GCC and Clang:
  - Every cut is tight at its design and valid at all others.
  - All eight Benders variants and both MILP forms match brute force over all 256 designs of an 8-site instance.
  - Benders matches the full MILP on the Canada instance.

## 4. Results

### 4.1 The network

Out of sample: 1,000 fresh scenarios, `results/designs_oos.csv`.

| Design | DCs | Expected cost per year | 95th percentile | vs today's network |
|---|---|---|---|---|
| Today's network (best for today's demand) | 8 | $167.7M | $220.0M | |
| **Stochastic design, 1,000 scenarios** | **10** | **$151.9M** | **$161.2M** | **−$15.8M (−9.4%)** |
| Mean-value design | 10 | $151.9M | $161.2M | same design |

![Today's network and the year-5 design on a map](results/network_map.svg)

- **The redesign adds Barrie and Québec.** Fixed cost rises by $15.4M a year, and transport falls by $31.2M because
  Ontario and Quebec stop shipping overflow from far away.
- **The bad years are where it pays most.** Today's network runs out of capacity in high-growth scenarios, and its
  95th-percentile cost is 31% above its mean. The redesign's is 6% above.
- **The value of the stochastic solution is zero here.** With multi-sourcing and 25% spare capacity, the mean-demand
  design is already optimal. That isn't always so: the VSS is $1.4M a year when DCs cost twice as much and $0.7M when
  transport costs half as much (section 5). Both cases leave less slack.

### 4.2 Benders against the full MILP

Time to a 0.01% gap, release build, 4-core cloud machine (`results/scaling.csv`). Every run that finished found the
same optimum.

| Scenarios | Full MILP | Full MILP, weak | Benders, 1 thread | Benders, 4 threads | Benders single-cut, 4 threads | Benders, no LP phase, 4 threads |
|---|---|---|---|---|---|---|
| 5 | 11.9 s | 24.2 s | 2.2 s | 1.4 s | 1.5 s | 7.2 s |
| 10 | 26.3 s | 78.0 s | 2.4 s | 2.5 s | 2.1 s | 17.8 s |
| 25 | 97.0 s |  | 7.6 s | 5.8 s | 2.6 s | 12.9 s |
| 50 | 253.7 s |  | 7.6 s | 3.8 s | 5.5 s | 35.7 s |
| 100 | stopped at 900 s, gap 1.1% |  | 21.8 s | 7.5 s | 8.9 s | 41.0 s |
| 200 |  |  | 34.3 s | 14.9 s | 17.2 s | 100.3 s |
| 500 |  |  | 104.1 s | 75.6 s | 45.8 s | 440.9 s |
| 1000 |  |  | 397.4 s | 239.1 s | 127.8 s |  |

![Seconds to solve as the number of scenarios grows](results/scaling.svg)

- **The full MILP grows with every scenario.** Each one adds 8,225 variables and 8,249 rows. At 100 scenarios
  HiGHS finds the optimal design but can't close the gap below 1.1% in 15 minutes.
- **Benders grows slowly.** The master keeps 24 binaries, and the scenario LPs are small and warm-started.
- **The LP phase is the biggest single gain**: 5 to 7 times faster from 100 to 500 scenarios. Cheap LP cuts shape
  the master before the first MIP solve. Without it, 1,000 scenarios would take longer than the one-hour budget, so
  that run was skipped.
- **Single-cut overtakes multi-cut as scenarios grow.** Multi-cut needs fewer iterations, but its master gains up to
  one row per scenario per iteration. At 500 and 1,000 scenarios that master costs more than the extra iterations
  save: 46 s against 76 s, and 128 s against 239 s.
- **Four threads are 1.4 to 2.9 times faster than one.** The serial master solve limits the gain at 1,000
  scenarios.

## 5. Sensitivity and scenario analysis

200 scenarios each (`results/sensitivity.csv`). "Keeping today's network" is the same 8 DCs under the changed
assumptions.

| Case | DCs | Redesigned cost | Keeping today's network | Saving per year | VSS |
|---|---|---|---|---|---|
| Base | 10 | $151.8M | $167.2M | $15.4M | $0 |
| DC fixed cost ×0.5 | 12 | $107.6M | $134.2M | $26.6M | $0 |
| DC fixed cost ×2 | 8 | $224.5M | $233.2M | $8.8M | $1.4M |
| Transport cost ×0.5 | 8 | $112.2M | $116.6M | $4.4M | $0.7M |
| Transport cost ×2 | 12 | $215.3M | $268.5M | $53.2M | $0 |
| Demand +20% | 11 | $171.3M | $272.2M | $100.9M | $0 |
| Toronto-area DC (Mississauga) unavailable | 10 | $155.9M | $269.9M | $114.0M | $0 |

- **Redesign pays in every case.** The saving is smallest when DCs are expensive or trucking is cheap, which are the
  two cases that favour fewer, larger DCs.
- **Today's network is fragile.** At 20% more demand, or without its Toronto-area DC, it buys pallets from third
  parties, and its cost jumps by $100M or more. A redesigned network with 10 or 11 DCs absorbs both.

## 6. Limitations and next steps

- **Distances are great-circle × 1.25,** not road network distances. Costs are generic: $0.12 per pallet-km and
  $7.5M per DC are plausible orders of magnitude, not quotes.
- **Multi-sourcing** lets a city split its demand across DCs. Single sourcing makes the second stage a MIP, so Benders
  would need integer L-shaped or logic cuts.
- **One DC size and one echelon.** No plants, cross-docks, capacity tiers or inventory cost.
- **The master MIP is re-solved after each round of cuts.** Branch-and-Benders-cut with lazy constraints in one
  search tree would save those re-solves; HiGHS 1.11 has no lazy-constraint callback.
- **Timings** come from a shared cloud machine and vary by about 20% between runs.
- **Next steps:** capacity tiers per DC, single sourcing, and Pareto-optimal (Magnanti–Wong) cuts.

## 7. How to run

```bash
git clone https://github.com/arshdeepdandiala/canada-network-design && cd canada-network-design
cmake --preset dev && cmake --build --preset dev && ctest --preset dev   # Debug + sanitizers; fetches HiGHS 1.11
cmake --preset release && cmake --build --preset release
build/release/netdesign solve data/canada --method benders --scenarios 200 --threads 4   # ~15 s
python3 scripts/run_experiments.py --part designs   # also --part scaling, --part sensitivity (see results/README.md)
```

Other commands:
- `netdesign evaluate data/canada --open Surrey,Calgary,... --oos` scores any design out of sample.
- `netdesign solve --method milp` runs the full model in HiGHS.
- `--demand today|mean` solves for today's or the mean demand.

Requires CMake 3.25+, Ninja and a C++20 compiler (tested with GCC 13 and Clang 18). Python is needed only to rebuild
the data and run the experiment scripts.

## Related projects

Sister repos: [supplier-allocation-milp](https://github.com/arshdeepdandiala/supplier-allocation-milp),
[inventory-optimization](https://github.com/arshdeepdandiala/inventory-optimization),
[capacitated-lot-sizing](https://github.com/arshdeepdandiala/capacitated-lot-sizing),
[vehicle-routing-alns](https://github.com/arshdeepdandiala/vehicle-routing-alns) and the capstone,
[supply-chain-decision-app](https://github.com/arshdeepdandiala/supply-chain-decision-app). Portfolio:
[arshdeepsingh.ca](https://arshdeepsingh.ca).

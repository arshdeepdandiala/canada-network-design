# v1.0.0

The first complete release: a two-stage stochastic network design model for 329 Canadian cities and 24 candidate
DCs, solved by Benders decomposition in C++20 and checked against the full MILP in HiGHS.

## Results

- Re-planning for year-5 demand gives 10 DCs costing $151.9M a year, against $167.7M for keeping today's 8 DCs:
  9.4% less, scored on 1,000 out-of-sample scenarios. The 95th-percentile cost falls from $220M to $161M.
- The value of the stochastic solution is $0 in the base case. It is $1.4M a year when DC costs double and $0.7M
  when transport costs halve.
- Benders on 4 threads is 66× faster than the full MILP at 50 scenarios (3.8 s vs 254 s) and solves 1,000
  scenarios in 128 s. The full MILP stops at a 1.1% gap after 15 minutes at 100 scenarios.
- Across 7 sensitivity cases redesigning always pays, from $4.4M to $114M a year.

## What's in it

- `netdesign` CLI with three commands:
  - `info`
  - `evaluate`: scores any design, in or out of sample.
  - `solve`: full MILP (strong or weak form), Benders (multi- or single-cut, with or without an LP phase) or brute
    force, plus sensitivity flags.
- Benders with a `std::jthread` pool of warm-started HiGHS scenario LPs.
- 27 GoogleTest tests under ASan and UBSan with GCC and Clang. CI also checks that the data rebuilds exactly, and
  runs clang-format and ruff.
- A data generator from public GeoNames city data, with stated, generic costs.

## Milestones

PR #1 plan · PR #2 data, reader and scenario LPs · PR #3 full MILP and Benders · PR #4 experiments and README ·
this PR: version 1.0.0 and release notes.

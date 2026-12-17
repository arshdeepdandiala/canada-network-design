# canada-network-design

Where should a national distributor put its distribution centres in Canada, when demand five years out is
uncertain? A two-stage stochastic facility-location model, solved in C++20 by Benders decomposition and compared
with the full MILP in HiGHS.

Work in progress: see [`docs/plan.md`](docs/plan.md).

## How to run (so far)

```bash
cmake --preset dev && cmake --build --preset dev && ctest --preset dev   # Debug + sanitizers; fetches HiGHS 1.11
cmake --preset release && cmake --build --preset release
build/release/netdesign info data/canada
build/release/netdesign evaluate data/canada --open Surrey,Calgary,Winnipeg,Mississauga,Montréal,Halifax --threads 4
```

The instances in `data/` are rebuilt by `scripts/make_instance.py` (see its header); CI checks that the committed
files match.

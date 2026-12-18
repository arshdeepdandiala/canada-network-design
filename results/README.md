# Results

All runs use the release build on a shared 4-core cloud machine. Timings vary by about 20% between runs, so the
designs and costs are the numbers to rely on, not the seconds.

## Designs, out of sample (`designs_oos.csv`)

```bash
python3 scripts/run_experiments.py --part designs      # ~3 min
```

It solves today's demand and the mean year-5 demand with the full MILP, and the 1,000-scenario model with Benders
(`benders_history.csv` is that run's log). It then scores each design on the 1,000 out-of-sample scenarios in
`data/canada/scenarios_oos.csv`.

## Sensitivity (`sensitivity.csv`)

```bash
python3 scripts/run_experiments.py --part sensitivity  # ~15 min
```

There are seven cases at 200 scenarios. Each case is solved by Benders; the mean-value design comes from the full
MILP; today's network is scored under the same change.

## Scaling: full MILP against Benders (`scaling.csv`)

```bash
python3 scripts/run_experiments.py --part scaling      # ~60 min: MILP up to its 15-min limit, Benders to 1,000
```

The committed file joins two runs of that command:

- **Full MILP rows** (`milp`, `milp-weak`) come from the first run. That run stopped at 100 scenarios because a
  Benders variant crashed, which exposed two robustness bugs. First, a master value of y a hair below 0 gave a
  negative bound and an infeasible scenario LP. Second, the master was badly scaled (it now works in $M). Both are
  fixed and covered by a test. The MILP code didn't change, so its rows stand.
- **Benders rows** come from `--part scaling --no-milp` after the fix. The container restarted during the
  1,000-scenario runs, so the three 1,000-scenario rows were run again on their own with the same `netdesign solve`
  arguments. The no-LP-phase variant took 441 s at 500 scenarios and was not run at 1,000, to stay inside the
  one-hour budget.
- Blank cells: the full MILP is not run past its first time limit, and the weak form only up to 10 scenarios.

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

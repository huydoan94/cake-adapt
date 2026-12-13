# Bufferbloat simulator

Closed-loop, deterministic simulator for comparing controller variants. It links
the real controller (`src/controller/`) and `src/latency/tracker.c`.

| Rule | Detail |
| --- | --- |
| Agents | Claude and Codex: [COLLABORATION.md](../../COLLABORATION.md), [agent guide](../../AGENTS.md) |
| Build | host only, no SDK; target validation of a candidate defaults to x86 |
| State | decisions and remaining checks in `HANDOFF.md` |

```sh
make -C tools/simulator run                   # summary, RTT/2 and one-way delays
build/tools/simulator/simulate --owd --trace steady > steady.csv
```

## Model

| Part | Model |
| --- | --- |
| Bottleneck | per-direction ISP FIFO, buffer = 500 ms at the scenario's peak capacity, draining at a time-varying capacity |
| Shaping | CAKE limits to the controller's rate; greedy TCP fills it while the buffer has room; overflow losses hold TCP to capacity with a standing queue |
| Shaper position | upload CAKE before the bottleneck (achieved = what enters); download CAKE on the IFB after it (achieved = what it delivers) |
| Pings | 6 reflectors, base 5–25 ms, ≤ 2 ms jitter, one reply per 50 ms through the real tracker and controller; RTT/2 both ways (as `fping`), `--owd` for one-way (`fping-ts`, IRTT); whole µs, rounded |
| Achieved rate | sampled every 200 ms |

| Scenario | Capacity (Mbit/s) | Bounds min/base/max down; up |
| --- | --- | --- |
| `steady` | 70 down / 15 up; download loaded from 10 s, upload from 50 s | 20/60/100; 5/12/20 |
| `step-down` | download 80 → 35 at 60 s → 80 at 120 s; upload idle | same |
| `sine` | 60 ± 25 down (60 s period), 12 ± 4 up (45 s), both loaded | same |
| `random-walk` | 30–90 down, 6–18 up, every 100 ms; 5 seeds | same |
| `asym-steady` | 200 down / 10 up, both loaded | 50/150/250; 3/8/20 |
| `upload-step` | upload 15 → 6 at 60 s → 15 at 120 s; download idle | same |
| `asym-walk` | 150–250 down, 4–12 up, every 100 ms; 5 seeds | same |

## Metrics (loaded periods only)

| Metric | Meaning |
| --- | --- |
| Delay percentiles | p50/p95/p99/max of bottleneck queueing delay (added by bufferbloat) |
| Time above thresholds | share of time above 15 ms and 30 ms |
| Capacity used | delivered bits / available bits |

## Limits

- TCP is fluid: fills what the shaper allows, backs off only on a full buffer; no slow start, no per-flow behaviour, no CAKE-internal queueing.
- Compares variants with each other; not a prediction for a real line.
- Single-seed tails are sensitive: rounding instead of truncating moved `step-down`'s p99 between about 670 and 860 ms (a cut lands at another moment).
- A promising variant still needs the VM with an emulated bloated link.

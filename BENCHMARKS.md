# Blood btop vs upstream btop

## Native collector optimization

Paired rerun on Apple M1 (8 GiB), macOS 14.7.2 arm64, using Blood 0.0.19 release builds for both versions of the port. The baseline is the original collector at `91c254f`; upstream is Homebrew btop 1.4.4.

| Workload | Metric | Optimized Blood | Original Blood | Upstream |
| --- | --- | ---: | ---: | ---: |
| Startup and Help | Startup (ms) | 18.48 / 20.49 | 66.60 / 87.52 | 31.54 / 33.53 |
| Startup and Help | Open Help (ms) | 3.24 / 3.46 | 6.14 / 6.42 | 10.54 / 10.81 |
| Idle, 2,000 ms refresh | Session CPU time (ms) | 54.30 / 64.92 | 253.44 / 280.73 | 60.83 / 71.05 |
| Idle, 2,000 ms refresh | Peak RSS (MiB) | 8.58 / 8.94 | 8.05 / 8.17 | 9.14 / 9.48 |
| Idle, 2,000 ms refresh | PTY output (KiB) | 20.41 / 40.82 | 32.08 / 32.29 | 17.80 / 17.88 |
| Idle, 200 ms refresh | Session CPU time (ms) | 153.72 / 162.92 | 1,097.87 / 1,103.01 | 250.77 / 294.20 |
| Idle, 200 ms refresh | Peak RSS (MiB) | 11.09 / 11.31 | 10.40 / 10.97 | 11.61 / 11.95 |
| Idle, 200 ms refresh | PTY output (KiB) | 324.84 / 326.38 | 440.49 / 442.44 | 270.43 / 271.84 |

Values are **median / p95**. Startup was **72% faster** than the original port and **41% faster** than upstream in this rerun. Session CPU time dropped **79%** at the default refresh interval and **86%** at 200 ms versus the old port. Peak idle RSS increased by **0.53–0.69 MiB** versus the old port, and the optimized port still emitted more terminal bytes than upstream.

The rerun uses 20 measured startup trials after 4 warmups and 4 idle trials per binary per interval. The idle output window was **three seconds**, so its CPU and output totals should be compared within this table, not with the eight-second runs below. See [raw measurements](bench/macos-m1-native.json).

```sh
make bench UPSTREAM=/path/to/upstream/btop \
  BENCH_ARGS='--before /path/to/original/btop-release --runs 20 --warmups 4 --idle-runs 4 --idle-seconds 3'
```

## Original port

Measured on Apple M1 (8 GiB RAM), macOS 14.7.2 arm64. The port at `37e4a52` was built with `blood build --release`, Blood 0.0.19, and Homebrew clang 21.1.8. The reference was Homebrew's upstream btop 1.4.4 binary.

### Results

Each cell is **median / p95**. [Raw measurements](bench/macos-m1.json) are available.

| Workload | Metric | Blood | Upstream |
| --- | --- | ---: | ---: |
| Startup and Help | Startup (ms) | 76.96 / 103.03 | 35.41 / 42.43 |
| Startup and Help | Open Help (ms) | 6.16 / 6.44 | 10.69 / 11.20 |
| Startup and Help | Peak RSS (MiB) | 6.79 / 7.22 | 7.59 / 8.09 |
| Idle, 2,000 ms refresh | Session CPU time (ms) | 508.18 / 523.67 | 101.01 / 106.08 |
| Idle, 2,000 ms refresh | Peak RSS (MiB) | 8.17 / 8.69 | 9.27 / 9.48 |
| Idle, 2,000 ms refresh | PTY output (KiB) | 125.65 / 126.06 | 71.51 / 71.89 |
| Idle, 200 ms refresh | Session CPU time (ms) | 2,669.26 / 2,726.84 | 642.55 / 747.38 |
| Idle, 200 ms refresh | Peak RSS (MiB) | 11.22 / 11.77 | 12.12 / 13.09 |
| Idle, 200 ms refresh | PTY output (KiB) | 1,091.07 / 1,108.58 | 758.09 / 771.09 |

The Blood binary was **0.92 MiB** versus **1.00 MiB** upstream. The port opened Help about **42% faster** at the median and used less peak memory in all three workloads, but started **2.17× slower** and used **5.03×** as much session CPU time at the default refresh interval. Reducing collection and redraw overhead is the clearest performance opportunity.

### Method

- Both programs ran in a fresh 120×36 pseudoterminal with their default four panels and an isolated configuration directory. Run order alternated, and all runs read live counters from the same machine. These are warm-cache runs, not fixed-data microbenchmarks.
- Startup time runs from spawning the program to the dashboard's process-navigation footer appearing in the terminal stream. Help latency runs from sending `h` to receiving the Help `Description:` header. Neither measures a terminal emulator's rasterization or display refresh.
- Idle sessions were tested at 2,000 ms (the default) and 200 ms. The eight-second output window begins after startup and a brief settling drain (at most 500 ms). PTY output counts bytes, including escape sequences. CPU time is user plus system time reported by `wait4` for the complete session, including startup and teardown; it is not an isolated eight-second CPU counter. Peak RSS is also for the complete session.
- Startup and Help use 30 measured trials after 5 warmups per binary. Idle workloads use 5 trials per refresh interval. Percentiles use the nearest-rank rule, so an idle p95 is the largest of five observations.
- The port and upstream are not feature-equivalent. Their process collectors, redraw strategies, and activity on the monitored machine differ. Results apply to these builds and this workload only.

### Reproduce

```sh
make bench UPSTREAM=/path/to/upstream/btop \
  BENCH_ARGS='--runs 30 --warmups 5 --idle-runs 5 --idle-seconds 8 --output bench/macos-m1.json'
```

The benchmark harness requires Python 3 and a POSIX pseudoterminal.

## Profiling the native collector

Set `BTOP_PROFILE=1` to log phase durations in microseconds to stderr. Redirect stderr when profiling a terminal session so the log does not overwrite its screen:

```sh
make release
BTOP_PROFILE=1 ./bin/btop-release --update 200 2> phases.log
```

The largest measured macOS collection costs in the original implementation were the `ps` subprocess and Apple Silicon sensor discovery. The optimized port reads process, network, mount, battery, and CPU-name data through native APIs. It caches process arguments and UID lookups, samples mount capacity at most once per second, and samples IOKit disk counters at most twice a second. Temperature discovery runs after the first frame and no more than once every five seconds. CPU, memory, network rates, and the process list still follow the configured refresh interval.

Native macOS process CPU percentages are calculated from task-time deltas after the first sample, rather than from `ps`'s smoothed reading. Access is still subject to macOS permissions. The collector can fall back to `ps` if the native bulk query fails. Linux still uses `/proc` and `ps`, and now avoids repeated `df` calls at short intervals.

# Blood btop vs upstream btop

Measured on Apple M1 (8 GiB RAM), macOS 14.7.2 arm64. The port was built with `blood build --release`, Blood 0.0.19, and Homebrew clang 21.1.8. The reference was Homebrew's upstream btop 1.4.4 binary.

## Method

- Both programs ran in a fresh 120×36 pseudoterminal with their default four panels and an isolated configuration directory. Run order alternated, and all runs read live counters from the same machine. These are warm-cache runs, not fixed-data microbenchmarks.
- Startup time runs from spawning the program to the dashboard's process-navigation footer appearing in the terminal stream. Help latency runs from sending `h` to receiving the Help `Description:` header. Neither measures a terminal emulator's rasterization or display refresh.
- Idle sessions were tested at 2,000 ms (the default) and 200 ms. The eight-second output window begins after startup and a brief settling drain (at most 500 ms). PTY output counts bytes, including escape sequences. CPU time is user plus system time reported by `wait4` for the complete session, including startup and teardown; it is not an isolated eight-second CPU counter. Peak RSS is also for the complete session.
- Startup and Help use 30 measured trials after 5 warmups per binary. Idle workloads use 5 trials per refresh interval. Percentiles use the nearest-rank rule, so an idle p95 is the largest of five observations.
- The port and upstream are not feature-equivalent. Their process collectors, redraw strategies, and activity on the monitored machine differ. Results apply to these builds and this workload only.

## Reproduce

```sh
make bench UPSTREAM=/path/to/upstream/btop \
  BENCH_ARGS='--runs 30 --warmups 5 --idle-runs 5 --idle-seconds 8 --output bench/macos-m1.json'
```

The benchmark harness requires Python 3 and a POSIX pseudoterminal.

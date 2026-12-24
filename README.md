# btop-blood

[Project website](https://serjaimelannister.github.io/blood-btop/) · [Benchmarks](BENCHMARKS.md)

A Blood port of [btop++](https://github.com/aristocratos/btop), with the upstream terminal layout as its visual reference. The dashboard and interaction are written in Blood; the native bridge reads counters that are not exposed by the Blood standard library. No upstream executable is needed to run it.

```sh
make                         # Blood 0.0.19 and a compatible C compiler
./bin/btop                   # UTF-8 terminal; default four-panel layout needs 80×24
./bin/btop --once            # plain-text snapshot
./bin/btop --preset 1        # start with a built-in btop layout
./bin/btop --low-color       # 256-color rendering
./bin/btop --tty             # square borders, 16 colors, and TTY graphs
```

## Controls

| Keys | Action |
| --- | --- |
| `1`–`4`, `p` / `P` | Toggle CPU, memory, network, and process boxes; cycle presets |
| `m` or Esc, `h`, `o` | Main menu, help, and options |
| `+` / `-` | Change the refresh interval |
| `↑` / `↓`, Page Up / Down, Home / End | Navigate processes; mouse click and wheel also work |
| `←` / `→`, `r` | Change or reverse process sort order |
| `f` or `/`, Enter, Esc, Delete | Edit, apply, cancel, or clear a process filter |
| `e`, Space, `E` | Tree view; collapse/expand a process or the whole tree |
| Enter, `u`, `c`, `%` | Process details, pause, per-core CPU, and memory display |
| `d`, `i` | Toggle disks and disk I/O graphs |
| `b` / `n`, `a`, `y`, `z` | Select an interface, autoscale, sync graph scales, and reset totals |
| `q` | Quit |

## Configuration and themes

Settings are read from `$XDG_CONFIG_HOME/btop-blood/btop.conf` (default `~/.config/btop-blood/btop.conf`) or a file passed with `--config`. Unknown upstream settings are ignored. In-app changes are session-only.

```toml
color_theme = "Default"
theme_background = true
truecolor = true
rounded_corners = true
graph_symbol = "braille"
shown_boxes = "cpu mem net proc"
update_ms = 2000
cpu_bottom = false
mem_below_net = false
proc_left = false
proc_tree = false
proc_sorting = "cpu lazy"
net_iface = ""
```

Upstream `.theme` files are bundled in [`themes/`](themes/). You can select one in Options or by setting `color_theme`, or put a custom file in `btop-blood/themes` under your configuration directory. `--no-color` or `NO_COLOR` disables the palette.

## Visual parity and remaining differences

The dashboard uses upstream panel proportions, numbered border captions, paired Braille graphs, compact and wide layouts, process details, and the banner, main menu, help, and tabbed options overlays. The port also offers block and TTY graphs, theme palettes, and read-only previews of process-control dialogs.

The default dashboard anchors were compared against btop **1.4.4** at **80×24**, **100×24**, and **120×36** on Apple Silicon macOS. This is a geometry and control-placement check, not a pixel-for-pixel assertion: live data, fonts, available sensors, and unported settings can still differ. GPU panes, complete upstream option behavior, and process-control actions are not ported. Live Linux and BSD rendering has not been verified; BSD collectors are not implemented.

```sh
make check
make test
make smoke
# Optional visual comparison, using a separately installed btop and Python pyte:
python3 tests/compare_ui.py bin/btop /path/to/upstream/btop
```

See [BENCHMARKS.md](BENCHMARKS.md) for release-build performance comparisons and instructions for profiling the collector.

### Attribution

Based on [btop++](https://github.com/aristocratos/btop/tree/d6bc536030fb0485a0cc944f47a18ee61c258aa3), copyright 2021 Aristocratos and contributors, under the [Apache 2.0 license](LICENSE). The banner glyph art, menu glyphs, and bundled themes are upstream assets. The Apple Silicon sensor bridge adapts upstream's read-only thermal sensor access.

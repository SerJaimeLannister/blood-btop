"""Benchmark two btop binaries in the same pseudo-terminal; standard library only."""

import argparse
import errno
import fcntl
import json
import math
import os
from pathlib import Path
import platform
import pty
import re
import select
import signal
import statistics
import struct
import subprocess
import sys
import tempfile
import termios
import time


SGR = re.compile(rb"\x1b\[[\d;]*m")
CLEAR = b"\x1b[?1049l"


class Session:
    def __init__(self, executable, interval, config):
        self.master, slave = pty.openpty()
        fcntl.ioctl(slave, termios.TIOCSWINSZ, struct.pack("HHHH", 36, 120, 0, 0))
        env = dict(os.environ, TERM="xterm-256color", LANG="en_US.UTF-8",
                   LC_ALL="en_US.UTF-8", XDG_CONFIG_HOME=str(config))
        env.pop("NO_COLOR", None)
        self.start = time.perf_counter()
        self.pid = os.fork()
        if not self.pid:
            try:
                os.close(self.master)
                os.setsid()
                fcntl.ioctl(slave, termios.TIOCSCTTY, 0)
                for fd in (0, 1, 2):
                    os.dup2(slave, fd)
                if slave > 2:
                    os.close(slave)
                os.execve(executable, [executable, "-u", str(interval)], env)
            except Exception as error:
                os.write(2, f"{error}\n".encode())
                os._exit(127)
        os.close(slave)

    def read(self, timeout):
        if not select.select([self.master], [], [], max(0, timeout))[0]:
            return None
        try:
            return os.read(self.master, 65536)
        except OSError as exc:
            if exc.errno == errno.EIO:
                return b""
            raise

    def expect(self, needle, timeout=10):
        output = bytearray()
        deadline = time.perf_counter() + timeout
        while time.perf_counter() < deadline:
            chunk = self.read(deadline - time.perf_counter())
            if not chunk:
                break
            output.extend(chunk)
            if needle in SGR.sub(b"", output):
                return time.perf_counter()
        raise RuntimeError(f"Missing {needle!r} in PTY stream: {output[-1000:]!r}")

    def drain(self, seconds):
        deadline = time.perf_counter() + seconds
        length = 0
        while time.perf_counter() < deadline:
            chunk = self.read(deadline - time.perf_counter())
            if chunk == b"":
                raise RuntimeError("btop exited while collecting idle output")
            if chunk:
                length += len(chunk)
        return length

    def send(self, data):
        os.write(self.master, data)

    def close(self, *, graceful):
        try:
            if graceful:
                self.send(b"q")
                output = bytearray()
                deadline = time.perf_counter() + 5
                while time.perf_counter() < deadline:
                    chunk = self.read(deadline - time.perf_counter())
                    if not chunk:
                        break
                    output.extend(chunk)
                    if CLEAR in output:
                        break
                else:
                    raise RuntimeError("Timed out waiting for terminal cleanup")
                if CLEAR not in output:
                    raise RuntimeError(f"Missing alternate-screen exit: {output[-250:]!r}")
            else:
                os.kill(self.pid, signal.SIGKILL)
            _, status, usage = os.wait4(self.pid, 0)
        except BaseException:
            try:
                os.kill(self.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            os.wait4(self.pid, 0)
            raise
        finally:
            os.close(self.master)
        if graceful and os.waitstatus_to_exitcode(status) != 0:
            raise RuntimeError(f"Nonzero btop exit status: {os.waitstatus_to_exitcode(status)}")
        return usage


def measure(executable, config, interval, seconds=0):
    session = Session(executable, interval, config)
    result = {}
    ok = False
    try:
        visible = session.expect("↑ select ↓".encode())
        result["startup_ms"] = (visible - session.start) * 1000
        if seconds:
            session.drain(min(interval / 1000, 0.5))
            result["pty_kib"] = session.drain(seconds) / 1024
        else:
            began = time.perf_counter()
            session.send(b"h")
            shown = session.expect(b"Description:")
            result["help_ms"] = (shown - began) * 1000
            session.send(b"h")
            session.expect("↑ select ↓".encode())
        ok = True
    finally:
        usage = session.close(graceful=ok)
    result["peak_rss_mib"] = usage.ru_maxrss / (1024**2 if sys.platform == "darwin" else 1024)
    result["session_cpu_ms"] = (usage.ru_utime + usage.ru_stime) * 1000
    return result


def quantiles(values):
    ordered = sorted(values)
    return statistics.median(ordered), ordered[math.ceil(0.95 * len(ordered)) - 1]


def benchmark(args):
    binaries = {"Blood": str(args.port.resolve())}
    if args.before:
        binaries["Before"] = str(args.before.resolve())
    binaries["Upstream"] = str(args.upstream.resolve())
    identity = {name: {
        "version": SGR.sub(b"", subprocess.check_output([path, "--version"])).decode().strip(),
        "executable_bytes": Path(path).stat().st_size,
    } for name, path in binaries.items()}
    samples = {}
    with tempfile.TemporaryDirectory(prefix="btop-bench-") as temp:
        configs = {name: Path(temp) / name for name in binaries}
        for folder in configs.values():
            folder.mkdir()
        workloads = [
            ("Startup and Help", 2000, 0, args.warmups, args.runs),
            ("Idle at 2000 ms", 2000, args.idle_seconds, 0, args.idle_runs),
            ("Idle at 200 ms", 200, args.idle_seconds, 0, args.idle_runs),
        ]
        for title, interval, seconds, warmups, runs in workloads:
            print(f"{title}: {runs} runs per binary", file=sys.stderr, flush=True)
            data = {name: [] for name in binaries}
            for i in range(warmups + runs):
                order = list(binaries)
                offset = i % len(order)
                order = order[offset:] + order[:offset]
                for name in order:
                    trial = measure(binaries[name], configs[name], interval, seconds)
                    if i >= warmups:
                        data[name].append(trial)
            samples[title] = data
    return {"host": {"system": platform.system(), "release": platform.release(), "machine": platform.machine()},
            "settings": {"runs": args.runs, "warmups": args.warmups, "idle_runs": args.idle_runs,
                         "idle_seconds": args.idle_seconds, "cols": 120, "rows": 36},
            "binaries": identity, "samples": samples}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, type=Path)
    parser.add_argument("--upstream", required=True, type=Path)
    parser.add_argument("--before", type=Path, help="Also measure a previous Blood executable")
    parser.add_argument("--runs", type=int, default=30)
    parser.add_argument("--warmups", type=int, default=5)
    parser.add_argument("--idle-runs", type=int, default=5)
    parser.add_argument("--idle-seconds", type=float, default=8)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    paths = [path.resolve() for path in (args.port, args.upstream, args.before) if path is not None]
    if len(set(paths)) != len(paths):
        parser.error("each comparison entry must use a different executable")
    if min(args.runs, args.idle_runs, args.idle_seconds) <= 0 or args.warmups < 0:
        parser.error("run counts and idle duration must be positive; warmups cannot be negative")
    results = benchmark(args)
    for title, data in results["samples"].items():
        print(f"\n{title} (median / p95)")
        print(f"| Metric | {' | '.join(data)} |\n| --- | {' | '.join(['---:'] * len(data))} |")
        metrics = ("startup_ms", "help_ms", "peak_rss_mib") if title == "Startup and Help" else ("session_cpu_ms", "peak_rss_mib", "pty_kib")
        for metric in metrics:
            scores = []
            for trials in data.values():
                median, p95 = quantiles([trial[metric] for trial in trials])
                scores.append(f"{median:.2f} / {p95:.2f}")
            print(f"| {metric} | {' | '.join(scores)} |")
    for name, binary in results["binaries"].items():
        print(f"{name} binary: {binary['executable_bytes'] / 1024**2:.2f} MiB")
    if args.output:
        args.output.write_text(json.dumps(results, indent=2) + "\n")


if __name__ == "__main__":
    main()

"""Compare live terminal geometry to upstream btop (requires the optional pyte package)."""

import errno
import fcntl
import os
from pathlib import Path
import pty
import select
import shutil
import signal
import struct
import sys
import tempfile
import termios
import time

import pyte


def capture(executable, cols, rows, keys=()):
    with tempfile.TemporaryDirectory() as config:
        child, master = pty.fork()
        if not child:
            os.environ.update(TERM="xterm-256color", LANG="en_US.UTF-8", XDG_CONFIG_HOME=config)
            os.environ.pop("NO_COLOR", None)
            fcntl.ioctl(0, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))
            os.execv(executable, [executable])
        screen = pyte.Screen(cols, rows)
        stream = pyte.ByteStream(screen)

        def drain(seconds):
            deadline = time.monotonic() + seconds
            while time.monotonic() < deadline:
                ready, _, _ = select.select([master], [], [], max(0, deadline - time.monotonic()))
                if not ready:
                    continue
                try:
                    data = os.read(master, 65536)
                except OSError as exc:
                    if exc.errno != errno.EIO:
                        raise
                    break
                if not data:
                    break
                stream.feed(data)

        try:
            drain(1.2)
            for key in keys:
                os.write(master, key)
                drain(0.35)
            return screen.display
        finally:
            try:
                os.kill(child, signal.SIGTERM)
            except ProcessLookupError:
                pass
            os.waitpid(child, 0)
            os.close(master)


def anchor(screen, label):
    for row, text in enumerate(screen):
        col = text.find(label)
        if col >= 0:
            return row + 1, col + 1
    raise AssertionError(f"Missing {label!r} in:\n" + "\n".join(screen))


if __name__ == "__main__":
    port = str(Path(sys.argv[1]).resolve())
    upstream = shutil.which(sys.argv[2] if len(sys.argv) > 2 else "btop")
    if upstream is None or os.path.realpath(upstream) == os.path.realpath(port):
        raise SystemExit("Pass a separately installed upstream btop executable")
    for cols, rows in [(80, 24), (100, 24), (120, 36)]:
        actual = capture(port, cols, rows)
        reference = capture(upstream, cols, rows)
        for title in ("¹cpu", "menu", "²mem", "disks", "³net", "⁴proc", "filter", "Pid:", "download", "upload", "select"):
            assert anchor(actual, title) == anchor(reference, title), (cols, rows, title, anchor(actual, title), anchor(reference, title))
        print(f"{cols}×{rows}: dashboard anchors match upstream")
    for key, title in [(b"h", "Description:"), (b"o", "[general]"), (b"m", "╔═╗╔═╗╔╦╗")]:
        actual = anchor(capture(port, 120, 36, (key,)), title)
        expected = anchor(capture(upstream, 120, 36, (key,)), title)
        assert actual[0] == expected[0] and abs(actual[1] - expected[1]) <= 2, (title, actual, expected)
    print("Main, help, and options overlay anchors match upstream within two cells")

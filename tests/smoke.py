"""Build-independent CLI and pseudo-terminal checks for a local btop binary."""

import errno
import fcntl
import os
from pathlib import Path
import pty
import re
import select
import signal
import struct
import subprocess
import sys
import tempfile
import termios
import time


binary = str(Path(sys.argv[1]).resolve())


def cli(*args):
    return subprocess.run(
        [binary, *args], stdin=subprocess.DEVNULL, capture_output=True,
        text=True, timeout=15, env=env,
    )


def size(fd, rows, cols):
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))


def expect(master, text):
    expected = text.encode()
    deadline = time.monotonic() + 8
    output = bytearray()
    while expected not in (output if text.startswith("\x1b") else re.sub(rb"\x1b\[[\d;]*m", b"", output)):
        remaining = deadline - time.monotonic()
        if remaining <= 0 or not select.select([master], [], [], remaining)[0]:
            raise AssertionError(f"Missing {text!r} in terminal output: {output[-1000:]!r}")
        try:
            chunk = os.read(master, 65536)
        except OSError as exc:
            if exc.errno != errno.EIO:
                raise
            chunk = b""
        if not chunk:
            raise AssertionError(f"Terminal closed before {text!r}: {output[-1000:]!r}")
        output.extend(chunk)
    return output


def interactive(*flags, marker="← cpu lazy →"):
    master, slave = pty.openpty()
    original = termios.tcgetattr(slave)
    size(slave, 24, 100)
    proc = subprocess.Popen([binary, "-u", "200", *flags], stdin=slave, stdout=slave, stderr=slave, env=env)
    try:
        screen = expect(master, marker)
        plain = re.sub(rb"\x1b\[[\d;]*m", b"", screen).decode("utf-8", errors="replace")
        assert "\x1b[?1049h" in plain
        if flags:
            if "--tty" in flags:
                assert "\x1b[1;1H┌" in plain and "\x1b[1;3H┐1cpu┌" in plain
                assert b"\x1b[38;2;" not in screen
            else:
                assert b"\x1b[38;5;" in screen
            os.write(master, b"q")
            expect(master, "\x1b[?1049l")
            assert proc.wait(timeout=8) == 0
            return
        assert "\x1b[1;3H┐¹cpu┌" in plain
        assert "\x1b[9;3H┐²mem┌" in plain
        assert "\x1b[9;48H┐⁴proc┌" in plain
        assert "\x1b[19;3H┐³net┌" in plain
        expect(master, "← cpu lazy →")  # idle refresh without input
        os.write(master, b"\x1b[C")
        expect(master, "← pid →")
        os.write(master, b"u")
        expect(master, "paused")
        os.write(master, b"fno-such-process-1516\r")
        expect(master, "No matching processes")
        os.write(master, b"\x1b[3~")
        expect(master, "Pid:")
        os.write(master, b"\x1b[B\r")
        expect(master, "Status:")
        os.write(master, b"\r")
        expect(master, "Pid:")
        os.write(master, b"s")
        expect(master, "Enter signal number:")
        os.write(master, b"\x1b")
        expect(master, "Pid:")
        os.write(master, b"m")
        expect(master, "╔═╗╔═╗╔╦╗")
        os.write(master, b"\r")
        expect(master, "[general]")
        os.write(master, b"\x1b")
        expect(master, "╔═╗╔═╗╔╦╗")
        os.write(master, b"m")
        os.write(master, b"h")
        expect(master, "Description:")
        os.write(master, b"h")
        expect(master, "← pid →")
        size(slave, 12, 50)
        proc.send_signal(signal.SIGWINCH)
        expect(master, "Needed: Width = 80 Height = 24")
        size(slave, 24, 100)
        proc.send_signal(signal.SIGWINCH)
        expect(master, "← pid →")
        os.write(master, b"q")
        expect(master, "\x1b[?1049l")
        assert proc.wait(timeout=8) == 0
        restored = termios.tcgetattr(slave)
        # macOS may set the transient PENDIN bit when switching back to canonical mode.
        pendin = getattr(termios, "PENDIN", 0x20000000 if sys.platform == "darwin" else 0)
        original[3] &= ~pendin
        restored[3] &= ~pendin
        assert restored == original, "terminal modes were not restored"
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=5)
        os.close(master)
        os.close(slave)


with tempfile.TemporaryDirectory() as cfg:
    env = dict(os.environ, XDG_CONFIG_HOME=cfg, TERM="xterm-256color")
    assert "--once" in cli("--help").stdout
    assert cli("--version").stdout.startswith("btop-blood ")
    assert cli("--update", "0").returncode == 2
    assert cli("--config", str(Path(cfg) / "missing")).returncode == 1
    assert cli().returncode == 1
    report = cli("--once")
    assert report.returncode == 0, report.stderr
    assert "\x1b" not in report.stdout
    assert "CPU:" in report.stdout and "Memory:" in report.stdout and "Disk" in report.stdout
    assert "Network" in report.stdout and "Processes" in report.stdout
    filtered = cli("--once", "--filter", str(os.getpid()))
    assert filtered.returncode == 0
    assert re.search(rf"^{os.getpid()}\s", filtered.stdout, re.M)
    # The native argv collector must not continue on into the environment.
    with subprocess.Popen(
        ["/bin/sleep", "30"], env=dict(env, BTOP_ARG_TEST="sentinel-not-an-argument"),
    ) as child:
        try:
            result = cli("--once", "--filter", str(child.pid))
            assert result.returncode == 0, result.stderr
            row = re.search(rf"^{child.pid}\s.*$", result.stdout, re.M)
            assert row and re.search(r"sleep\s+30", row.group()), result.stdout
            assert "sentinel-not-an-argument" not in result.stdout
        finally:
            child.terminate()
    interactive()
    interactive("--tty")
    interactive("--low-color")

print("CLI and pseudo-terminal smoke checks passed")

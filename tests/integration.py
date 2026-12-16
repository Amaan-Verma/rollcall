#!/usr/bin/env python3
"""Runs the real program in a pseudo-terminal and presses keys like a user."""
import fcntl
import os
import pty
import re
import select
import signal
import struct
import subprocess
import sys
import termios
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
AGENT = os.path.join(ROOT, "examples", "fake_agent.sh")
BACK = b"\x1d"


class Rollcall:
    def __init__(self, *args):
        self.pid, self.fd = pty.fork()
        if self.pid == 0:
            os.execv(os.path.join(ROOT, "rollcall"), ["rollcall", "-q", "0.5", *args])
        self.resize(24, 100)
        self.out = b""

    def resize(self, rows, cols):
        fcntl.ioctl(self.fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, 0, 0))

    def press(self, keys):
        self.out = b""  # only look at what happens after the key
        os.write(self.fd, keys)

    def expect(self, pattern, timeout=10):
        end = time.time() + timeout
        while time.time() < end:
            text = re.sub(rb"\x1b\[[0-9;?<>]*[A-Za-z]", b"", self.out).decode("utf8", "replace")
            if re.search(pattern, text):
                return
            if select.select([self.fd], [], [], 0.1)[0]:
                try:
                    self.out += os.read(self.fd, 65536)
                except OSError:
                    break
        raise AssertionError(f"did not see {pattern!r} in:\n{text[-1500:]}")

    def exit_code(self, timeout=8):
        end = time.time() + timeout
        while time.time() < end:
            if select.select([self.fd], [], [], 0.05)[0]:
                try:
                    os.read(self.fd, 65536)
                except OSError:
                    pass
            pid, status = os.waitpid(self.pid, os.WNOHANG)
            if pid:
                os.close(self.fd)
                return os.waitstatus_to_exitcode(status)
        os.kill(self.pid, signal.SIGKILL)
        raise AssertionError("rollcall did not exit")


def test_answering_a_question():
    r = Rollcall(f"agent::{AGENT} 0.2", "bad::exit 3")
    r.expect(r"bad\s+FAILED\s+\S+\s+exit 3")
    r.expect(r"agent\s+WAITING.*\(y/n\)")
    r.expect(r"1 waiting for you")
    r.press(b"w")  # jump to the waiting one
    r.expect(r"Apply this edit\? \(y/n\)")
    r.press(b"y\r")
    r.expect(r"DONE \(exit 0\)")
    r.press(BACK)
    r.expect(r"agent\s+DONE")
    r.press(b"q")
    assert r.exit_code() == 0


def test_ctrl_c_goes_to_the_session():
    r = Rollcall("a::echo ready; sleep 60", "b::sleep 60")
    r.press(b"1")
    r.expect(r"ready")
    time.sleep(0.3)  # sh can miss Ctrl+C in the instant before sleep starts
    r.press(b"\x03")
    r.expect(r"FAILED \(exit 130\)")
    r.press(BACK)
    r.expect(r"b\s+(WORKING|QUIET)")  # the other one is untouched
    r.press(b"q")
    r.expect(r"1 still running")
    r.press(b"y")
    assert r.exit_code() == 0


def test_stop_and_restart():
    r = Rollcall("s::trap '' HUP; echo stubborn; while :; do sleep 0.1; done")
    r.expect(r"stubborn")
    r.press(b"x")
    r.expect(r"s\s+STOPPED")  # ignores the hang-up, so it gets killed
    r.press(b"r")
    r.expect(r"s\s+(WORKING|QUIET)")
    r.press(b"q")
    r.expect(r"still running")
    r.press(b"y")
    assert r.exit_code() == 0


def test_resize_reaches_the_session():
    r = Rollcall("sh::while read x; do stty size; done")
    r.press(b"1")
    time.sleep(0.5)
    r.resize(31, 97)
    time.sleep(0.5)
    r.press(b"\r")
    r.expect(r"31 97")
    r.press(BACK)
    r.expect(r"Rollcall")
    r.press(b"q")
    r.expect(r"still running")
    r.press(b"y")
    assert r.exit_code() == 0


def test_cursor_question_is_answered_in_background():
    code = ("import sys,tty,os; tty.setraw(0); os.write(1,b'\\x1b[6n'); "
            "r=os.read(0,20); print('answer',repr(r),end='\\r\\n')")
    r = Rollcall(f'q::python3 -c "{code}"')
    r.expect(r"answer b'\\x1b\[1;1R'")
    r.expect(r"q\s+DONE")
    r.press(b"q")
    assert r.exit_code() == 0


def test_heavy_output():
    r = Rollcall("big::seq 1 300000", "ok::echo fine")
    r.expect(r"big\s+DONE\s+\S+\s+300000", 20)
    r.press(b"q")
    assert r.exit_code() == 0


def test_killing_rollcall_leaves_nothing_behind():
    marker = f"31{os.getpid()}"
    r = Rollcall(f"z::sleep {marker}")
    r.expect(r"z\s+(WORKING|QUIET)")
    os.kill(r.pid, signal.SIGTERM)
    assert r.exit_code() == 0
    left = subprocess.run(["pgrep", "-f", f"sleep {marker}"], stdout=subprocess.PIPE).stdout
    assert left == b"", f"left behind: {left}"


def test_bad_arguments():
    def run(*args):
        return subprocess.run([os.path.join(ROOT, "rollcall"), *args],
                              stdin=subprocess.DEVNULL, capture_output=True).returncode
    assert run() == 2
    assert run("-q", "zero", "ls") == 2
    assert run("-f", "/no/such/file") == 2
    assert run(*["ls"] * 10) == 2
    assert run("ls") == 2  # not a terminal
    assert run("--help") == 0


if __name__ == "__main__":
    failed = 0
    for name, test in list(globals().items()):
        if name.startswith("test_"):
            try:
                test()
                print("ok    ", name)
            except AssertionError as error:
                failed += 1
                print("FAILED", name, error)
    sys.exit(1 if failed else 0)

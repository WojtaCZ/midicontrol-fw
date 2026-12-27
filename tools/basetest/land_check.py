#!/usr/bin/env python3
"""Checks that the base runs the firmware of HEAD (used by `land`, see .land.json). Standard library only.

Asks the base over USB-CDC for INFO_RESP and requires: the git revision is HEAD, the base does not reboot and records no
new fault while it is watched. Exit code 0 = fine."""

import glob
import os
import select
import subprocess
import sys
import termios
import time
import tty

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import proto  # noqa: E402

GET_INFO, INFO_RESP = 0x52, 0x53
REVISION, UPTIME_MS, FAULT_COUNT = 0x01, 0x05, 0x07
APPEAR_S, WATCH_S = 20, 8


def read(path):
    try:
        with open(path) as f:
            return f.read().strip()
    except OSError:
        return ""


def find_port():
    """The protocol CDC (interface 00) of abcd:1234, or None."""
    for d in glob.glob("/sys/class/tty/ttyACM*"):
        itf = os.path.realpath(d + "/device")
        usb = os.path.dirname(itf)
        if (read(usb + "/idVendor"), read(usb + "/idProduct"), read(itf + "/bInterfaceNumber")) != ("abcd", "1234", "00"):
            continue
        node, want = "/dev/" + os.path.basename(d), read(d + "/dev")
        try:
            st = os.stat(node)
            have = f"{os.major(st.st_rdev)}:{os.minor(st.st_rdev)}"
        except OSError:
            have = ""
        if have != want:  # no udev in the container: recreate a missing or stale node
            subprocess.run(["sudo", "-n", "rm", "-f", node], check=True)
            subprocess.run(["sudo", "-n", "mknod", "-m", "666", node, "c", *want.split(":")], check=True)
        return node
    return None


def ask(node):
    """One GET_INFO -> {tag: value}, or None."""
    try:
        fd = os.open(node, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    except OSError:
        return None
    try:
        tty.setraw(fd)
        termios.tcflush(fd, termios.TCIOFLUSH)
        parser, end = proto.FrameParser(), time.monotonic() + 2
        os.write(fd, proto.encode(proto.ADDR_PC, proto.ADDR_BASE, 1, GET_INFO))
        while time.monotonic() < end:
            if not select.select([fd], [], [], 0.2)[0]:
                continue
            for p in parser.feed(os.read(fd, 512)):
                if p.src != proto.ADDR_BASE or p.mtype != INFO_RESP:
                    continue
                os.write(fd, proto.encode(proto.ADDR_PC, proto.ADDR_BASE, 2, proto.MT.ACK, bytes([p.pid])))
                info, d = {}, p.payload
                while len(d) >= 2:
                    info[d[0]] = d[2:2 + d[1]]
                    d = d[2 + d[1]:]
                return info
    except (OSError, termios.error):  # the base went away
        return None
    finally:
        os.close(fd)
    return None


def number(info, tag):
    return int.from_bytes(info.get(tag, b""), "little")


def main():
    head = subprocess.run(["git", "rev-parse", "HEAD"], capture_output=True, text=True, check=True).stdout.strip()
    end, first = time.monotonic() + APPEAR_S, None
    while first is None and time.monotonic() < end:
        node = find_port()
        first = ask(node) if node else None
        if first is None:
            time.sleep(0.5)
    if first is None:
        sys.exit(f"FAIL: the base does not answer on USB within {APPEAR_S} s")
    rev = first.get(REVISION, b"").decode("ascii", "replace")
    print(f"base runs {rev or '(no revision)'}, up {number(first, UPTIME_MS) / 1000:.1f} s, faults {number(first, FAULT_COUNT)}")
    if len(rev) < 7 or not head.startswith(rev):
        sys.exit(f"FAIL: expected the firmware of {head[:9]}")

    time.sleep(WATCH_S)
    node = find_port()
    last = ask(node) if node else None
    if last is None:
        sys.exit(f"FAIL: the base stopped answering within {WATCH_S} s")
    if number(last, UPTIME_MS) < number(first, UPTIME_MS) + WATCH_S * 1000 - 1000:
        sys.exit("FAIL: the base rebooted while it was watched")
    if number(last, FAULT_COUNT) != number(first, FAULT_COUNT):
        sys.exit("FAIL: the base recorded a new fault")
    print(f"OK: still running after {number(last, UPTIME_MS) / 1000:.1f} s, no new fault")


if __name__ == "__main__":
    main()

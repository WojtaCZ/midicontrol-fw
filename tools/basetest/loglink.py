"""PC side of the base log CDC ("MIDIControl log"): text lines `[%6lu.%03lu] L tag: text\\r\\n`.

The reader thread assembles received data into whole lines (`.history`); `lines`/`wait_for` read onward from the cursor.
Replies to commands (`level d`, `dump`, `help`) are lines without the log prefix."""

import re
import threading
import time

import serial

import usblink

LINE_RE = re.compile(r"^\[ *\d+\.\d{3}\] [EWID] [a-z]{1,6}: .{0,120}~?$")
MARKER_RE = re.compile(r"^(--- .* ---|\[dropped \d+\])$")


def is_log_line(line: str) -> bool:
    return bool(LINE_RE.match(line))


def is_marker(line: str) -> bool:
    return bool(MARKER_RE.match(line))


def find_log_port() -> str:
    return usblink.find_port(name=usblink.LOG_ITF_NAME)


class LogLink:
    # Every LogLink not yet closed, in opening order: the `log` fixture (test_log.py) closes the ones its test opened
    # (helpers like test_fault.reboot() return a new LogLink, and a test that only rebinds `log` would leak it: its reader
    # keeps the tty open, the next test's open is a second access and the base never sees DTR drop)
    live = []

    def __init__(self, port=None, ser=None):
        self.port = port or (None if ser else find_log_port())
        self.ser = ser or serial.Serial(self.port, 115200, timeout=0.05, write_timeout=2)
        self.history = []  # [(receive time, line)] all whole lines
        self.raw = b""
        self._buf = b""
        self._synced = False  # first line after open may be cut (see _read_loop)
        self._pos = 0  # cursor for lines()/wait_for()
        self._cv = threading.Condition()
        self._stop = threading.Event()
        self.error = None
        self._reader = threading.Thread(target=self._read_loop, daemon=True)
        self._reader.start()
        LogLink.live.append(self)

    def _read_loop(self):
        try:
            while not self._stop.is_set():
                try:
                    data = self.ser.read(512)
                except (serial.SerialException, OSError):
                    if self._stop.is_set():
                        return
                    raise
                if not data:
                    continue
                with self._cv:
                    self.raw += data
                    self._buf += data
                    if not self._synced:
                        # Opening the tty raises DTR, the base starts replaying its ring at once, and pyserial's open()
                        # then flushes the input buffer (TCIFLUSH): the first line can arrive without its beginning.
                        # Whole lines start with "[" (log) or "-" (markers); anything else up to the first newline is a stub.
                        if self._buf[:1] in (b"[", b"-"):
                            self._synced = True
                        elif b"\n" in self._buf:
                            self._buf = self._buf.split(b"\n", 1)[1]
                            self._synced = True
                    while self._synced and b"\n" in self._buf:
                        line, self._buf = self._buf.split(b"\n", 1)
                        self.history.append((time.monotonic(), line.rstrip(b"\r").decode(errors="replace")))
                    self._cv.notify_all()
        except BaseException as e:  # noqa: BLE001 - surface it to the test
            self.error = e

    def _check(self):
        if self.error is not None:
            raise RuntimeError(f"loglink thread failed: {self.error!r}") from self.error

    def _next(self, deadline):
        """Next line from the cursor, or None after the deadline."""
        with self._cv:
            while self._pos >= len(self.history):
                self._check()
                left = deadline - time.monotonic()
                if left <= 0:
                    return None
                self._cv.wait(min(left, 0.1))
            line = self.history[self._pos][1]
            self._pos += 1
            return line

    def skip(self):
        """Cursor to the end: the next lines()/wait_for() see only new lines."""
        with self._cv:
            self._pos = len(self.history)

    def lines(self, timeout: float, pred=None) -> list:
        """Whole lines received during `timeout` (from the cursor). With `pred` it ends earlier, at the first line where pred(line) holds."""
        end = time.monotonic() + timeout
        out = []
        while True:
            line = self._next(end)
            if line is None:
                return out
            out.append(line)
            if pred is not None and pred(line):
                return out

    def wait_for(self, regex: str, timeout: float) -> re.Match:
        """First line from the cursor that matches `regex` (re.search); otherwise AssertionError."""
        rx = re.compile(regex)
        end = time.monotonic() + timeout
        seen = []
        while True:
            line = self._next(end)
            if line is None:
                tail = "\n".join(seen[-15:])
                raise AssertionError(f"log: {regex!r} not seen within {timeout} s; last lines:\n{tail}")
            seen.append(line)
            m = rx.search(line)
            if m:
                return m

    def command(self, text: str, timeout: float = 1.5, quiet: float = 0.3) -> list:
        """Sends a command + CRLF; returns the reply lines (lines without the log prefix and not markers). Log lines received
        in the meantime stay in the history (the cursor is not advanced by them)."""
        with self._cv:
            # Right after open the replay (with a possibly cut first line) may still be on its way: give it a moment
            # so the cut line is recognised as such and not mistaken for the reply.
            end_wait = time.monotonic() + 0.5
            while not self._synced and time.monotonic() < end_wait:
                self._cv.wait(0.05)
            start = len(self.history)
            if not self._synced and not self._buf:
                self._synced = True  # nothing pending from the open: the next bytes are the reply, which may not start with "["
        self.ser.write(text.encode() + b"\r\n")
        self.ser.flush()
        end = time.monotonic() + timeout
        replies = []
        last = None
        while time.monotonic() < end:
            self._check()
            with self._cv:
                new = [l for _, l in self.history[start:]]
            replies = [l for l in new if not is_log_line(l) and not is_marker(l)]
            if replies:
                if last is None or len(replies) != last[0]:
                    last = (len(replies), time.monotonic())
                elif time.monotonic() - last[1] > quiet:
                    break
            time.sleep(0.05)
        return replies

    def close(self):
        if self in LogLink.live:
            LogLink.live.remove(self)
        self._stop.set()
        self._reader.join(1)
        usblink.close_port(self.ser)

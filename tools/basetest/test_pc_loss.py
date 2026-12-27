"""SYS-PC-03 / D1: on PC present -> PC lost the base sends All Notes Off to DIN and switches the SSR off, once.

Three ways to lose the PC: `frozen` (port open, keepalive stops), `killed` (the process is gone, port closed) and `usb` (the
base drops its D+ pull-up through the probe, so the host sees an unplugged device; unlike a pulled cable the base keeps VBUS).
KEEPALIVE_LOSS is 6 s (lib/protocol constants.hpp).

The SSR is switched on through the probe only shortly before the loss, so the organ supply is on for a few seconds at most.
Images built with other options: BASETEST_PC_LOSS=<delay in s> or BASETEST_PC_LOSS=off, plus BASETEST_BASE_ELF (README).
D19 (no PC ever seen keeps power) needs a base that never heard the PC: covered by the host test PcLossGuard.
"""

import os
import time

import pytest

from conftest import KEEPALIVE_LOSS_MS, wait_until
from dbg import BASE_GPIOA_BSRR
from test_cdc_local import MENUITEM_CHECKED, MENUITEM_SIZE, checkbox_power

SSR_PIN = 4
USB_BCDR, DPPU = 0x40005C58, 1 << 15
LATE_S = 4.5  # the last keepalive is up to 1 s old when the silence starts: the loss comes 5-6 s after it

OPTION = os.environ.get("BASETEST_PC_LOSS", "0")
SWITCH_OFF = OPTION != "off"
DELAY_S = int(OPTION) if SWITCH_OFF else 0
LOSS_LINE = "PC lost: all notes off, organ power " + (
    "not changed" if not SWITCH_OFF else f"off in {DELAY_S} s" if DELAY_S else "off")
STILL_LOST = "PC still lost: organ power off"


def stamp(line: str) -> float:
    """[ssssss.mmm] of a log line, in seconds."""
    return float(line[1:line.index("]")])


def ssr(base) -> int:
    return base.gpio("A", SSR_PIN)


def ssr_on(base):
    """SSR and the menu checkbox on, without a packet (it would count as a sign of life of the PC)."""
    base.write32(BASE_GPIOA_BSRR, 1 << SSR_PIN)
    base.write(base.sym("GUI::settingsItems") + 1 * MENUITEM_SIZE + MENUITEM_CHECKED, b"\x01")


def ssr_off(base):
    base.write32(BASE_GPIOA_BSRR, 1 << (SSR_PIN + 16))
    base.write(base.sym("GUI::settingsItems") + 1 * MENUITEM_SIZE + MENUITEM_CHECKED, b"\x00")


def pc_alive(base) -> bool:
    return base.read_bool("router::_pcAliveLogged")


class Loss:
    """Silences the PC in one of the three ways, SSR on late in the silence; restore() brings the PC back."""

    def __init__(self, how, link, base):
        self.how, self.link, self.base = how, link, base
        # a previous pytest run may have just left the base in "PC lost": wait for this session's keepalives
        wait_until(lambda: pc_alive(base), 8.0, what="PC alive")
        self.before = set(base.debug_log())
        self.silent = True
        if how == "frozen":
            link.pause_keepalive(True)
        else:
            link.detach()
        if how == "usb":
            base.write32(USB_BCDR, base.read_uint(USB_BCDR) & ~DPPU)
        time.sleep(LATE_S)
        assert pc_alive(base), "PC lost too early"
        ssr_on(base)
        assert ssr(base) == 1

    def lines(self, text) -> list:
        """New log lines that end with `text` (read from RAM: with `usb` the log port is gone too)."""
        return [l for l in self.base.debug_log() if l not in self.before and l.endswith(text)]

    def wait_lost(self):
        wait_until(lambda: self.lines(LOSS_LINE), KEEPALIVE_LOSS_MS / 1000 - LATE_S + 1.5, 0.05, what=LOSS_LINE)

    def restore(self):
        if not self.silent:
            return
        self.silent = False
        if self.how == "frozen":
            self.link.pause_keepalive(False)
            return
        if self.how == "usb":
            self.base.write32(USB_BCDR, self.base.read_uint(USB_BCDR) | DPPU)
        self.link.attach(settle=2.0 if self.how == "usb" else 0.0)


@pytest.fixture
def lose(link, base):
    made = []

    def make(how):
        made.append(Loss.__new__(Loss))
        made[-1].silent = False  # until __init__ silences the PC
        made[-1].__init__(how, link, base)
        return made[-1]

    yield make
    ssr_off(base)
    for loss in made:
        loss.restore()


@pytest.mark.skipif(not SWITCH_OFF, reason="image without the switch-off")
@pytest.mark.parametrize("how", ["frozen", "killed", "usb"])
def test_pc_loss_cuts_organ_power(lose, base, how):
    loss = lose(how)
    loss.wait_lost()
    if DELAY_S:
        assert ssr(base) == 1, "SSR off before the delay ended"
        wait_until(lambda: ssr(base) == 0, DELAY_S + 1.0, 0.02, what="SSR off after the delay")
        # by the clock of the base: reading its log through the probe takes ~0.5 s, too slow to time it from here
        waited = stamp(loss.lines(STILL_LOST)[0]) - stamp(loss.lines(LOSS_LINE)[0])
        assert abs(waited - DELAY_S) < 0.05, waited
    assert ssr(base) == 0, "SSR still on after PC loss"
    wait_until(lambda: checkbox_power(base) == 0, 0.5, 0.05, what="menu power checkbox synced")
    # PC back: the SSR stays off until the PC asks for it, and the cut-off does not repeat
    loss.restore()
    wait_until(lambda: pc_alive(base), 5.0, what="PC alive again")
    time.sleep(2.0)
    assert ssr(base) == 0
    assert len(loss.lines(LOSS_LINE)) == 1, "cut-off repeated after the PC returned"


@pytest.mark.skipif(not DELAY_S, reason="image without a delay")
def test_pc_back_within_the_delay_keeps_power(lose, base):
    loss = lose("frozen")
    loss.wait_lost()
    loss.restore()
    wait_until(lambda: pc_alive(base), 1.5, 0.05, what="PC alive again")
    time.sleep(DELAY_S)
    assert ssr(base) == 1, "SSR switched off although the PC came back"
    assert not loss.lines(STILL_LOST)


@pytest.mark.skipif(SWITCH_OFF, reason="image with the switch-off")
def test_pc_loss_leaves_organ_power(lose, base):
    loss = lose("frozen")
    loss.wait_lost()
    time.sleep(1.5)
    assert ssr(base) == 1
    assert checkbox_power(base) == 1

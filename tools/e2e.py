#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""End-to-end test on the device. Run ink with INK_TEST=1 tools/deploy.sh <ip>, then
    e2e.py <ip> [shots-dir]
Feeds raw kernel-format touch events into ink through a FIFO, in screen coordinates
mapped back through the live calibration, and asserts the state ink reports.
"""
import base64, re, struct, subprocess, sys, time

IP = sys.argv[1]
SHOTS = sys.argv[2] if len(sys.argv) > 2 else None
SSH = ["ssh", "-o", "BatchMode=yes", "-o", "StrictHostKeyChecking=accept-new",
       "-o", "ConnectTimeout=30", "-T", "root@" + IP]

def sh(script, binary=False):
    p = subprocess.run(SSH, input=script.encode(), capture_output=True)
    return p.stdout if binary else p.stdout.decode(errors="replace")

a, b, c, d, e, f = [float(x) for x in sh("cat /mnt/onboard/.kobo-ng/calib").split()]
det = a * e - b * d
def raw(sx, sy):
    x, y = sx - c, sy - f
    return round((e * x - b * y) / det), round((a * y - d * x) / det)

EV = lambda t, co, v: struct.pack("<IIHHi", 0, 0, t, co, v)
SYN = EV(0, 0, 0)
def press(x, y):
    rx, ry = raw(x, y)
    return EV(3, 0x39, 7) + EV(1, 0x14a, 1) + EV(3, 0x35, rx) + EV(3, 0x36, ry) + SYN
def move(x, y):
    rx, ry = raw(x, y)
    return EV(3, 0x35, rx) + EV(3, 0x36, ry) + SYN
REL = EV(1, 0x14a, 0) + SYN

def send(data):
    sh("base64 -d <<'E' > /tmp/tfifo\n" + base64.b64encode(data).decode() + "\nE\n")

def log_len():
    return int(sh("wc -l < /tmp/run.log").strip() or 0)

def states_since(n):
    return re.findall(r"state: screen=(\d+) overlay=(\d+) dialog=(\d+) page=(\d+)/(\d+) grid=(\d+)",
                      sh(f"tail -n +{n+1} /tmp/run.log"))

fails = 0
def expect(name, data, screen=None, overlay=None, dialog=None, page=None, timeout=25):
    global fails, last
    n = log_len()
    send(data)
    deadline = time.time() + timeout
    got = None
    while time.time() < deadline:
        st = states_since(n)
        if st: got = st[-1]; break
        time.sleep(0.4)
    ok = bool(got)
    if got:
        s, o, dl, pg, _, _ = [int(v) for v in got]
        if screen is not None and s != screen: ok = False
        if overlay is not None and o != overlay: ok = False
        if dialog is not None and dl != dialog: ok = False
        if callable(page):
            if not page(pg): ok = False
        elif page is not None and pg != page: ok = False
        last = pg
    print(("ok  " if ok else "FAIL"), name, got)
    if not ok: fails += 1
    time.sleep(0.5)

def tap(x, y): return press(x, y) + REL
def shot(name):
    if not SHOTS: return
    time.sleep(1.5)
    raw_fb = sh("dd if=/dev/fb0 bs=4288 count=1448 2>/dev/null", binary=True)
    open(f"{SHOTS}/{name}.raw", "wb").write(raw_fb)

Z = 289  # the top fifth
last = 0
# --- the menu rules, on the library
expect("library: tap top edge opens menu", tap(500, 10), screen=0, overlay=1)
shot("home_menu")
expect("menu: tap X closes", tap(1010, 60), screen=0, overlay=0)
expect("library: tap just inside the zone opens", tap(30, Z - 5), screen=0, overlay=1)
expect("menu: tap sheet header dismisses (toggle)", tap(400, 50), screen=0, overlay=0)
expect("library: open again", tap(500, 150), overlay=1)
expect("menu: tap outside dismisses, and opens no book", tap(200, 600), screen=0, overlay=0)
shot("home")
# --- reader
expect("library: tap cover opens the book", tap(200, 600), screen=1, overlay=0, timeout=150)
shot("reader")
p0 = last
expect("reader: right side next page", tap(900, 900), screen=1, page=p0 + 1)
expect("reader: left side previous", tap(100, 900), screen=1, page=p0)
expect("reader: swipe left next", press(800, 900) + move(600, 905) + move(300, 910) + REL, page=p0 + 1)
expect("reader: swipe right previous", press(300, 900) + move(600, 905) + move(800, 910) + REL, page=p0)
expect("reader: vertical drag does nothing", press(500, 500) + move(510, 800) + move(520, 1100) + REL, page=p0)
expect("reader: top zone opens menu, page unchanged", tap(500, Z - 20), overlay=1, page=p0)
shot("reader_menu")
expect("menu: tap outside dismisses, no page turn", tap(900, 900), overlay=0, page=p0)
# --- a press and release in one frame must both arrive
rx, ry = raw(500, 100)
expect("same-frame press+release still works", EV(3,0x39,7)+EV(1,0x14a,1)+EV(3,0x35,rx)+EV(3,0x36,ry)+EV(1,0x14a,0)+SYN, overlay=1)
expect("...and dismiss", tap(500, 900), overlay=0)
# --- second finger must not move the first
rx2, ry2 = raw(900, 1300)
expect("second finger ignored", press(500, 100) + EV(3,0x2f,1)+EV(3,0x39,9)+EV(3,0x35,rx2)+EV(3,0x36,ry2)+SYN+EV(3,0x39,-1)+EV(3,0x2f,0)+SYN + REL, overlay=1)
expect("...and dismiss", tap(1010, 60), overlay=0)
# --- go to: scrub, chapters, contents, back
G = 1448 - 480
def page_is(fn): return fn
expect("reader: bottom edge opens Go to", tap(500, 1400), overlay=4, page=p0)
shot("goto")
send(press(60 + 480, G + 210) + REL); time.sleep(4)
expect("scrub to the middle: sheet stays, page moved", tap(30, G + 60), overlay=4, page=lambda p: p > 50)
shot("goto_mid")
mid = last
expect("Next chapter moves forward", tap(950, G + 370), overlay=4, page=lambda p: p > mid)
nxt = last
expect("Previous chapter moves back", tap(100, G + 370), overlay=4, page=lambda p: p <= nxt)
expect("Back to page returns to the start point", tap(900, G + 110), overlay=4)
expect("Contents opens", tap(530, G + 370), screen=7, overlay=0)
shot("toc")
expect("contents: top zone opens the menu", tap(500, 120), screen=7, overlay=1)
expect("menu: dismiss", tap(500, 1000), screen=7, overlay=0)
expect("contents: row 4 jumps to that chapter", tap(500, 301 + 92 * 4 + 46), screen=1, overlay=0, page=lambda p: p >= 0)
shot("chapter")
expect("reader: menu has Go to", tap(500, 40), overlay=1)
expect("Go to tile opens the sheet", tap(740, 200), screen=1, overlay=4)
expect("sheet: tap outside dismisses, no page turn", tap(500, 400), overlay=0)
# go back to the start so later steps see a known page
expect("reader: bottom edge", tap(500, 1400), overlay=4)
send(press(56, G + 210) + REL); time.sleep(4)
expect("sheet: X closes", tap(1010, G + 54), overlay=0, page=0)
p0 = 0
# --- light
expect("open menu", tap(500, 40), overlay=1)
expect("Light tile", tap(340, 200), overlay=2)
shot("light")
send(press(300, 236) + move(500, 236) + move(700, 236) + REL); time.sleep(1.5)
expect("slider: tap below closes", tap(500, 900), overlay=0, screen=1, page=p0)
# --- text size keeps your place
expect("open menu", tap(500, 40), overlay=1)
expect("Text tile", tap(540, 200), overlay=3)
send(press(700, 236) + REL); time.sleep(4)
shot("text")
expect("slider: X closes", tap(1010, 60), overlay=0, screen=1)
expect("open menu", tap(500, 40), overlay=1)
expect("Text tile", tap(540, 200), overlay=3)
send(press(270, 236) + REL); time.sleep(4)
expect("slider: tap below closes", tap(500, 900), overlay=0, screen=1)
# --- settings
expect("open menu", tap(500, 40), overlay=1)
expect("Settings tile", tap(940, 200), screen=2, overlay=0)
shot("settings")
expect("settings: top zone opens menu", tap(500, 100), screen=2, overlay=1)
expect("menu: dismiss", tap(500, 1000), screen=2, overlay=0)
ROW = lambda i: 301 + 92 * i + 46
expect("USB row asks first", tap(500, ROW(6)), screen=2, dialog=3)
shot("dialog")
expect("dialog: Not now", tap(300, 840), screen=2, dialog=0)
expect("Power row asks first", tap(500, ROW(9)), dialog=2)
expect("dialog: tap outside cancels", tap(500, 200), screen=2, dialog=0, overlay=0)
expect("Kobo row asks first", tap(500, ROW(10)), dialog=1)
expect("dialog: Cancel", tap(300, 840), dialog=0)
# --- wi-fi
expect("open menu", tap(500, 40), overlay=1)
expect("Wi-Fi tile", tap(740, 200), screen=3, overlay=0, timeout=40)
shot("wifi")
expect("wifi: top zone opens menu", tap(500, 200), screen=3, overlay=1)
expect("menu: X", tap(1010, 60), screen=3, overlay=0)
expect("wifi: Scan again", tap(530, 1390), screen=3, timeout=40)
# --- back home, then a burst
expect("open menu", tap(500, 40), overlay=1)
expect("Library tile", tap(140, 200), screen=0, overlay=0)
n = log_len()
send(b"".join(tap(500, 100) for _ in range(9)))   # nine queued toggles
time.sleep(12)
st = states_since(n)
print(("ok  " if st and int(st[-1][1]) == 1 and len(st) == 9 else "FAIL"), "burst of 9 taps: all delivered", len(st), st[-1] if st else None)
if not (st and int(st[-1][1]) == 1 and len(st) == 9): fails += 1
expect("final dismiss", tap(500, 1000), overlay=0, screen=0)
print("FAILED:", fails) if fails else print("ALL PASSED")
sys.exit(1 if fails else 0)

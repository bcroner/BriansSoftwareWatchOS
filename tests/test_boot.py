#!/usr/bin/env python3
"""Boots build/bwatchos.bin in QEMU and uses it: presses keys on the virtual
keyboard, sends companion packets, reads the serial log and takes screenshots.

  tests/test_boot.py [--shots DIR]     # DIR keeps the screenshots (PPM)
"""
import argparse
import json
import pathlib
import socket
import subprocess
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
W, H = 396, 484
RED, GREEN, WHITE = (0xFF, 0x3B, 0x30), (0x34, 0xC7, 0x59), (255, 255, 255)


class Watch:
    def __init__(self, tmp, net=True, bare=False):
        self.tmp = pathlib.Path(tmp)
        self.log = self.tmp / "serial.log"
        self.log.write_text("")
        qmp = self.tmp / "qmp.sock"
        qmp.unlink(missing_ok=True)
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.bind(("127.0.0.1", 0))
            self.port = s.getsockname()[1]
        cmd = ["qemu-system-aarch64", "-M", "virt,gic-version=2", "-cpu", "cortex-a53", "-m", "128M",
               "-display", "none", "-monitor", "none", "-serial", f"file:{self.log}",
               "-qmp", f"unix:{qmp},server,nowait", "-rtc", "base=2026-12-31T23:58:50",
               "-kernel", str(ROOT / "build/bwatchos.bin")]
        if not bare:
            cmd += ["-device", "ramfb", "-device", "virtio-keyboard-device"]
        if net and not bare:
            cmd += ["-netdev", f"user,id=n0,hostfwd=udp:127.0.0.1:{self.port}-:5555",
                    "-device", "virtio-net-device,netdev=n0"]
        else:
            cmd += ["-nic", "none"]
        self.proc = subprocess.Popen(cmd, stderr=subprocess.DEVNULL)
        for _ in range(100):
            try:
                self.sock = socket.socket(socket.AF_UNIX)
                self.sock.connect(str(qmp))
                break
            except OSError:
                time.sleep(0.1)
        self.rfile = self.sock.makefile()
        self.rfile.readline()
        self.qmp("qmp_capabilities")
        try:
            self.wait("[WatchOS] Ready")
        except BaseException:
            self.close()
            raise

    def qmp(self, cmd, **args):
        self.sock.sendall(json.dumps({"execute": cmd, "arguments": args}).encode() + b"\n")
        while True:
            r = json.loads(self.rfile.readline())
            if "error" in r:
                raise RuntimeError(r)
            if "return" in r:
                return r["return"]

    def text(self):
        return self.log.read_text(errors="replace").replace("\r", "")

    def wait(self, what, count=1, timeout=30):
        end = time.time() + timeout
        while time.time() < end:
            t = self.text()
            assert "[PANIC]" not in t, t
            if t.count(what) >= count:
                return
            time.sleep(0.05)
        raise AssertionError(f"timed out waiting for {what!r}; log:\n{self.text()}")

    def key(self, *names):
        for n in names:
            self.qmp("send-key", keys=[{"type": "qcode", "data": n}], **{"hold-time": 30})
            time.sleep(0.12)

    def screen(self, name, key=None):
        n = self.text().count(f"screen={name}\n")
        self.key(*([key] if isinstance(key, str) else key))
        self.wait(f"screen={name}\n", n + 1)

    def open(self, index, name):
        """From the grid with the crown on app 0."""
        self.key(*["s"] * index)
        self.screen(name, "ret")

    def back(self, index):
        self.screen("GRID", "spc")
        self.key(*["w"] * index)

    def send(self, msg):
        n = self.text().count("Received: ")
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
            s.sendto(msg if isinstance(msg, bytes) else msg.encode(), ("127.0.0.1", self.port))
        self.wait("Received: ", n + 1)

    def shot(self, name):
        time.sleep(0.25)
        path = self.tmp / f"{name}.ppm"
        self.qmp("screendump", filename=str(path))
        data = path.read_bytes()
        magic, dims, _, px = data.split(b"\n", 3)
        assert magic == b"P6" and dims == f"{W} {H}".encode(), (magic, dims)
        return px

    def close(self):
        self.proc.kill()
        self.proc.wait()


def count(px, color, box=(0, 0, W, H)):
    c = bytes(color)
    x0, y0, x1, y1 = box
    return sum(px[(y * W + x) * 3:(y * W + x) * 3 + 3] == c
               for y in range(y0, y1) for x in range(x0, x1))


def tv_remote_test(w):
    """A stand-in TV on the real port, which loses the first copy of a press."""
    tv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        tv.bind(("127.0.0.1", 5556))
    except OSError:
        print("skipping the TV remote: UDP port 5556 is in use here")
        return
    tv.settimeout(0.1)

    def serve(want, lose=0):
        end = time.time() + 15
        while time.time() < end:
            try:
                data, peer = tv.recvfrom(100)
            except TimeoutError:
                continue
            _, number, key = data.decode().split("|")
            if key == want and lose:
                lose -= 1
                lost = number
                continue
            tv.sendto(f"TV|{number}|PLAYING|75|Salt".encode(), peer)
            if key == want:
                assert "lost" not in locals() or lost == number
                return
        raise AssertionError(f"the watch never sent {want}")

    w.screen("TVREMOTE", "ret")
    serve("HELLO")
    w.wait("[TV] connected")
    for key, name in (("w", "UP"), ("a", "LEFT"), ("ret", "SELECT"), ("p", "PLAY"), ("equal", "VOLUP"), ("b", "BACK")):
        w.key(key)
        serve(name, lose=1 if name == "PLAY" else 0)
    w.shot("tv_remote")
    tv.close()
    w.wait("[TV] lost", timeout=10)
    w.shot("tv_lost")
    w.screen("GRID", "spc")


def vision_test(w):
    """A stand-in headset: it stays silent, asks, allows, and loses a datagram."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.bind(("127.0.0.1", 5558))
    except OSError:
        print("skipping Vision: UDP port 5558 is in use here")
        return
    s.settimeout(0.1)
    st = {"seen": 0, "seq": 0, "state": "V|0|0||", "peer": None, "events": [], "states": []}

    def say(kind, payload="", seq=0):
        s.sendto(f"BSL1|V|{st['id']}|77|{st['session']}|{seq}|{st['seen']}|{kind}|{payload}".encode(), st["peer"])

    def run(until, event=None, timeout=15):
        """Answer the watch until the condition holds and any event is acknowledged."""
        if event:
            st["seq"] += 1
        end, dropped = time.time() + timeout, False
        while time.time() < end:
            try:
                data, st["peer"] = s.recvfrom(300)
            except TimeoutError:
                data = None
            if data:
                _, role, st["id"], st["session"], peer, seq, ack, kind, payload = data.decode().split("|", 8)
                assert role == "W"
                if kind == "E" and int(seq) > st["seen"]:
                    if not dropped:         # it has to come again
                        dropped = True
                        continue
                    st["seen"] = int(seq)
                    st["events"].append(payload)
                if kind == "S":
                    st["states"].append(payload.split("|"))
                if event and int(ack) == st["seq"]:
                    event = None
                say("E", event, st["seq"]) if event else say("S", st["state"])
            if not event and until():
                return
        raise AssertionError(f"the headset never got what it expected; it has {st}")

    run(lambda: "[Vision] connected" in w.text())
    w.screen("VISION", "ret")
    w.key("s")
    run(lambda: False if st["events"] or st["states"] else time.sleep(0.5) or True)
    w.shot("vision_code")

    st["state"] = "V|1|60|Home|Photos"
    run(lambda: "[Vision] paired" in w.text() and any(e.startswith("SYNC|") for e in st["events"]))
    assert not any(e.startswith("KEY") for e in st["events"]), "a press from before pairing got through"
    w.shot("vision")
    for key, name in (("s", "NEXT"), ("w", "PREV"), ("ret", "PINCH"), ("a", "LEFT"), ("j", "DOWN"), ("b", "HOME"), ("equal", "MORE")):
        w.key(key)
        run(lambda: st["events"][-1] == f"KEY|{name}")
    w.send("HELLO|a|b")
    run(lambda: st["events"][-1].startswith("MSG|") and st["events"][-1].endswith("|HELLO|a|b"))
    assert w.text().rstrip().split("screen=")[-1].startswith("VISION"), "a message took the remote away"
    n = st["events"][-1].split("|")[1]
    run(lambda: f"GONE|{n}" in st["events"], f"CLEAR|{n}")
    run(lambda: st["states"][-1][7] == "1", "WORKOUT")
    run(lambda: st["states"][-1][7] == "2", "WORKOUT")
    run(lambda: st["states"][-1][11] == "1", "FIND|1")
    w.shot("found")
    w.key("ret")
    run(lambda: st["states"][-1][11] == "0")
    w.key("x")
    w.wait("[Vision] off")
    s.close()
    w.key("x")
    w.screen("GRID", "spc")


def main_test(tmp):
    w = Watch(tmp)
    try:
        assert "DHCP bound IP: 10.0.2.15" in w.text()

        # Clock comes from the RTC (23:58:50) and advances by itself.
        clock = (60, 125, 340, 190)
        a = w.shot("face_boot")
        time.sleep(11)
        b = w.shot("face_next_minute")
        crop = lambda p: [p[(y * W + clock[0]) * 3:(y * W + clock[2]) * 3] for y in range(clock[1], clock[3])]
        assert crop(a) != crop(b), "clock did not advance"

        # Phone sync, then an empty and a populated health state.
        w.send("@TIME|1798716360|-480")   # 2026-12-31 11:26 UTC, i.e. 03:26 local
        w.wait("[clock] set by phone")
        w.send("@HR|72")
        w.shot("face_synced")
        w.send("@ACT|300|30|3")

        w.screen("GRID", "spc")
        assert count(w.shot("grid"), WHITE) > 500
        w.open(0, "HEART")
        a, b = w.shot("heart_a"), w.shot("heart_b")
        assert a != b, "trace is not moving"
        w.back(0)

        # Rings: move 50% (right half only), exercise 100%.
        w.open(6, "ACTIVITY")
        px = w.shot("activity")
        right = count(px, RED, (198, 60, 325, 310))
        left = count(px, RED, (70, 60, 196, 310))
        assert right > 7000 and left < 50, (left, right)
        w.screen("NETWORK", "spc")
        w.shot("network")
        w.screen("FACE", "spc")
        w.screen("GRID", "spc")
        w.key(*["w"] * 6)

        # Stopwatch agrees with this computer's clock.
        w.open(4, "STOPWATCH")
        w.key("ret")
        time.sleep(1.5)
        w.key("w")
        w.wait("Lap recorded")
        w.key("ret")
        w.wait("[Stopwatch] Paused")
        w.shot("stopwatch")
        w.back(4)

        # Workout pauses, resumes and saves.
        w.open(1, "WORKOUT")
        w.key("ret")
        time.sleep(1)
        w.shot("workout")
        w.screen("ACTIVITY", "s")
        assert "[Workout] saved minutes=0" in w.text()
        for n in ("NETWORK", "FACE", "GRID"):
            w.screen(n, "spc")
        w.key("w")

        # A one-minute timer rings on time, over another screen.
        w.open(5, "TIMER")
        w.key(*["s"] * 4)
        w.shot("timer_set")
        w.key("ret")
        t0 = time.time()

        # Notifications: newest first; Enter clears the selected one.
        for i in range(3):
            w.send(f"N{i}|body {i}")
        w.key("s")                       # N2, [N1], N0
        w.shot("notifications")
        w.key("ret")
        w.wait("[Messages] cleared: N1")
        w.key("ret")
        w.wait("[Messages] cleared: N0")
        w.send("Long|The quick brown fox jumps over the lazy dog, then keeps going well past "
               "the edge of the card so that it has to be cut")
        w.send(b"\x1b[2J|JQZ jqz 100% (ok) \xe2\x9c\x93 it's #1!")
        w.shot("notification_text")
        assert "\x1b" not in w.text()
        for i in range(12):              # more than the drawer holds
            w.send(f"F{i}|x")
        w.key("w")
        w.key("ret")
        w.wait("[Messages] cleared: F4")

        # Nonsense is ignored, not fatal.
        for junk in (b"\x00", b"|", b"@HR|999", b"@TIME||", b"\xff" * 1400, b"@ACT|" + b"9" * 300):
            w.send(junk)

        w.wait("[Timer] time's up", timeout=70)
        took = time.time() - t0
        assert 59 < took < 63, took
        w.shot("timer_ringing")
        w.key("spc")
        w.wait("[Timer] dismissed")

        # Settings
        w.screen("GRID", "spc")
        w.key("s", "s", "s")             # crown was on TIMER
        tv_remote_test(w)
        w.key("s")
        vision_test(w)
        w.key("w", "w")
        w.screen("SETTINGS", "ret")
        w.key("s", "ret", "s", "ret", "s", "ret", "ret")
        w.shot("settings")
        w.key("s", "ret")
        w.wait("Shutting down")
        assert w.proc.wait(10) == 0      # PSCI really powered the machine off
    finally:
        w.close()


def no_hardware_test(tmp):
    """No network card, then no devices at all: still boots and still runs."""
    w = Watch(tmp, net=False)
    try:
        w.screen("GRID", "spc")
        w.open(2, "NETWORK")
        w.key("ret")
        w.wait("no network device")
        w.key("q")
        assert w.proc.wait(10) == 0
    finally:
        w.close()
    w = Watch(tmp, bare=True)
    w.close()


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--shots")
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        if a.shots:
            pathlib.Path(a.shots).mkdir(parents=True, exist_ok=True)
        no_hardware_test(tmp)
        main_test(a.shots or tmp)
    print("boot tests passed")

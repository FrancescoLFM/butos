#!/usr/bin/env python3
"""Tests the USB drivers on every controller QEMU can emulate (make test-usb).

Each case boots its own copy of the image with a controller, a keyboard, a
mouse and a tablet. From here, through QMP, keys are pressed, the mouse is
moved and devices are plugged in and out, while in the guest evtest prints the
events on the serial port.

usage: ROOT_LBA=<n> test_usb.py [case...]     (ROOT_LBA from layout.mk)
Logs in build/usb/<case>.log.
"""
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "usb")
SWAPS = 8

# name: (machine options, controllers, hubs by port, ports of keyboard, mouse and tablet, properties of the devices)
NO_PS2 = ["-machine", "pc,i8042=off"]
CASES = {
    "uhci": ([], ["piix3-usb-uhci,id=u"], ["2"], ("1", "2.1", "2.4"), ""),
    "ohci": ([], ["pci-ohci,id=u,num-ports=4"], ["2", "2.3"], ("2.1", "2.3.2", "1"), ""),
    "ehci": ([], ["usb-ehci,id=u"], [], ("1", "2", "3"), ""),
    # What is not high speed goes to the companions
    "ich9": ([], ["ich9-usb-ehci1,id=u,addr=1d.7,multifunction=on",
                  "ich9-usb-uhci1,masterbus=u.0,firstport=0,addr=1d.0,multifunction=on",
                  "ich9-usb-uhci2,masterbus=u.0,firstport=2,addr=1d.1,multifunction=on",
                  "ich9-usb-uhci3,masterbus=u.0,firstport=4,addr=1d.2,multifunction=on"],
             ["3"], ("1", "3.1", "5"), ",usb_version=1"),
    "ich9-high": ([], ["ich9-usb-ehci1,id=u,addr=1d.7,multifunction=on",
                       "ich9-usb-uhci1,masterbus=u.0,firstport=0,addr=1d.0,multifunction=on"],
                  [], ("1", "2", None), ""),
    "xhci": (NO_PS2, ["qemu-xhci,id=u"], ["2", "2.3"], ("2.1", "2.3.2", "1"), ""),
    "xhci-full": ([], ["qemu-xhci,id=u"], [], ("1", "2", "3"), ",usb_version=1"),
    "nec-xhci": ([], ["nec-usb-xhci,id=u"], ["1"], ("1.1", "2", "1.2"), ""),
    "two": (NO_PS2, ["piix3-usb-uhci,id=other", "qemu-xhci,id=u"], [], ("1", "2", "3"), ""),
}

RC = """\
sleep 2
stty -echo
cat /proc/usb
evtest &
sleep 1
grep KernelHeap /proc/meminfo
echo READY
read line
echo "line: $line"
read line
grep KernelHeap /proc/meminfo
cat /proc/usb
echo END
sleep 1
poweroff
"""


class Failed(Exception):
    pass


class Machine:
    def __init__(self, name, tmp):
        machine, controllers, hubs, ports, props = CASES[name]
        self.ports, self.props = ports, props
        self.log = os.path.join(OUT, name + ".log")
        self.at = 0
        img, rc, qmp = (os.path.join(tmp, name + s) for s in (".img", ".rc", ".q"))
        lba = os.environ["ROOT_LBA"]
        with open(rc, "w") as f:
            f.write(RC)
        # The disk up to the root filesystem, and a new one with that rc
        with open(os.path.join(ROOT, "qemu", "vhdd.img"), "rb") as disk, open(img, "wb") as f:
            f.write(disk.read(int(lba) * 512))
        subprocess.run([sys.executable, os.path.join(ROOT, "scripts", "mkext2.py"), "-t",
                        os.path.join(ROOT, "scripts", "perms.table"), img, lba,
                        os.path.join(ROOT, "build", "sysroot"), rc + "=/etc/rc"], check=True)
        open(self.log, "w").close()
        args = ["qemu-system-x86_64", *machine, "-cpu", "qemu64,+rdrand", "-display", "none", "-vga", "std",
                "-m", "256M", "-no-reboot", "-serial", "file:" + self.log, "-nic", "none",
                "-device", "isa-debug-exit,iobase=0xf4,iosize=0x04", "-device", "piix3-ide,id=ide",
                "-drive", "id=disk,format=raw,if=none,file=" + img, "-device", "ide-hd,drive=disk,bus=ide.0",
                "-qmp", "unix:%s,server=on,wait=on" % qmp]
        for c in controllers:
            args += ["-device", c]
        for port in hubs:
            args += ["-device", "usb-hub,bus=u.0,port=" + port]
        for kind, port in zip(("kbd", "mouse", "tablet"), ports):
            if port:
                args += ["-device", "usb-%s,id=%s,bus=u.0,port=%s%s" % (kind, kind, port, props)]
        self.process = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        self.qmp = socket.socket(socket.AF_UNIX)
        for _ in range(100):
            try:
                self.qmp.connect(qmp)
                break
            except OSError:
                if self.process.poll() is not None:
                    raise Failed("QEMU: " + self.process.stderr.read().decode())
                time.sleep(0.1)
        self.replies = self.qmp.makefile()
        self.replies.readline()
        self.command("qmp_capabilities")

    def command(self, name, **args):
        self.qmp.sendall(json.dumps({"execute": name, "arguments": args}).encode() + b"\n")
        while True:
            reply = json.loads(self.replies.readline())
            if "error" in reply:
                raise Failed("%s: %s" % (name, reply["error"]["desc"]))
            if "return" in reply:
                return

    def text(self):
        with open(self.log, "rb") as f:
            return f.read().decode("latin-1").replace("\r", "")

    def expect(self, pattern, timeout=20):
        """Waits for a line, after the one of the last call"""
        end = time.time() + timeout
        while time.time() < end:
            m = re.compile("^(?:%s)$" % pattern, re.M).search(self.text(), self.at)
            if m:
                self.at = m.end()
                return m
            if self.process.poll() is not None and not re.compile(pattern).search(self.text(), self.at):
                raise Failed("the machine went off before: " + pattern)
            time.sleep(0.05)
        raise Failed("not seen: " + pattern)

    def expect_all(self, *patterns):
        """Lines in any order: the kernel and evtest don't wait for each other"""
        start, last = self.at, 0
        for p in patterns:
            self.at = start
            self.expect(p)
            last = max(last, self.at)
        self.at = last

    def events(self, *events):
        self.command("input-send-event", events=list(events))

    def key(self, name, down):
        self.events({"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": name}}})

    def type(self, *names):
        for name in names:
            self.key(name, True)
            time.sleep(0.03)
            self.key(name, False)
            time.sleep(0.03)

    def rel(self, x, y):
        self.events({"type": "rel", "data": {"axis": "x", "value": x}}, {"type": "rel", "data": {"axis": "y", "value": y}})

    def close(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.wait()


def heap(m):
    return int(m.expect(r"KernelHeap: +(\d+) kB").group(1))


def run(name, tmp):
    m = Machine(name, tmp)
    try:
        for kind, port in zip(("Keyboard", "Mouse", "Tablet"), m.ports):
            # The hub of QEMU is of USB 1
            full = name in ("uhci", "ohci", "ich9") or m.props or "." in (port or "")
            if port:
                m.expect(r"usb\d: QEMU USB %s, %s speed" % (kind, "full" if full else "high"))
                m.at = 0
        for port in sorted(p for p in m.ports if p):
            m.expect(r"\d-[0-9.]+\t(?:full|high)\t0627:0001\thid\tQEMU USB \w+")
        before = heap(m)
        m.expect("READY", 30)

        # Keys, in both forms
        m.key("a", True)
        m.expect("keyboard: key 30 1")
        m.key("a", False)
        m.expect("keyboard: key 30 0")
        m.key("shift", True)
        m.key("b", True)
        m.expect("keyboard: key 42 1")
        m.expect("keyboard: key 48 1")
        m.expect("keyboard: key 48 2")
        m.expect("keyboard: key 48 2")
        m.key("b", False)
        m.key("shift", False)
        m.expect("keyboard: key 48 0")
        m.expect("keyboard: key 42 0")
        m.type("ret")
        if not re.fullmatch("aBB+", m.expect("line: (.*)").group(1)):
            raise Failed("wrong characters on the console")

        # Mouse
        m.rel(5, -3)
        m.expect("mouse: rel 0 5")
        m.expect("mouse: rel 1 -3")
        for button, code in (("left", 272), ("right", 273), ("middle", 274)):
            for down in (True, False):
                m.events({"type": "btn", "data": {"down": down, "button": button}})
                m.expect("mouse: key %d %d" % (code, down))
        m.events({"type": "btn", "data": {"down": True, "button": "wheel-up"}})
        m.events({"type": "btn", "data": {"down": False, "button": "wheel-up"}})
        m.expect("mouse: rel 8 1")
        # Many packets one after the other: nothing gets lost
        for _ in range(50):
            m.rel(1, 0)
            time.sleep(0.02)
        total, end = 0, time.time() + 10
        while total < 50 and time.time() < end:
            total += int(m.expect(r"mouse: rel 0 (\d+)").group(1))
        if total != 50:
            raise Failed("the mouse moved by %d instead of 50" % total)

        # Tablet: from 0 to 0x7FFF for it, to 0xFFFF for whoever reads all the pointers
        if m.ports[2]:
            m.events({"type": "abs", "data": {"axis": "x", "value": 0x4000}},
                     {"type": "abs", "data": {"axis": "y", "value": 0x7FFF}})
            x = int(m.expect(r"mouse: abs 0 (\d+)").group(1))
            y = int(m.expect(r"mouse: abs 1 (\d+)").group(1))
            if abs(x - 0x8000) > 2 or y != 0xFFFF:
                raise Failed("the tablet is at %d, %d" % (x, y))

        # Plugged out while a key is down, which has to come up, and in again
        for i in range(SWAPS):
            m.key("c", True)
            m.expect("keyboard: key 46 1")
            m.command("device_del", id="kbd")
            m.expect_all("keyboard: key 46 0", r"usb\d: QEMU USB Keyboard unplugged")
            m.command("device_add", driver="usb-kbd", id="kbd", bus="u.0", port=m.ports[0],
                      **({"usb_version": 1} if m.props else {}))
            m.expect(r"input: event\d+: QEMU USB Keyboard keyboard")
            time.sleep(0.1)
            m.key("c", False)
        # A hub goes away with what is on it
        if "." in m.ports[1]:
            m.command("device_del", id="mouse")
            m.expect(r"usb\d: QEMU USB Mouse unplugged")
        m.type("d", "ret")
        after = heap(m)
        m.expect("END")
        m.process.wait(30)
        # Lines of evtest and the like take some
        if after > before + 64:
            raise Failed("the kernel heap went from %d to %d KB" % (before, after))
        if re.search("panic|controller error|has stopped|got no answer|doesn't work", m.text()):
            raise Failed("the kernel complains")
    finally:
        m.close()


def main():
    names = sys.argv[1:] or list(CASES)
    failed = []
    os.makedirs(OUT, exist_ok=True)

    def one(name):
        try:
            run(name, tmp)
            print("PASS usb/" + name, flush=True)
        except (Failed, OSError, ValueError, subprocess.SubprocessError) as e:
            print("FAIL usb/%s: %s" % (name, e), flush=True)
            failed.append(name)

    with tempfile.TemporaryDirectory(prefix="butos-usb.") as tmp:
        threads = [threading.Thread(target=one, args=(n,)) for n in names]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

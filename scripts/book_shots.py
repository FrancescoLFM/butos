#!/usr/bin/env python3
"""Takes the screenshots of the book, book/public/img/*.png.

usage: ROOT_LBA=<n> book_shots.py [shot...]          (ROOT_LBA from layout.mk; default: all of them)
       ROOT_LBA=<n> book_shots.py --run FILE         runs a shell script in butos, prints what it says

It starts QEMU on an image of its own, made of build/sysroot like that of
"make": qemu/vhdd.img isn't touched, so a machine that is running isn't either.
The machine is driven through QMP, like in test_usb.py. Those of the desktop
need "make xfce", and that of the browser the network.
"""
import json
import os
import re
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IMG = os.path.join(ROOT, "book", "public", "img")
KEYS = {" ": "spc", "\n": "ret", "-": "minus", "/": "slash", ".": "dot", ",": "comma", ";": "semicolon",
        "=": "equal", "'": "apostrophe"}
SHIFTED = {"&": "7", ">": "dot", "_": "minus", ":": "semicolon", '"': "apostrophe", "|": "backslash", "~": "grave_accent"}

HELLO = """\
#include <stdio.h>
#include <sys/utsname.h>

/* Says where it is running */
int main(int argc, char **argv)
{
    struct utsname u;

    uname(&u);
    printf("Hello from %s on %s!\\n", u.sysname, u.machine);
    for (int i = 1; i < argc; i++)
        printf("argument %d: %s\\n", i, argv[i]);

    return 0;
}
"""


class Machine:
    def __init__(self, tmp, rc_local=""):
        img, local, hello, qmp = (os.path.join(tmp, n) for n in ("disk.img", "rc.local", "hello.c", "qmp"))
        self.log = os.path.join(tmp, "serial.log")
        lba = int(os.environ["ROOT_LBA"])
        # What comes before the root filesystem: boot loader and kernel
        with open(os.path.join(ROOT, "bin", "boot.bin"), "rb") as f:
            boot = f.read()
        with open(img, "wb") as f:
            f.write(boot.ljust(lba * 512, b"\0")[:lba * 512])
        with open(local, "w") as f:
            f.write("loadkeys us\n" + rc_local)
        with open(hello, "w") as f:
            f.write(HELLO)
        subprocess.run([sys.executable, os.path.join(ROOT, "scripts", "mkext2.py"), "-t",
                        os.path.join(ROOT, "scripts", "perms.table"), img, str(lba),
                        os.path.join(ROOT, "build", "sysroot"), local + "=/etc/rc.local", hello + "=/root/hello.c"],
                       check=True, stdout=subprocess.DEVNULL)
        self.process = subprocess.Popen(
            ["qemu-system-x86_64", "-cpu", "qemu64,+rdrand", "-display", "none", "-vga", "std", "-m", "1G",
             "-global", "VGA.xres=1024", "-global", "VGA.yres=768",
             "-no-reboot", "-serial", "file:" + self.log, "-netdev", "user,id=n0", "-device", "e1000,netdev=n0",
             "-device", "piix3-ide,id=ide", "-drive", "id=disk,format=raw,if=none,file=" + img,
             "-device", "ide-hd,drive=disk,bus=ide.0", "-device", "qemu-xhci", "-device", "usb-tablet",
             "-qmp", "unix:%s,server=on,wait=on" % qmp], stdout=subprocess.DEVNULL)
        self.qmp = socket.socket(socket.AF_UNIX)
        for _ in range(100):
            try:
                self.qmp.connect(qmp)
                break
            except OSError:
                time.sleep(0.1)
        self.replies = self.qmp.makefile()
        self.replies.readline()
        self.command("qmp_capabilities")

    def command(self, name, **args):
        self.qmp.sendall(json.dumps({"execute": name, "arguments": args}).encode() + b"\n")
        while True:
            reply = json.loads(self.replies.readline())
            if "error" in reply:
                sys.exit("%s: %s" % (name, reply["error"]["desc"]))
            if "return" in reply:
                return

    def text(self):
        with open(self.log, "rb") as f:
            return f.read().decode("utf-8", "replace").replace("\r", "")

    def expect(self, pattern, timeout=60):
        end = time.time() + timeout
        while not re.search(pattern, self.text()):
            if time.time() > end or self.process.poll() is not None:
                sys.exit("not seen: %s\n%s" % (pattern, self.text()[-3000:]))
            time.sleep(0.1)

    def events(self, *events):
        self.command("input-send-event", events=list(events))

    def key(self, *names):
        """Keys pressed together"""
        for down in (True, False):
            for n in names if down else reversed(names):
                self.events({"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": n}}})
            time.sleep(0.02)

    def type(self, text):
        for c in text:
            if c.isupper():
                self.key("shift", c.lower())
            elif c in SHIFTED:
                self.key("shift", SHIFTED[c])
            else:
                self.key(KEYS.get(c, c))

    def pointer(self, x, y):
        self.events(*({"type": "abs", "data": {"axis": a, "value": v * 32767 // size}}
                      for a, v, size in (("x", x, 1024), ("y", y, 768))))
        time.sleep(0.1)

    def click(self, x, y, button="left", times=1):
        self.pointer(x, y)
        for _ in range(times):
            for down in (True, False):
                self.events({"type": "btn", "data": {"down": down, "button": button}})
                time.sleep(0.05)

    def shot(self, name):
        path = os.path.join(IMG, name + ".png")
        self.command("screendump", filename=path, format="png")
        print("%s: %d KiB" % (os.path.relpath(path, ROOT), os.path.getsize(path) // 1024))

    def login(self):
        self.expect("login: ")
        time.sleep(1)
        self.type("root\n")
        self.expect("help")
        time.sleep(1)

    def close(self):
        if self.process.poll() is None:
            self.process.kill()
        self.process.wait()


def console(m):
    m.login()
    m.type("ls /\nps\nfree\n")
    time.sleep(2)
    m.shot("login")
    m.type("clear\n")
    for command in ("cat hello.c", "cc -o hello hello.c", "./hello one two"):
        m.type(command + "\n")
        time.sleep(1)
    m.shot("compile")
    m.type("texted hello.c\n")
    time.sleep(2)
    m.shot("texted")


def twm(m):
    m.login()
    m.type("startx\n")
    time.sleep(15)
    m.shot("twm")


def desktop(m, command, wait):
    """Starts Xfce and one program, from the window that Alt+F2 opens"""
    m.login()
    m.type("startxfce4\n")
    time.sleep(25)
    m.key("alt", "f2")
    time.sleep(4)
    m.type(command + "\n")
    time.sleep(wait)


def xfce(m):
    desktop(m, "xfce4-terminal", 6)
    m.type("uname -a\nps -e | tail -12\n")
    time.sleep(3)
    m.shot("xfce")


def thunar(m):
    desktop(m, "thunar /", 8)
    m.shot("thunar")


def mousepad(m):
    desktop(m, "mousepad /root/hello.c", 8)
    m.shot("mousepad")


def gtexted(m):
    desktop(m, "gtexted /root/hello.c", 8)
    m.key("ctrl", "t")
    time.sleep(2)
    for command in ("cc -o hello hello.c", "./hello one two"):
        m.type(command + "\n")
        time.sleep(1)
    m.shot("gtexted")


def netsurf(m):
    desktop(m, "netsurf https://example.com/", 15)
    m.shot("netsurf")


SHOTS = {f.__name__: f for f in (console, twm, xfce, thunar, mousepad, gtexted, netsurf)}


def run_script(path):
    """The output, from the serial port"""
    with open(path) as f:
        script = f.read()
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(tmp, "cat > /tmp/try.sh <<'END OF SCRIPT'\n%s\nEND OF SCRIPT\ncd /root\nsleep 3\n"
                    "sh /tmp/try.sh 2>&1\necho END OF RUN\n" % script)
        try:
            m.expect("\nEND OF RUN\n", 200)
        finally:
            print(m.text())
            m.close()


def main():
    if sys.argv[1:2] == ["--run"]:
        return run_script(sys.argv[2])
    os.makedirs(IMG, exist_ok=True)
    for name in sys.argv[1:] or SHOTS:
        with tempfile.TemporaryDirectory() as tmp:
            m = Machine(tmp)
            try:
                SHOTS[name](m)
            finally:
                m.close()


if __name__ == "__main__":
    main()

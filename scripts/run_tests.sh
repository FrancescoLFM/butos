#!/bin/sh
# Runs the butos test suite headless in QEMU.
#
# Builds qemu/test.img like qemu/vhdd.img, with build/tests/ (the built tests,
# see tests/makefile) in /test and tests/rc.test as /etc/rc. It has two partitions
# more: a FAT32 one, mounted on /fat, and hda4, a small ext2 made by mke2fs with
# another block size, for tests/fs/ext2.
# The guest prints "PASS name" / "FAIL name" lines on the serial port, ends
# with "ALL TESTS PASSED" or "TESTS FAILED" and powers off through
# isa-debug-exit. Then the partitions are checked with fsck.fat and e2fsck; the
# latter comes from "ports/port build e2fsck", which also builds mke2fs, or from
# the system, or is skipped.
#
# The guest has a network card on a QEMU user mode network. tests/net only
# talks to QEMU itself: its DHCP server, its gateway 10.0.2.2 and a TCP echo
# server, "cat" behind 10.0.2.100 port 7. (restrict=on would close the network
# to the outside, but also keep the gateway and the DNS out of DHCP.)
#
# The second boot also has a USB controller with a keyboard and a mouse behind a
# hub, which QEMU sends its input to (scripts/test_usb.py goes further), and its
# disk is on the IDE controller of the chipset, like with -hda, instead of one
# added to the machine, like in "make run".
#
# The flushes of the guest don't reach the disk of the host (cache=unsafe): on btrfs
# they take so long that tests/fs/ext2 times out, and the image is thrown away.
#
# While it runs, the QEMU monitor keeps moving the mouse and pressing Scroll
# Lock (nothing else looks at it) for tests/kernel/input.
#
# Environment: ROOT_LBA (from layout.mk, required), TIMEOUT (seconds, 300),
# BOOTS (boots to run, 2: the second one checks what the first one wrote),
# VGA (video card, std: cirrus, vmware, virtio... go through the VESA driver).
set -u
# The serial log is bytes, not text (the VT test writes malformed UTF-8):
# tr and grep must not stop at an invalid sequence
LC_ALL=C
export LC_ALL

: "${ROOT_LBA:?ROOT_LBA not set (run through make test)}"
TIMEOUT=${TIMEOUT:-300}
BOOTS=${BOOTS:-2}
VGA=${VGA:-std}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMG=$ROOT/qemu/test.img
LOG=$ROOT/build/test.log
PATH=$PATH:$ROOT/ports/build/host/bin:/opt/homebrew/opt/e2fsprogs/sbin:/usr/local/opt/e2fsprogs/sbin:/sbin:/usr/sbin

cd "$ROOT" || exit 1
mkdir -p build
rm -f "$IMG" build/part.img
mkdir -p build/tests build/empty
dd if=qemu/vhdd.img of="$IMG" bs=512 count="$ROOT_LBA" 2>/dev/null || exit 1
python3 scripts/mkext2.py -t scripts/perms.table "$IMG" "$ROOT_LBA" build/sysroot build/tests=/test \
    tests/rc.test=/etc/rc build/empty=/fat || exit 1
mkfs.fat -F 32 -s 1 -C build/part.img 65536 > /dev/null || exit 1
python3 scripts/addpart.py "$IMG" 3 0x0c build/part.img || exit 1
if command -v mke2fs > /dev/null; then
    rm -f build/part.img
    mke2fs -q -t ext2 -b 1024 -I 256 build/part.img 16384 || exit 1
    python3 scripts/addpart.py "$IMG" 4 0x83 build/part.img || exit 1
fi

# A monitor whose size is not that of any default: the kernel has to start in it
res=
[ "$VGA" = std ] && res="-global VGA.xres=1440 -global VGA.yres=900"

status=0
boot=1
: > "$LOG"

input_events() {
    while :; do
        echo 'mouse_move 5 3'
        echo 'sendkey scroll_lock'
        sleep 0.5
    done
}

while [ $boot -le "$BOOTS" ]; do
    printf '\033[93m[TEST] Avvio %d di %d\033[0m\n' "$boot" "$BOOTS"
    out=$ROOT/build/test.boot$boot.log
    : > "$out"
    usb=
    disk="-device piix3-ide,id=ide -device ide-hd,drive=disk,bus=ide.0"
    [ $boot -eq 2 ] && disk="-device ide-hd,drive=disk,bus=ide.0"
    [ $boot -eq 2 ] && usb="-device qemu-xhci,id=usb -device usb-hub,bus=usb.0,port=1
        -device usb-kbd,bus=usb.0,port=1.1 -device usb-mouse,bus=usb.0,port=1.2"
    # shellcheck disable=SC2086
    input_events 2>/dev/null | exec qemu-system-x86_64 -monitor stdio -cpu qemu64,+rdrand -display none -vga "$VGA" $res -serial "file:$out" -no-reboot \
        -device isa-debug-exit,iobase=0xf4,iosize=0x04 \
        -drive id=disk,file="$IMG",format=raw,if=none,cache=unsafe $disk -m 512M \
        -netdev "user,id=n0,guestfwd=tcp:10.0.2.100:7-cmd:cat" -device e1000,netdev=n0 $usb > /dev/null &
    qpid=$!
    elapsed=0
    while kill -0 $qpid 2>/dev/null; do
        if [ $elapsed -ge "$TIMEOUT" ]; then
            echo "TIMEOUT after ${TIMEOUT}s" >> "$out"
            kill $qpid 2>/dev/null
            break
        fi
        sleep 1
        elapsed=$((elapsed + 1))
    done
    wait $qpid 2>/dev/null
    tr -d '\r' < "$out" >> "$LOG"
    tr -d '\r' < "$out" | grep -E '^(PASS|FAIL|SKIP) ' | sed "s/^/  [boot $boot] /"
    if ! tr -d '\r' < "$out" | grep -q '^ALL TESTS PASSED'; then
        status=1
        echo "--- boot $boot: no 'ALL TESTS PASSED', last lines: ---"
        tr -d '\r' < "$out" | tail -n 30
    fi
    if [ -n "$res" ] && ! grep -q '^fb0: bochs, 1440x900,' "$out"; then
        status=1
        echo "--- boot $boot: the screen isn't that of the monitor, 1440x900 ---"
    fi
    boot=$((boot + 1))
done

# The partitions the guest wrote to must still be valid
check() {
    number=$1
    shift
    entry=$(od -An -t u4 -j $((446 + 16 * (number - 1) + 8)) -N 8 "$IMG")
    # shellcheck disable=SC2086
    set -- "$@" $entry
    [ "$4" -gt 0 ] || return 0
    dd if="$IMG" of=build/part.img bs=512 skip="$3" count="$4" conv=sparse 2>/dev/null
    if ! command -v "$1" > /dev/null; then
        echo "  [SKIP] $1 is missing, partition $number is not checked"
    elif ! "$1" "$2" build/part.img > "build/fsck$number.log" 2>&1; then
        status=1
        echo "--- $1 found errors in partition $number: ---"
        cat "build/fsck$number.log"
    fi
    rm -f build/part.img
}
check 2 e2fsck -fn
check 3 fsck.fat -n
check 4 e2fsck -fn

if [ $status -eq 0 ]; then
    printf '\033[92m[TEST] Tutti i test superati\033[0m\n'
else
    printf '\033[91m[TEST] Test falliti, log completo in build/test.log\033[0m\n'
fi
exit $status

#!/bin/sh
# Runs the butos test suite headless in QEMU.
#
# Builds qemu/test.img from qemu/vhdd.img: build/tests/ (the built tests,
# see tests/makefile) is copied to /test and tests/rc.test becomes /etc/rc.
# The guest prints "PASS name" / "FAIL name" lines on the serial port, ends
# with "ALL TESTS PASSED" or "TESTS FAILED" and powers off through
# isa-debug-exit. Then the partition is checked with fsck.fat.
#
# The guest has a network card on a QEMU user mode network. tests/net only
# talks to QEMU itself: its DHCP server, its gateway 10.0.2.2 and a TCP echo
# server, "cat" behind 10.0.2.100 port 7. (restrict=on would close the network
# to the outside, but also keep the gateway and the DNS out of DHCP.)
#
# Environment: FAT_LBA (from layout.mk, required), TIMEOUT (seconds, 300),
# BOOTS (boots to run, 2: the second one checks what the first one wrote).
set -u
# The serial log is bytes, not text (the VT test writes malformed UTF-8):
# tr and grep must not stop at an invalid sequence
LC_ALL=C
export LC_ALL

: "${FAT_LBA:?FAT_LBA not set (run through make test)}"
TIMEOUT=${TIMEOUT:-300}
BOOTS=${BOOTS:-2}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
IMG=$ROOT/qemu/test.img
LOG=$ROOT/build/test.log
OFF=$((FAT_LBA * 512))

cd "$ROOT" || exit 1
mkdir -p build
cp qemu/vhdd.img "$IMG" || exit 1
mmd -D s -i "$IMG@@$OFF" ::/test 2>/dev/null
if [ -d build/tests ]; then
    mcopy -s -o -i "$IMG@@$OFF" build/tests/* ::/test/ || exit 1
fi
mcopy -o -i "$IMG@@$OFF" tests/rc.test ::/etc/rc || exit 1

status=0
boot=1
: > "$LOG"
while [ $boot -le "$BOOTS" ]; do
    printf '\033[93m[TEST] Avvio %d di %d\033[0m\n' "$boot" "$BOOTS"
    out=$ROOT/build/test.boot$boot.log
    : > "$out"
    qemu-system-x86_64 -cpu qemu64,+rdrand -display none -serial "file:$out" -no-reboot \
        -device isa-debug-exit,iobase=0xf4,iosize=0x04 \
        -device piix3-ide,id=ide -drive id=disk,file="$IMG",format=raw,if=none \
        -device ide-hd,drive=disk,bus=ide.0 -m 512M \
        -netdev "user,id=n0,guestfwd=tcp:10.0.2.100:7-cmd:cat" -device e1000,netdev=n0 &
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
    boot=$((boot + 1))
done

# The partition the guest wrote to must still be a valid FAT32
dd if="$IMG" of=build/test_part.img bs=512 skip="$FAT_LBA" 2>/dev/null
if ! fsck.fat -n build/test_part.img > build/fsck.log 2>&1; then
    status=1
    echo "--- fsck.fat found errors: ---"
    cat build/fsck.log
fi

if [ $status -eq 0 ]; then
    printf '\033[92m[TEST] Tutti i test superati\033[0m\n'
else
    printf '\033[91m[TEST] Test falliti, log completo in build/test.log\033[0m\n'
fi
exit $status

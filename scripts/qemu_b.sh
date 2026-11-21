#!/bin/bash
# SPDX-License-Identifier: Apache-2.0
# Node B: a second QEMU instance of the QNX 8.0 quick-start image, on the same bridge as node A.
# Runtime folder ~/qnx800/images/qemu-b/qemu (an unpacked copy of the quick-start tarball, own disk).
# No image rebuild and no host sudo: the setuid qemu-bridge-helper attaches it to virbr0.
#   scripts/qemu_b.sh start   boot in tmux session qnxqemu-b
#   scripts/qemu_b.sh stop    stop the VM
#   scripts/qemu_b.sh ip      print B's DHCP address (looked up by MAC in the libvirt lease file)
set -eu
DIR=${QEMU_B_DIR:-$HOME/qnx800/images/qemu-b/qemu}
MAC=52:54:00:cf:bf:ee            # A uses ...:ed; the tarball default would collide with A
SESSION=qnxqemu-b
LEASES=/var/lib/libvirt/dnsmasq/virbr0.status

case "${1:-}" in
start)
    if tmux has-session -t "$SESSION" 2>/dev/null; then
        echo "node B already running (tmux session $SESSION)"; exit 0
    fi
    [ -f "$DIR/output/disk-qemu.vmdk" ] || { echo "no image in $DIR (unpack the quick-start tarball there)"; exit 1; }
    tmux new -s "$SESSION" -d "cd '$DIR' && qemu-system-x86_64 -smp 2 --enable-kvm --cpu host -m 2G \
        -drive file=output/disk-qemu.vmdk,if=ide,id=drv0 \
        -netdev bridge,br=virbr0,id=net0 -device virtio-net-pci,netdev=net0,mac=$MAC \
        -pidfile output/qemu.pid -nographic -serial mon:stdio -vga none \
        -kernel output/ifs.bin \
        -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0"
    echo "node B starting in tmux session $SESSION (console: tmux attach -t $SESSION, exit with Ctrl-a x)"
    ;;
stop)
    if [ -f "$DIR/output/qemu.pid" ] && kill "$(cat "$DIR/output/qemu.pid")" 2>/dev/null; then
        echo "node B stopped"
    else
        echo "node B not running"
    fi
    ;;
ip)
    python3 -I -c 'import json,sys
leases=json.load(open(sys.argv[1]))
ips=[l["ip-address"] for l in leases if l.get("mac-address")==sys.argv[2]]
print(ips[-1]) if ips else sys.exit("no DHCP lease for "+sys.argv[2]+" yet (is node B booted?)")' "$LEASES" "$MAC"
    ;;
*)
    echo "usage: $0 start|stop|ip"; exit 2 ;;
esac

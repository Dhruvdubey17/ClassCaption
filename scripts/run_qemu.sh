#!/usr/bin/env bash
# Boots the Buildroot image on QEMU's virt board: Cortex-A53, 2 cores, 2 GB, plain emulation (TCG).
#   scripts/run_qemu.sh <output-dir>         log in as root; guest port 8080 is forwarded
#   scripts/run_qemu.sh <output-dir> smoke   caption a test file and call status over the control
#                                            socket on the board, then exit 0 only if both worked
set -euo pipefail

output="$1"
mode="${2:-}"
images="$output/images"
append="rootwait root=/dev/vda console=ttyAMA0"
args=(-M virt -cpu cortex-a53 -smp 2 -m 2048 -nographic
      -kernel "$images/Image"
      -drive "file=$images/rootfs.ext4,if=none,format=raw,id=hd0" -device virtio-blk-device,drive=hd0
      -netdev user,id=eth0,hostfwd=tcp::8080-:8080 -device virtio-net-device,netdev=eth0)
# Buildroot builds its own QEMU next to the image.
qemu="$output/host/bin/qemu-system-aarch64"

if [[ "$mode" != "smoke" ]]; then
    exec "$qemu" "${args[@]}" -append "$append"
fi

# -snapshot keeps the image unchanged by the test run.
log="$output/smoke-test.log"
timeout 3600 "$qemu" "${args[@]}" -snapshot -append "$append classcaption.smoketest" \
    < /dev/null | tee "$log"
grep -q "SMOKE TEST PASSED" "$log"

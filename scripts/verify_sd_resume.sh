#!/bin/sh
# One manual CV184X STR cycle followed by uncached, read-only SD I/O.
# Run after the normal board boot, with aov_demo stopped.
aov_sd_device=/dev/mmcblk0
aov_sd_log=/tmp/aov_sd_resume_dmesg.txt
aov_sd_marker='SD resume uses standard power/CMD0 timing'

if pidof aov_demo >/dev/null 2>&1; then
    echo 'Stop aov_demo before running this manual STR test.' >&2
    exit 1
fi
if [ ! -b "$aov_sd_device" ] || [ ! -w /sys/power/state ]; then
    echo 'SD block device or writable /sys/power/state is missing.' >&2
    exit 1
fi
if ! command -v devmem >/dev/null 2>&1; then
    echo 'devmem is required for the validated WDT wakeup sequence.' >&2
    exit 1
fi
if [ ! -r /proc/device-tree/cv-sd@4310000/compatible ] ||
    ! tr '\000' '\n' </proc/device-tree/cv-sd@4310000/compatible |
        grep -qx 'cvitek,cv184x-sd'; then
    echo 'This script requires the CV184X SD controller and board wakeup setup.' >&2
    exit 1
fi

uname -a
echo 'Syncing SD; configuring the application WDT sequence; sleeping once.'
sync || exit 1
# Let the short console message drain before programming the wakeup timer.
sleep 1

# Keep identical to src/aov_platform.c and the working ipcamera_aov sample.
devmem 0x050260bc 32 0x40 || exit 1
devmem 0x050260d0 32 0x3 || exit 1
devmem 0x050260e4 32 0x1 || exit 1
devmem 0x050250ac 32 0x2 || exit 1
devmem 0x05025038 32 0xbf || exit 1
devmem 0x05026120 32 0x3 || exit 1
devmem 0x05025034 32 0xffffffff || exit 1
devmem 0x05026130 32 0xbf || exit 1
devmem 0x0502d01c 32 0x4000 || exit 1
devmem 0x0502d000 32 0xff || exit 1

printf 'mem\n' >/sys/power/state || exit 1

# Resume may be lazy until the first SD request. Clear page cache first;
# the board's BusyBox dd does not support iflag=direct.
aov_sd_read_failed=0
if ! sync || ! printf '1\n' >/proc/sys/vm/drop_caches; then
    echo 'Could not prepare an uncached SD read.' >&2
    aov_sd_read_failed=1
elif ! dd if="$aov_sd_device" of=/dev/null bs=4096 count=1; then
    aov_sd_read_failed=1
fi
dmesg >"$aov_sd_log" || exit 1
echo "Saved kernel log: $aov_sd_log"
grep -E 'mmc0|SD resume|SD not ready' "$aov_sd_log"

if grep -qF "$aov_sd_marker" "$aov_sd_log"; then
    echo 'Observed the patched SD resume branch.'
else
    echo 'Resume marker was not observed; keep the saved log for inspection.' >&2
    exit 1
fi
if [ "$aov_sd_read_failed" -ne 0 ]; then
    echo 'SD read verification failed; inspect the command error and saved kernel log.' >&2
    exit 1
fi
echo 'SD read completed successfully.'

#!/bin/sh
# Run after the normal board multimedia module initialization.
# Keep application output off the UART and SD card during this STR test.
if pidof aov_demo >/dev/null 2>&1; then
    echo 'aov_demo is already running; stop it before starting this test.' >&2
    exit 1
fi
cd /mnt/sd || exit 1
if [ ! -x ./aov_demo ]; then
    echo '/mnt/sd/aov_demo is missing or not executable.' >&2
    exit 1
fi
./aov_demo >/tmp/aov_demo.log 2>&1 &
aov_debug_pid=$!
printf '%s\n' "$aov_debug_pid" >/tmp/aov_demo.pid
echo "Started aov_demo pid=$aov_debug_pid; application log: /tmp/aov_demo.log"
echo 'Observe the log over SSH; do not tail -f it onto the serial console.'

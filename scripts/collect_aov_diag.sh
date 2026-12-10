#!/bin/sh
# Capture process stacks and interrupts without writing the report to SD/UART.
aov_diag_file=/tmp/aov_diag.txt
{
    date
    uptime
    uname -a
    echo '=== Application binary ==='
    md5sum /mnt/sd/aov_demo
    echo '=== Processes ==='
    ps
    for aov_diag_pid in $(pidof aov_demo); do
        echo "=== aov_demo pid=$aov_diag_pid output descriptors ==="
        ls -l "/proc/$aov_diag_pid/exe"
        ls -l "/proc/$aov_diag_pid/fd/1" "/proc/$aov_diag_pid/fd/2"
        for aov_diag_task in /proc/"$aov_diag_pid"/task/*; do
            echo "=== $aov_diag_task ==="
            cat "$aov_diag_task/comm" "$aov_diag_task/status"
            echo '--- wchan ---'
            cat "$aov_diag_task/wchan"
            echo
            echo '--- syscall ---'
            cat "$aov_diag_task/syscall"
            echo '--- stack ---'
            cat "$aov_diag_task/stack"
        done
    done
    echo '=== Interrupts ==='
    cat /proc/interrupts
    echo '=== Serial driver ==='
    cat /proc/tty/driver/serial
    echo '=== SD runtime PM ==='
    for aov_diag_card in /sys/class/mmc_host/mmc0/mmc0:*; do
        [ -d "$aov_diag_card" ] || continue
        for aov_diag_attr in type name power/runtime_status power/control; do
            [ -r "$aov_diag_card/$aov_diag_attr" ] || continue
            echo "--- $aov_diag_card/$aov_diag_attr ---"
            cat "$aov_diag_card/$aov_diag_attr"
        done
    done
    if [ -r /sys/kernel/debug/mmc0/ios ]; then
        echo '=== SD host ios ==='
        cat /sys/kernel/debug/mmc0/ios
    fi
    echo '=== Media state ==='
    for aov_diag_module in vi vpss venc vb; do
        [ -r "/proc/soph/$aov_diag_module" ] || continue
        echo "--- /proc/soph/$aov_diag_module ---"
        cat "/proc/soph/$aov_diag_module"
    done
    echo '=== Application log tail ==='
    tail -n 160 /tmp/aov_demo.log
    echo '=== Kernel log tail ==='
    dmesg | tail -n 160
} >"$aov_diag_file" 2>&1
echo "Saved diagnostic report: $aov_diag_file"

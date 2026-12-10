#!/bin/sh
# CV184X: one STR cycle, PWR_BUTTON1 falling edge + WDT fallback.
# Run after normal board boot, with aov_demo stopped; do not source this file.
set -u

aov_button_baseline=0
aov_button_timeout=16
while [ "$#" -gt 0 ]; do
    case "$1" in
        --baseline) aov_button_baseline=1; shift ;;
        --timeout)
            [ "$#" -ge 2 ] || { echo 'Missing --timeout value.' >&2; exit 1; }
            aov_button_timeout=$2; shift 2 ;;
        --help|-h)
            echo 'Usage: sh verify_button_wakeup.sh [--baseline] [--timeout 8|16|32]'
            echo 'Default: short press PWR_BUTTON1 after STR; WDT fallback about 16s.'
            echo '--baseline: use the same configuration, but do not press the button.'
            exit 0 ;;
        *) echo "Unknown argument: $1" >&2; exit 1 ;;
    esac
done
case "$aov_button_timeout" in
    8) aov_button_torr=0x33 ;;
    16) aov_button_torr=0x44 ;;
    32) aov_button_torr=0x55 ;;
    *) echo '--timeout must be 8, 16 or 32.' >&2; exit 1 ;;
esac

for aov_button_cmd in devmem pidof tr grep sync sleep dmesg awk cat; do
    command -v "$aov_button_cmd" >/dev/null 2>&1 || {
        echo "Required command missing: $aov_button_cmd" >&2; exit 1;
    }
done
if pidof aov_demo >/dev/null 2>&1; then
    echo 'Stop aov_demo before running this isolated STR test.' >&2; exit 1
fi
if [ ! -w /sys/power/state ] || [ ! -r /proc/device-tree/model ] ||
   ! tr '\000' '\n' </proc/device-tree/model | grep -q 'CV184X'; then
    echo 'This script requires the CV184X board and writable /sys/power/state.' >&2
    exit 1
fi

aov_button_log=/tmp/button_wakeup_$$.txt
aov_button_dmesg=/tmp/button_wakeup_$$.dmesg.txt
aov_button_wdt_owned=0
: >"$aov_button_log" || exit 1

read32()
{
    aov_button_value=$(devmem "$1" 32) || return 1
    case "$aov_button_value" in
        0x*) aov_button_hex=${aov_button_value#0x} ;;
        0X*) aov_button_hex=${aov_button_value#0X} ;;
        *) echo "Invalid devmem result at $1: $aov_button_value" >&2; return 1 ;;
    esac
    case "$aov_button_hex" in
        ''|*[!0123456789abcdefABCDEF]*) return 1 ;;
    esac
    [ "${#aov_button_hex}" -le 8 ] || return 1
    printf '%s\n' "$aov_button_value"
}
write32()
{
    printf 'write %s = 0x%08x\n' "$1" "$2" >>"$aov_button_log"
    devmem "$1" 32 "$2"
}
fail()
{
    echo "ERROR: $* (log: $aov_button_log)" >&2
    exit 1
}
stop_test_wdt()
{
    [ "$aov_button_wdt_owned" -eq 1 ] || return 0
    # WDT enable is sticky until reset. Gate only clk_wdt after this one-shot
    # test, leaving the other RTC clocks untouched. Next run re-enables it.
    aov_button_clock=$(read32 0x05025034) || return 1
    write32 0x05025034 "$((aov_button_clock & ~0x04000000))" || return 1
    devmem 0x0502d014 32 >/dev/null || return 1
    aov_button_wdt_owned=0
}
trap 'stop_test_wdt || echo "Could not stop test WDT; reboot before leaving the board unattended." >&2' 0
trap 'exit 1' 1 2 15

printf 'mode=%s timeout_setting=%ss\n' "$aov_button_baseline" "$aov_button_timeout" >>"$aov_button_log"
for aov_button_reg in 0x050260f8 0x050260bc 0x03001098 0x05027084 0x0502606c 0x0502d004; do
    aov_button_old=$(read32 "$aov_button_reg") || fail "Cannot read $aov_button_reg"
    printf 'before %s = %s\n' "$aov_button_reg" "$aov_button_old" >>"$aov_button_log"
done

# Preserve the ST_OFF power-up mask; select only BUTTON1 + REQ_WAKEUP for STR.
aov_button_mask=$(read32 0x050260bc) || fail 'Cannot read wakeup mask'
write32 0x05027084 1 || fail 'Cannot unlock BUTTON1 pinmux'
write32 0x03001098 0 || fail 'Cannot select PWR_BUTTON1'
write32 0x05027084 0 || fail 'Cannot latch BUTTON1 pinmux'
aov_button_db=$(read32 0x0502606c) || fail 'Cannot read debounce mode'
write32 0x0502606c "$((aov_button_db & ~2))" || fail 'Cannot select falling edge'
write32 0x050260bc "$(((aov_button_mask & ~0x7f) | 0x50))" || fail 'Cannot enable both wake paths'
write32 0x050260d0 0x3 || fail 'RTC setup failed'
write32 0x050260e4 0x1 || fail 'RTC setup failed'
write32 0x050250ac 0x2 || fail 'RTC setup failed'
write32 0x05025038 0xbf || fail 'WDT routing failed'
write32 0x05026120 0x3 || fail 'RTC request setup failed'
write32 0x05026130 0xbf || fail 'RTC request setup failed'
sync || fail 'sync failed'

echo "PWR_BUTTON1: release first; falling-edge mode. WDT fallback approximately ${aov_button_timeout}s."
echo "Result log: $aov_button_log"
if [ "$aov_button_baseline" -eq 1 ]; then
    echo 'Entering STR once. Do NOT press the button; wait for the WDT baseline.'
else
    echo 'Entering STR once. After the console goes quiet, SHORT PRESS PWR_BUTTON1.'
fi
sleep 1 # Drain the prompt before arming WDT; no UART output until resume.

# The working SDK sequence uses TOC=0x4000 and custom initial/reload periods.
# TORR=0x44 multiplies the existing roughly 1s interval by 16 on the STR clock.
aov_button_wdt_owned=1
write32 0x05025034 0xffffffff || fail 'Cannot enable RTC clocks'
write32 0x0502d004 "$aov_button_torr" || fail 'Cannot set WDT range'
write32 0x0502d01c 0x4000 || fail 'Cannot set WDT count'
devmem 0x0502d014 32 >/dev/null || fail 'Cannot clear old WDT interrupt'
write32 0x0502d000 0xff || fail 'Cannot enable WDT'
write32 0x0502d00c 0x76 || fail 'Cannot restart WDT'
read -r aov_button_start aov_button_unused </proc/uptime || fail 'Cannot read uptime'
printf 'mem\n' >/sys/power/state || fail 'STR failed'

# Capture before clearing WDT interrupt or printing/collecting dmesg.
aov_button_reason=$(read32 0x050260f8) || fail 'Cannot read RTC latch'
aov_button_pending=$(read32 0x05025094) || fail 'Cannot read wake interrupt status'
aov_button_wdt=$(read32 0x0502d010) || fail 'Cannot read WDT status'
aov_button_after_mask=$(read32 0x050260bc) || fail 'Cannot read resumed mask'
read -r aov_button_end aov_button_unused </proc/uptime || fail 'Cannot read uptime'
stop_test_wdt || fail 'Cannot stop test WDT clock'
printf 'after reason=%s wkint=%s wdt_status=%s wake_mask=%s\n' \
    "$aov_button_reason" "$aov_button_pending" "$aov_button_wdt" "$aov_button_after_mask" >>"$aov_button_log"
awk -v begin="$aov_button_start" -v end="$aov_button_end" \
    'BEGIN { printf "STR call elapsed=%.3fs (includes sleep)\n", end-begin }' >>"$aov_button_log"
dmesg >"$aov_button_dmesg" || fail 'Cannot save kernel log'

aov_button_state=$((aov_button_reason & 15))
aov_button_pressed=$(((aov_button_reason & 0x00080000) == 0))
aov_button_request=$(((aov_button_reason & 0x40000000) != 0))
aov_button_timer=$(((aov_button_pending & 0x40) != 0 || (aov_button_wdt & 1) != 0))
aov_button_result=UNKNOWN
aov_button_rc=2
if [ "$aov_button_state" -eq 9 ] && [ "$((aov_button_after_mask & 0x7f))" -eq 80 ]; then
    if [ "$aov_button_pressed" -eq 1 ] && [ "$aov_button_request" -eq 0 ]; then
        aov_button_result=BUTTON
        [ "$aov_button_baseline" -eq 1 ] || aov_button_rc=0
    elif [ "$aov_button_pressed" -eq 1 ] && [ "$aov_button_request" -eq 1 ]; then
        aov_button_result=BUTTON+REQ_WAKEUP
    elif [ "$aov_button_request" -eq 1 ] && [ "$aov_button_timer" -eq 1 ]; then
        aov_button_result=TIMER_WDT
        [ "$aov_button_baseline" -eq 0 ] || aov_button_rc=0
    elif [ "$aov_button_request" -eq 1 ]; then
        aov_button_result=REQ_WAKEUP_WDT_NOT_CONFIRMED
    fi
fi
printf 'source=%s state=%s button_snapshot=%s req_wakeup=%s wdt_evidence=%s\n' \
    "$aov_button_result" "$aov_button_state" "$aov_button_pressed" "$aov_button_request" "$aov_button_timer" >>"$aov_button_log"
cat "$aov_button_log"
echo "Kernel log: $aov_button_dmesg"
case "$aov_button_result:$aov_button_baseline" in
    BUTTON:0) echo 'PASS: RTC latched BUTTON1 with no REQ_WAKEUP; button STR wakeup observed.' ;;
    TIMER_WDT:1) echo 'PASS: WDT baseline observed. Run again without --baseline and short press the button.' ;;
    BUTTON+REQ_WAKEUP:*) echo 'INCONCLUSIVE: both inputs were latched. Repeat and press earlier to isolate the button.' ;;
    TIMER_WDT:0) echo 'INCONCLUSIVE: WDT woke the board; button wakeup was not demonstrated.' ;;
    *) echo 'INCONCLUSIVE: inspect the raw values and kernel log; no isolated expected wakeup was demonstrated.' ;;
esac
echo 'Test WDT clock is now gated; another test or aov_demo setup re-enables it.'
exit "$aov_button_rc"

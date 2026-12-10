#!/bin/sh
# Board startup for AOV demo. Default profile is cv184-cv2003.
# For CV190x + SC2331: AOV_SENSOR_PROFILE=cv190-sc2331 sh ./run_aov_demo.sh
# Run with: sh ./run_aov_demo.sh ["YYYY-MM-DD HH:MM:SS"]
# Multimedia/TPU modules and the SD mount are provided by the matching BSP.
set -e

if [ "$#" -gt 1 ]; then
    echo 'Usage: sh run_aov_demo.sh ["YYYY-MM-DD HH:MM:SS"]' >&2
    exit 1
fi

AOV_SENSOR_PROFILE="${AOV_SENSOR_PROFILE:-cv184-cv2003}"
case "$AOV_SENSOR_PROFILE" in
    cv184|cv2003)
        AOV_SENSOR_PROFILE=cv184-cv2003
        ;;
    cv190|sc2331)
        AOV_SENSOR_PROFILE=cv190-sc2331
        ;;
    cv184-cv2003|cv190-sc2331)
        ;;
    *)
        echo "Unsupported AOV_SENSOR_PROFILE=$AOV_SENSOR_PROFILE" >&2
        echo 'Use cv184-cv2003 or cv190-sc2331.' >&2
        exit 1
        ;;
esac
export AOV_SENSOR_PROFILE

cd /mnt/sd
if pidof aov_demo >/dev/null 2>&1; then
    echo 'aov_demo is already running; stop it before resetting the sensor.' >&2
    exit 1
fi
# Required resources per profile; PQ is optional on cv190 (no tuned SC2331 bin yet).
case "$AOV_SENSOR_PROFILE" in
    cv190-sc2331)
        AOV_REQUIRED_RESOURCES="aov_demo yolov8n_det_monitor_person_256_448_INT8_cv190x.cvimodel"
        if [ ! -s aov_cv190_sc2331.bin ]; then
            echo 'Note: /mnt/sd/aov_cv190_sc2331.bin absent; app continues with ISP driver defaults.'
        fi
        ;;
    *)
        AOV_REQUIRED_RESOURCES="aov_demo aov_v1.1.bin yolov8n_det_monitor_person_256_448_INT8_cv184x.bmodel"
        ;;
esac
for aov_resource in $AOV_REQUIRED_RESOURCES; do
    if [ ! -s "$aov_resource" ]; then
        echo "Missing or empty /mnt/sd/$aov_resource" >&2
        exit 1
    fi
done
if [ ! -x ./aov_demo ]; then
    echo 'Run chmod +x /mnt/sd/aov_demo before starting.' >&2
    exit 1
fi

case "$AOV_SENSOR_PROFILE" in
    cv184-cv2003)
        # CV184 board prep: IIC2 SCL/SDA and CAM_MCLK1 pinmux.
        # Sensor RST is already XGPIOC[13] by default; only toggle GPIO429.
        devmem 0x030011B4 32 4
        devmem 0x030011B0 32 4
        devmem 0x030011B8 32 4

        # This board's external sensor reset GPIO; its Linux number is BSP-specific.
        if [ ! -d /sys/class/gpio/gpio429 ]; then
            echo 429 > /sys/class/gpio/export
        fi
        echo out > /sys/class/gpio/gpio429/direction
        echo 0 > /sys/class/gpio/gpio429/value
        sleep 1
        echo 1 > /sys/class/gpio/gpio429/value
        ;;
    cv190-sc2331)
        # CV190x board prep (validated bring-up sequence for this board):
        # CAM_MCLK0, sensor reset pad and IIC0 (profile uses bus 0).
        devmem 0x030010ac 32 4   # USB_VBUS_DET -> CAM_MCLK0
        devmem 0x03001094 32 3   # SD1_D1       -> PWR_GPIO_15 (sensor reset)
        devmem 0x0300104c 32 4   # IIC0_SCL     -> IIC0_SCL
        devmem 0x03001050 32 4   # IIC0_SDA     -> IIC0_SDA

        # Sensor external reset via gpio463; its Linux number is BSP-specific.
        if [ ! -d /sys/class/gpio/gpio463 ]; then
            echo 463 > /sys/class/gpio/export
        fi
        echo out > /sys/class/gpio/gpio463/direction
        echo 0 > /sys/class/gpio/gpio463/value
        echo 1 > /sys/class/gpio/gpio463/value
        ;;
esac

# Set the wall clock and save it to RTC only when a time was explicitly given.
if [ "$#" -eq 1 ]; then
    date -s "$1"
    hwclock -w
fi
date

# Application logs: quiet/error/warn/info/debug/trace. Default keeps periodic
# AOV statistics; use AOV_LOG_LEVEL=debug for every LOW cycle step.
export AOV_LOG_LEVEL="${AOV_LOG_LEVEL:-info}"

# Foreground output for first bring-up; Ctrl+C lets the application close MP4s.
exec ./aov_demo

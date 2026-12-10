# 板端资源与启动

本文默认对应 `cv1842cp_wevb_0015a_spinor`、CV2003 和当前 `aov_demo`，以配套 SDK 运行环境为前提。启动入口为 [scripts/run_aov_demo.sh](../scripts/run_aov_demo.sh)，负责本板的 sensor 准备、可选校时和应用启动。CV190x + SC2331 可通过 `AOV_SENSOR_PROFILE=cv190-sc2331` 选择应用内 sensor 参数；OSDC 画框差异暂未单独适配。

## 运行资源

`make install` 在 `ipcamera/install/` 提供以下文件，复制到板端 `/mnt/sd/`。模型和 PQ 源文件已随本工程收录在 `resources/`，补充编译库在 `prebuilt/`。

| 文件 | 来源或作用 |
| --- | --- |
| `aov_demo` | 当前应用构建产物 |
| `aov_v1.1.bin` | 工程内 `resources/isp/aov_v1.1.bin`，启动导入 ISP0 |
| `yolov8n_det_monitor_person_256_448_INT8_cv184x.bmodel` | 工程内 `resources/ai_model/` 下的检测模型 |
| `run_aov_demo.sh` | 当前板型的 sensor 准备与应用启动入口 |
| `GO_FONT_LICENSE.txt` | 内嵌字体的许可文本 |
| `run_aov_debug.sh`、`collect_aov_diag.sh`、`verify_button_wakeup.sh` | 可选诊断工具，使用方法见 [脚本说明](../scripts/README.md) |
| `SHA256SUMS` | 上述八个文件的校验清单，每次安装重新生成 |

模型来源可通过 Make 参数 `AOV_MODEL_SRC=/path/to/model.bmodel` 指定；安装文件名保持与当前应用配置一致。更换模型需要验证输入、接口和识别效果。模型/PQ 的当前大小与 hash 见 [依赖说明](DEPENDENCIES.md)。

在开发机 SDK 顶层检查安装文件：

```sh
(cd ipcamera/install && sha256sum -c SHA256SUMS)
```

板端支持 `sha256sum` 时，可在 `/mnt/sd` 同样执行 `sha256sum -c SHA256SUMS`，核对复制结果。默认静态 AI 构建仍依赖匹配 rootfs 的 musl、C++ 和 GCC 运行库；SDK/固件的版本及许可材料随配套交付另行提供，`install/` 是应用运行资源集合。

## Sensor 板级准备

默认 `AOV_SENSOR_PROFILE=cv184-cv2003`。板级准备收敛为 3 条 pinmux（均 32 位写）加 GPIO429 低电平 1 秒后拉高的外部 reset 时序。

| 命令 | SDK pinmux 定义对应功能 |
| --- | --- |
| `devmem 0x030011B4 32 4` | `PAD_MIPI_TXP1` 切到 `IIC2_SCL` |
| `devmem 0x030011B0 32 4` | `PAD_MIPI_TXM1` 切到 `IIC2_SDA` |
| `devmem 0x030011B8 32 4` | `PAD_MIPI_TXM0` 切到 `CAM_MCLK1` |
| GPIO429：输出 0、等待 1 秒、输出 1 | 本板 sensor 外部 reset |

定义核对自 SDK 的 `linux_5.10/drivers/pinctrl/cvitek/cv184x_reg_fmux_gpio.h`、`cv184x_pinlist_swconfig.h`。当前应用配置使用 MCLK1。RST 脚 `PAD_MIPI_TXP0` 默认即 `XGPIOC[13]` 功能，无需额外 pinmux，脚本只做 GPIO429 的拉低/拉高。GPIO429 的 Linux 编号取决于配套 BSP，其他板型应核对原理图、pinmux 和 GPIO 映射后适配。

CV190x + SC2331 切换应用内 sensor ini 参数，来自 `cv1900b_sc2331.ini` 的 `[sensor_config0]`：`sns_type=SMS_SC2331_1L_MIPI_2M_30FPS_10BIT`、bus 0、I2C 地址 `0x30`、MIPI dev 0、lane `{0,1,-1,-1,-1}`、PN swap `{1,1,0,0,0}`、MCLK0。启动方式：

```sh
cd /mnt/sd
AOV_SENSOR_PROFILE=cv190-sc2331 sh ./run_aov_demo.sh
```

该 profile 的板级准备（2026-11-05 按当前 190 板实测配置收录，定义核对自
`linux_5.10/drivers/pinctrl/cvitek/cv190x_reg_fmux_gpio.h`、`cv190x_pinlist_swconfig.h`）：

| 命令 | PAD 与功能 |
| --- | --- |
| `devmem 0x030010ac 32 4` | `USB_VBUS_DET` 切到 `CAM_MCLK0` |
| `devmem 0x03001094 32 3` | `SD1_D1` 切到 `PWR_GPIO_15`（sensor 外部 reset 脚，Linux gpio463） |
| `devmem 0x0300104c 32 4` | `IIC0_SCL` 切到 `IIC0_SCL`（profile I2C bus 0） |
| `devmem 0x03001050 32 4` | `IIC0_SDA` 切到 `IIC0_SDA` |
| GPIO463：输出 0 后输出 1 | sensor 外部 reset（无额外延时，按板端验证过的序列） |

gpio463 的 Linux 编号取决于配套 BSP；其他 190 板型应核对原理图、pinmux 和 GPIO 映射后适配。该 profile 不涉及 cv184 的 GPIO429/MCLK1 序列。

CV190X 构建（`AOV_PLATFORM=cv190x`，RISC-V64 静态 ELF）的运行资源与 184 不同：模型为 `yolov8n_det_monitor_person_256_448_INT8_cv190x.cvimodel`（脚本在该 profile 下检查此文件），不安装 `aov_v1.1.bin`。该 profile 的 ISP PQ 为可选项：`/mnt/sd/aov_cv190_sc2331.bin` 存在即启动加载，缺失或加载失败仅告警并继续使用 ISP 驱动默认参数（SC2331 暂无 AOV 调优 bin，画质未调优属预期）。构建与部署步骤见 [项目 README](../README.md#cv190x-构建与运行)。

这些操作属于 camera 的板级启动准备。脚本每次启动执行一次，AOV 每轮 STR 不调用该脚本，启动时的 `sleep 1` 不计入普通 LOW 唤醒轮。应用内部的 MIPI/sensor SDK reset 流程见 `src/aov_sensor.c`，不能据此认定已覆盖本板的 GPIO429 外部 reset。

GPIO 已 export 时直接复用；准备命令失败则不启动应用。脚本先检查已有 `aov_demo` 和必要文件，避免运行中重置 sensor。

原脚本的 `mkdir stream` 已移除；当前录像目录由应用管理，默认 `/mnt/sd/aov_record/`，没有使用 `stream/`。

## 系统时间与 RTC

`date -s` 设置系统日历时间，`hwclock -w` 将系统时间写入硬件 RTC。OSD 日期与索引的 `wall_ms` 使用系统时间；录像播放间隔使用包含 STR 时间的 `CLOCK_BOOTTIME`。周期唤醒由应用配置 WDT 与对应唤醒路径，不需要把日历日期设成固定的 2020 年。

脚本默认保留已有时间。需要校时时，在启动前提供正确的本地时间；以下占位符必须替换为真实时间：

```sh
cd /mnt/sd
sh ./run_aov_demo.sh 'YYYY-MM-DD HH:MM:SS'
```

提供参数时，脚本执行 `date -s` 和 `hwclock -w`；不提供参数时只打印当前时间。系统时间是否在开机时从 RTC 恢复、RTC 掉电保持和 STR 计时补偿由 BSP 决定，需要随配套固件核对。校时命令的时区应与板端环境保持一致。

## 启动与停止

在板端执行：

```sh
cd /mnt/sd
chmod +x ./aov_demo
sh ./run_aov_demo.sh
```

使用 `sh` 执行脚本；末尾 `exec` 在该子 shell 中启动应用。默认前台打印日志，Ctrl+C 正常退出并收尾 MP4；需要后台运行时，在上述 `sh` 命令末尾加 `&`，停止用 `kill -TERM <应用PID>`。脚本本身不重启板子、不自动加载模块，也不把日志持续写到 SD。

启动后应见 `ISP PQ loaded`、`RTSP: disabled`、`AOV Demo Started`，并按 [项目 README](../README.md#4-确认运行结果) 验证 LOW/HIGH 和录像。

2026-10-30：资源安装和校验清单已通过主机验证；session_341 按新脚本前台启动，LOW/TIMER、默认保留已有时间、Ctrl+C 退出及 28 帧补写收尾通过。带参数校时/写 RTC 没有在此次执行。

第一步已完成。session_316 提供人形触发 HIGH、无人回 LOW、模式变化补写及 SIGTERM 退出证据，session_341 补齐新入口启动、LOW/TIMER、默认时间行为和前台 Ctrl+C。用户确认 PQ 加载正常。具体证据与范围见 [第一步验证记录](../validation/2026-10-30-release-step1/README.md)。

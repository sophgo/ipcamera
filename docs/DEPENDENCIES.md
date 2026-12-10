# 编译、运行与开发依赖

核对日期：2026-10-30；应用逻辑源码 `25de0a78`，模型/PQ及补充预编译库已随工程提供，安装目标包含启动脚本和校验清单。按交付约定，编译可以依赖配套 CV184X SDK 的 source 环境、工具链和库。当前 Makefile 没有联网下载步骤，需要预先准备 SDK 构建产物。

## 编译依赖

| 组件 | Makefile 使用的位置 | 用途 |
| --- | --- | --- |
| ARM GNU musl 工具链 | SDK 环境的 `CROSS_COMPILE_MUSL_ARM` 和 PATH | ARM32 hard-float C/C++ 编译和 strip；当前 GCC 11.3.0 |
| MPI | `cvi_mpi/include/`、`cvi_mpi/include/isp/`、`cvi_mpi/lib/` | VI/ISP、VPSS、VENC、RGN、VB/SYS、sensor、PQ |
| TDL | `tdl_sdk/install/CV184X/include/`、`lib/libtdl_core-static.a` | 人形检测 API 与推理流程 |
| Sophon | `libsophon/install/libsophon-0.4.9/lib/` | `libbmrt.a`、`libbmlib.a`、`libbmodel.a` |
| TDL 构建依赖 | `tdl_sdk/build/CV184X/_deps/` | OpenCV、zlib、kaldi-native-fbank、kissfft 和图像库 |
| JPEG Turbo | 工程内 `prebuilt/jpegturbo/musl_arm32_lib/` | AI 库的图像依赖 |
| FFmpeg | 工程内 `prebuilt/ffmpeg/include/`、`musl_arm32_lib/` | fMP4 封装及配套静态依赖库 |
| RTSP / live555 | 默认构建不使用 | 当前功能关闭，默认 Makefile 已去除头文件及链接依赖 |
| PQ / 模型资源 | 工程内 `resources/isp/`、`resources/ai_model/` | `make install` 复制到应用安装目录，默认无需外部资源路径 |

SDK 的 MPI/TDL/Sophon/OpenCV/zlib 库继续使用配套 SDK 产物。AI 模型、PQ 和 FFmpeg/JPEG 补充库已包含在本工程，客户默认构建和安装无需 `ipcamera_aov` 或 SDK 顶层的额外 PQ 文件。交付说明应标明具体版本、资源位置与构建前提；客户的另一版 SDK 即使目录相同，也仍需核对 ABI 和 STR 行为兼容。

SDK 编译流程由用户确认：编译前先应用 [build](../patch/build/README.md) 与 [fsbl](../patch/fsbl/README.md) 补丁；`linux_5.10` 与 `osdrv` 的旧补丁已归档到 `patch/history/`，当前 SDK 不需要再打。在 SDK 顶层 `source build/envsetup_soc.sh`，`defconfig` 选择对应板卡，`menuconfig` 启用 `Suspend to RAM and standby`（`CONFIG_SUSPEND=y`），保存后执行 `clean_all`、`build_all`。完整命令见 [README](../README.md#2-编译)。当前 SDK 在 `cvi_setup_env()` 中导出 `CROSS_COMPILE_MUSL_ARM=arm-none-linux-musleabihf-` 并配置 PATH，应用使用该 ARM32 musl 工具链变量。

MPI、TDL、Sophon 及 `_deps` 下的 SDK 库由上述 SDK 构建流程准备。FFmpeg/JPEG 补充库随本工程提供。普通应用构建不需要 Pillow、字体文件或电脑端 FFmpeg 命令。

## 板端运行依赖

对当前 `aov_demo` 实际执行 `readelf -l -d -V`，结果为 ARM ELF32 EABI5 hard-float：

```text
INTERP: /lib/ld-musl-armhf.so.1
NEEDED: libstdc++.so.6
NEEDED: libgcc_s.so.1
NEEDED: libc.so
```

程序引用 `GLIBCXX_3.4.29`、`CXXABI_1.3.13` 等版本。当前配套 rootfs 提供 `libstdc++.so.6 -> libstdc++.so.6.0.29`、`libgcc_s.so.1` 和 musl。仅同名库文件不保证 ABI 匹配；优先使用配套 rootfs。

| 项目 | 要求 |
| --- | --- |
| 板型和 sensor | 当前 CV1842CP WEvB 0015a SPI NOR、CV2003；I²C/MIPI/时钟/按键与源码匹配 |
| BSP / 固件 | CV184X VI、VPSS、VENC、RGN、TPU、SD 驱动和匹配的 STR/RTC/WDT 支持 |
| 权限 | root，允许 `/dev/mem` MMIO 和 `/sys/power/state` STR |
| SD | `/mnt/sd` 已挂载可写，避免同一媒体链路被其他应用占用 |
| 模型 | `/mnt/sd/yolov8n_det_monitor_person_256_448_INT8_cv184x.bmodel` |
| PQ | `/mnt/sd/aov_v1.1.bin`，缺失或导入失败将停止初始化 |
| 时钟 | 板端本地系统日期决定录像时间；应用不依赖 NTP 服务 |
| 字体 | 覆盖率掩码已内嵌；无 FreeType/Pillow/字体文件运行依赖 |
| 网络 | 当前 AOV/本地录像运行不需要网络服务 |

应用的 AOV/WDT/按键控制直接 mmap `/dev/mem`。新增板端启动脚本使用 `devmem` 配置 sensor pinmux，并通过 sysfs GPIO429 执行外部 reset；这是当前板型的 camera 准备步骤。该脚本还使用 `pidof`、`sleep`、`date`，显式校时时使用 `hwclock`；详见 [板端启动](BOARD_STARTUP.md)。`dd` 等用于选用的诊断脚本。

模型/PQ 当前核对值：

| 资源 | 字节数 | SHA256 |
| --- | ---: | --- |
| `aov_v1.1.bin` | 135333 | `c81886a15165fd5ed75a7185f63aca91516e71dbddb131f693f1d236d84b4265` |
| `yolov8n_det_monitor_person_256_448_INT8_cv184x.bmodel` | 986016 | `aed400af52f9cd60c7802e1d5d5268d053d45dfbff7fe0c7d5ec2b1efaab2006` |

## 开发与诊断工具

- `tests/run_record_mux_tests.py`：电脑端 Python 3.8+、GCC、pkg-config、FFmpeg/ffprobe（含用于生成测试素材的 libx264 编码器）、FFmpeg 开发头文件与库；测试读取 SDK 的 MPI/TDL 头文件、SDK RGN 颜色解析源码及工程内 PQ 文件。
- `tests/run_sdk_canvas_tests.py`：当前 v6.3.2 SDK 画布专项；电脑端 Python 3、GCC 和 SDK 的 VPSS/RGN 源码，提取实际函数配主机 mock，不需要 FFmpeg；历史记录见 [画布补丁](../patch/history/osdrv/README.md)。
- `scripts/inspect_aov_record.py`：电脑端 Python 3、ffprobe，只读检查拷回的录像。
- `scripts/generate_aov_osd_font.py`：仅更换字体时使用开发机 Pillow 与 Go-Bold/Go-Mono；普通编译使用已生成头文件。
- `scripts/` 中其他脚本：配套板端 BusyBox 工具、root 和对应硬件接口；详见 [脚本说明](../scripts/README.md)。

## 版本与分发材料

当前 SDK 由多个独立 Git 仓库及预编译产物组成，应保存每个仓库版本、应用版本、板型配置、固件和资源校验值。只记录应用 commit 无法复现完整 BSP；本机当前存在未提交 SDK 改动，详见 [交付审查](RELEASE_REVIEW.md)。

已核对 FFmpeg `libavutil.a` 的许可标识为 `LGPL version 2.1 or later`。字体许可已保存在 [GO_FONT_LICENSE.txt](../resources/GO_FONT_LICENSE.txt)。工程内补充库的版本、校验和许可文本见 [prebuilt/](../prebuilt/README.md)。其他 SDK/TDL/Sophon/OpenCV 沿用配套 SDK 的许可与分发材料；额外源码/构建材料归档不在本轮任务范围。

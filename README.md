[中文](README.md) | [Русский](README.ru.md)

# CV184X ipcamera（AOV 分支）

本工程是 CV184X SDK 中 `ipcamera` 项目的 `aov` 分支，当前实现低功耗摄像头参考应用：无人时周期唤醒，采集、检测并记录一帧；人形或 BUTTON1 触发后进入正常帧率录像。适合客户在配套 SDK 与开发板上验证原型和参考集成。

当前验证平台：`cv1842cp_wevb_0015a_spinor`、CV2003 sensor、ARM32 hard-float musl。其他 sensor、板型或 SDK 版本需要适配。交付基线与验证范围见 [最终记录](validation/2026-10-30-release-final/README.md)，后续修正见 [检测初始化失败回归](validation/2026-10-30-detect-init/README.md)。

构建系统已支持 CV190X（CV1900B，RISC-V64 musl 全静态）：在 CV190X SDK 内 `make` 自动探测平台，产物与 `AOV_SENSOR_PROFILE=cv190-sc2331` 运行时 profile 配套，见 [CV190X 构建与运行](#cv190x-构建与运行)。CV190X 主机构建与回归已通过，板端验证待执行。

第一步已完成：工程内资源、安装清单与启动入口通过主机验证；新脚本的启动、LOW/TIMER、默认保留时间和 Ctrl+C 补写退出通过板测。后续步骤见 [分步交付状态](docs/RELEASE_REVIEW.md#分步交付状态)。

## 当前功能

| 项目 | 默认行为 |
| --- | --- |
| 主码流 / AI 输入 | 1920×1080 H.264 / 448×256 RGB planar |
| 启动 | HIGH 持续采集，300 个连续有效无人检测帧后进入 LOW |
| LOW | WDT 目标周期 1000ms，约 1fps；采集、检测、接受录像帧后 STR |
| HIGH | 30fps；人形或 BUTTON1 触发，按键释放且持续有效无人 5000ms 后回 LOW |
| 录像 | 分段 fragmented MP4，按帧率命名；40MiB 软切段，模式变化也切段 |
| LOW 写卡 | 自有 RAM 攒 30 帧后同步，编码数据与节点上限 8MiB；模式切换/正常退出补写 |
| OSD | 左上模式、右上同行日期时间、紫色人形框 |
| PQ | 启动时导入 `/mnt/sd/aov_v1.1.bin` 到 ISP0 |
| RTSP / PIR 电平事件 | 当前默认关闭 |

40MiB 在下一个 IDR 切段，可能略超限。LOW 的 FPS 后缀表示配置的采样频率，实际间隔受处理和唤醒影响。

## 快速上手

### 1. 准备 SDK 和板端环境

本工程目录就是 SDK 顶层的 `ipcamera/`，使用 `aov` 分支。默认 Makefile 将上一级作为SDK根目录，沿用SDK环境初始化、工具链和已生成的MPI、TDL、Sophon、OpenCV等头文件与库，FFmpeg/JPEG由本工程提供，详见 [依赖说明](docs/DEPENDENCIES.md)。

使用配套 SDK 的开发环境和匹配 BSP，支持 STR、WDT/RTC 唤醒及 BUTTON1；板端资源路径为 `/mnt/sd`。

运行资源已包含在本工程：

- `resources/isp/aov_v1.1.bin`：ISP PQ。
- `resources/ai_model/yolov8n_det_monitor_person_256_448_INT8_cv184x.bmodel`：检测模型。
- `prebuilt/`：当前 ARM32 musl 使用的 FFmpeg/JPEG 静态库及配套头文件。

客户只需取得本 `ipcamera` 工程与配套 SDK，无需 `ipcamera_aov`。资源来源与校验见 [resources/](resources/README.md)、[prebuilt/](prebuilt/README.md)。

`make install` 会从工程内复制这两个资源、应用、启动脚本及字体许可，并生成 `SHA256SUMS`。资源清单、sensor pinmux/reset 与 RTC 说明见 [板端启动](docs/BOARD_STARTUP.md)。

### 2. 编译

编译 SDK 前，先应用工程内的 [build](patch/build/README.md) 与 [fsbl](patch/fsbl/README.md) 补丁。随后 source 环境、选择对应板卡的 defconfig，在 menuconfig 中启用 `Suspend to RAM and standby`（`CONFIG_SUSPEND=y`），保存后执行完整构建。以下使用当前验证板卡；其他板卡替换 defconfig 名称。`linux_5.10` 与 `osdrv` 的旧补丁已归档到 `patch/history/`，当前 SDK 不需要再打。

```sh
cd /path/to/sdk
git -C build am --keep-non-patch ../ipcamera/patch/build/0001-enable-cv184x-qfn-sd-always-power-on.patch
git -C fsbl am --keep-non-patch ../ipcamera/patch/fsbl/0001-fsbl-quiet-resume-log-default.patch
source build/envsetup_soc.sh
defconfig cv1842cp_wevb_0015a_spinor
menuconfig
clean_all
build_all
```

SDK 编译完成后，在同一终端编译并安装本应用：

```sh
make -C ipcamera -j4 AI_LINK=static CROSS_COMPILE="$CROSS_COMPILE_MUSL_ARM"
make -C ipcamera install AI_LINK=static CROSS_COMPILE="$CROSS_COMPILE_MUSL_ARM"
```

本 SDK 导出 `CROSS_COMPILE_MUSL_ARM=arm-none-linux-musleabihf-` 并配置工具链 PATH；本例显式使用该变量，以匹配 ARM32 musl 业务库。其他 SDK 应使用其对应 ARM32 musl 变量。若在SDK之外做单独源码构建验证，可传入 `SDK_DIR=/path/to/sdk`；工具链可通过Make的 `CROSS_COMPILE` 参数指定。修改 SDK 路径、工具链或 `AI_LINK` 时先执行 `make -C ipcamera clean`，再重新编译。

当前可执行文件名为 `aov_demo`，安装到 `ipcamera/install/aov_demo`。工程名与分支名不要求和可执行文件名相同，本文的运行、诊断和部署命令均使用这个名称。

`AI_LINK=static` 表示 AI 等业务库静态链接。当前可执行文件仍需要板端的 `/lib/ld-musl-armhf.so.1`、`libc.so`、`libstdc++.so.6` 和 `libgcc_s.so.1`，并非完全静态 ELF。

### 3. 复制文件并运行

将 `ipcamera/install/` 中的程序、模型、PQ 和 `run_aov_demo.sh` 复制到 SD 卡 `/mnt/sd/`。完整文件清单见 [板端资源](docs/BOARD_STARTUP.md#运行资源)，诊断脚本按需复制。

板端终端执行：

```sh
cd /mnt/sd
date
chmod +x ./aov_demo
sh ./run_aov_demo.sh
```

启动脚本保留当前 CV2003 板型的 pinmux 和 GPIO429 reset 序列，包括启动时的 1 秒等待；这些操作不在每轮 STR 中重复。`date` 应为正确系统时间，OSD 显示板端本地时间。脚本默认保留已有时间，需要校时时可传入正确时间参数，详见 [板端启动](docs/BOARD_STARTUP.md#系统时间与-rtc)。首次验证前台运行，便于查看错误，按 Ctrl+C 正常退出并收尾录像。运行中的 LOW 帧可能仍在 RAM，直接断电或 `kill -9` 会丢失未提交的帧。

新启动入口已通过板端运行验收。

### 4. 确认运行结果

启动日志应出现 `ISP PQ loaded`、`RTSP: disabled` 和 `AOV Demo Started`。无人启动阶段约需 300 次有效检测，之后出现 LOW 采集与 STR 日志；每 30 个正常 LOW 录像帧可见 `LOW batch synced`。人形或 BUTTON1 触发后进入 HIGH。

录像保存在 `/mnt/sd/aov_record/session_.../`：

```text
index.jsonl
000001_30fps.mp4
000002_1fps.mp4
000003_30fps.mp4
```

正常退出后复制整个 session 到电脑。电脑安装 FFmpeg/ffprobe、Python 3 后检查索引和解码：

```sh
python3 scripts/inspect_aov_record.py /path/to/session
ffmpeg -v error -xerror -i /path/to/session/000002_1fps.mp4 -f null -
```

## CV190X 构建与运行

CV1900B（CV190X）为 RISC-V64 musl 平台，Makefile 按 SDK 产物自动探测（存在 `tdl_sdk/install/CV190X` 即选 `cv190x`，可用 `AOV_PLATFORM=` 显式覆盖）。与 CV184X 的差异由构建层处理：工具链 `riscv64-unknown-linux-musl-`（C906FD，`rv64imafdcxthead/lp64d`）、TPU 运行时为 cviruntime（cvimodel 体系，非 libsophon bmodel）、FFmpeg/JPEG 取自 SDK 的 `cvitek_tpu_sdk` 与 OpenCV 3rdparty（不再使用本工程 `prebuilt/` 的 ARM32 库）、全静态链接（板端 rootfs 只有 xthead 变体 musl loader）。

在 CV190X SDK 顶层编译（SDK 需已完成 `build_all`，提供 cvi_mpi/TDL/TPU SDK 产物）：

```sh
cd /path/to/cv190x_sdk
export PATH=$PWD/host-tools/gcc/riscv64-linux-musl-x86_64/bin:$PATH
make -C ipcamera clean
make -C ipcamera -j4 AI_LINK=static
make -C ipcamera install AI_LINK=static
```

`install/` 产物：`aov_demo`（RISC-V64 静态 ELF）、`yolov8n_det_monitor_person_256_448_INT8_cv190x.cvimodel`、启动与诊断脚本、`SHA256SUMS`。SC2331 暂无 AOV 调优 PQ，install 不含 PQ bin；应用在 cv190-sc2331 profile 下 PQ 为可选项，`/mnt/sd/aov_cv190_sc2331.bin` 存在即加载，缺失仅告警并用 ISP 驱动默认参数。

复制 `install/` 文件到板端 `/mnt/sd/` 后启动：

```sh
cd /mnt/sd
chmod +x ./aov_demo
AOV_SENSOR_PROFILE=cv190-sc2331 sh ./run_aov_demo.sh
```

该 profile 下脚本跳过 CV184 专用 pinmux/GPIO429 reset，并按当前 190 板配置 CAM_MCLK0、sensor reset 与 IIC0；sensor 参数（SC2331 1L MIPI、bus0、0x30、MCLK0）见 [板端启动](docs/BOARD_STARTUP.md)。注意：`src/aov_platform.c` 的 RTC/WDT 唤醒寄存器序列在 CV184X 上板验证，CV190X 的 RTC 基址与 OpenSBI STR 代码一致但寄存器位移需上板确认；首次 190 板测应依次验证出流、检测、录像，再验证 LOW/STR 周期唤醒。

## 项目结构与修改入口

```text
ipcamera/
├── README.md                  上手入口
├── MEMORY.md                  研发记忆与决策演变，供人工和 AI 开发参考
├── Makefile                   依赖配套 SDK 的应用构建
├── include/                   接口与默认配置
├── src/                       平台、sensor、媒体、检测、录像、OSD、状态机
├── resources/                 随源码交付的检测模型、ISP PQ、字体许可与校验值
├── prebuilt/                  ARM32 musl FFmpeg/JPEG 库（仅 CV184X 构建使用）
├── docs/                      当前框图、流程图、依赖、录像与唤醒说明
│   ├── README.md              文档导航及资料更新约定
│   ├── diagrams/              框图源码与预导出的 PNG/SVG
│   ├── design/                当前后续范围与计划
│   └── history/               旧设计、录像/唤醒和SD调试历史
├── scripts/                   录像检查、板端诊断、字体生成
├── tests/                     电脑端 C 测试与媒体验证
├── patch/                     必需 SDK 补丁及历史验证记录
├── validation/                按日期和主题归档的验证记录、日志与截图
├── research/                  按课题归档的历史研究与离线原型
├── reference/                 外部方案参考资料
└── install/                   本机生成产物，不在 Git 中
```

默认参数在 [include/aov_config.h](include/aov_config.h) 的 `aov_config_get_default()`，修改后重新编译；当前没有运行时 ini/命令行配置。sensor 接线、I²C、型号及按 profile 绑定的模型/PQ 路径在 [src/aov_sensor.c](src/aov_sensor.c)，WDT/RTC/按键寄存器在 [src/aov_platform.c](src/aov_platform.c)。

## 框图、流程与进一步阅读

- [文档导航](docs/README.md)：当前实现、后续计划与研发历史的统一入口。
- [当前项目框图与运行流程](docs/ARCHITECTURE.md)：实际 LOW/HIGH、线程职责、录像和 OSD 数据流。
- [外部依赖与资源](docs/DEPENDENCIES.md)：编译、板端运行、开发工具的区别。
- [板端资源与启动](docs/BOARD_STARTUP.md)：运行文件清单、sensor 板级准备、可选校时及启动/停止。
- [录像与 OSD 细节](docs/AOV_RECORDING.md)、[BUTTON1/WDT 细节](docs/AOV_BUTTON_WAKEUP.md)。
- [诊断工具](scripts/README.md)、[SDK 补丁](patch/README.md)。
- [最新实际录像验证](validation/2026-10-29-session_290-osd/README.md)。
- [后续范围与计划](docs/design/AOV_ROADMAP.md)、[设计及调试历史](docs/history/README.md)。

## 人工与 AI 开发的上下文入口

源码交付保留研发记忆、研究原型和验证截图，方便客户追溯方案选择、错误定位和验证依据。建议按以下顺序阅读：

1. 本 README、[当前架构](docs/ARCHITECTURE.md) 和 [依赖说明](docs/DEPENDENCIES.md)：了解当前实现与 SDK 前提。
2. [MEMORY.md](MEMORY.md)：查看开发决策、用户约束、问题定位和后续待办；保留在根目录便于人工或 AI 找到。
3. [研究目录索引](research/README.md)：按课题查阅方案比较和历史原型。
4. [验证目录索引](validation/README.md)：按日期和功能查阅日志、截图、录像分析及验证范围。

当前功能说明集中在 `docs/`，计划在 `docs/design/`，旧方案和阶段记录在 `docs/history/`。研发历史按时间累积，同一问题可能出现已被后续结论取代的方案；历史预览状态尚未实现，早期 mock 画框也可能早于透明度修复。修改代码时同步更新 README 和对应专题，规则见 [文档更新约定](docs/README.md#保持资料与代码对应)。

## 已知边界

当前定位为参考 demo。尚无循环录像、卡满回收、自动异常掉电恢复或 RTSP；卡满和录像错误会停止应用。默认 LOW 未提交窗口约 30 帧，实际时间随采样变化。人形框与编码异步，LOW 首次唤醒帧的日期在实际录像中可能滞后约 1～2 秒。没有完成唤醒活动时间、整机功耗或客户板型的量产可靠性验收。

切换到当前 v6.3.2 SDK 的板端日志曾出现 LOW→HIGH 检测框画布超时退出及 C906L 内存映射错误，见 [SDK 差异定位](validation/2026-10-30-sdk-migration/README.md)。画布源码修正记录已归档到 [history/osdrv](patch/history/osdrv/README.md)，当前 SDK 主线已包含该修正，不需要再打 osdrv patch；C906L 内存问题暂缓。原 SDK 的板端验收保留原版本范围。

当前 SDK 的 `osal_gettimeofday()` 使用 RAW 单调时钟，VENC PTS 来源随之改变；应用模式边界截断已改用 `CLOCK_MONOTONIC_RAW`，录像日期与 OSD 保持系统时间，完整主机回归与全量 ARM 构建见 [PTS 时钟修正](validation/2026-10-30-raw-pts/README.md)。板端模式往返复测需同时使用该应用与画布修正后的驱动。

初始化失败会清理已取得的媒体资源，主机故障注入与重新初始化回归已通过。板端运行、录像解码及本地回归的结果与覆盖范围见 [最终记录](validation/2026-10-30-release-final/README.md)。

检测阈值设置失败会释放模型和句柄并停止初始化，避免实际阈值与配置不符时仍运行。新增故障清理、重新初始化和主程序退出回归已通过，见 [检测初始化失败回归](validation/2026-10-30-detect-init/README.md)。默认阈值仍为 0.60。

应用使用配套 SDK 的组件及第三方库；字体许可见 [resources/GO_FONT_LICENSE.txt](resources/GO_FONT_LICENSE.txt)。交付时需保留相应 SDK 和第三方分发材料，当前应用仓库没有覆盖所有组件的独立许可汇总。

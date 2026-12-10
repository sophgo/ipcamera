# 客户交付审查

2026-10-29 初审，2026-10-30 更新。原应用基线为 `25de0a78`；当前包含资源、启动入口、文档与初始化失败清理修正。以下日期记录保留各阶段范围，当前验证见 [最终验证记录](../validation/2026-10-30-release-final/README.md)。

## 验证结果

独立 ARM 编译安装通过，模型、PQ、补充库与安装文件校验通过。启动入口及 SDK 编译说明已收录，自动部署脚本已删除。

session_290 的 9 段 1891 帧录像完整解码，模式字样和人形框可见；session_316/session_341 覆盖启动、LOW/TIMER、模式切换和退出补写。本轮主机回归覆盖 40MiB 切段、ENOSPC、初始化失败清理与重新初始化。

## 分步交付状态

下表记录实现、说明和验证结果；主机与板端测试的输入及覆盖范围见对应记录。

| 步骤 | 内容 | 当前状态 | 剩余工作 |
| --- | --- | --- | --- |
| 1 | 工程内资源、补充库、安装清单与启动入口 | 已完成；主机验证及新入口 LOW/TIMER、默认保留时间、Ctrl+C 补写退出通过 | 无 |
| 2 | 清理无关部署工具 | 已完成；删除自动部署脚本，说明统一为 SDK 编译、复制 SD 文件和板端启动 | 无 |
| 3 | 配套 SDK 编译说明 | 已完成；必需 build/fsbl 补丁与 suspend 构建步骤已补齐 | 沿用现有版本、来源及许可记录 |
| 4 | 最终交付验收 | ARM 构建、切段解码、ENOSPC 和初始化失败回归通过；板端运行与退出记录已归档 | 结果与覆盖范围见 [最终记录](../validation/2026-10-30-release-final/README.md) |

第一步的完成证据见 [第一步记录](../validation/2026-10-30-release-step1/README.md)。本表作为当前交付状态入口；下面保留具体缺口和此前审查证据。

## 交付前需要处理的具体问题

| 优先级 | 证据与影响 | 最小处理方式 |
| --- | --- | --- |
| 已补 | 模型/PQ 已直接收录到 `resources/`，FFmpeg/JPEG 补充库已收录到 `prebuilt/`；安装从本工程准备运行资源 | 客户默认构建/安装不再依赖 `ipcamera_aov` 或 SDK 顶层额外 PQ；配套 SDK/BSP 沿用现有记录 |
| 已补 | sensor pinmux/GPIO429 reset 已收录；session_341 新入口启动、LOW/TIMER、Ctrl+C 和默认保留时间通过 | 启动入口完成；配套 SDK/BSP 作为运行前提，固件版本在第三步记录 |
| 已补 | Makefile 安装提示已说明业务库静态链接、系统运行库由 BSP 提供，并使用完整资源复制和启动脚本入口 | 匹配 rootfs 的 C++/GCC/musl 仍为运行前提，见依赖说明 |
| 已补 | RTSP 当前关闭，默认 Makefile 已去除 RTSP/live555 头文件及静态库依赖 | 已验证不包含 `cvi_rtsp` 的目录可完整构建；未来接入 RTSP 再提供对应实现和依赖 |

“已补”表示对应资源或入口已补齐；本文记录参考 demo 的交付范围和实际验证结果。

文档入口缺口已在本轮整理：根目录保留README和MEMORY，录像/唤醒专题移入docs，当前计划与旧方案分别放入docs/design和docs/history；当前说明已同步最新OSD录像结论，旧状态图明确标为历史。目录索引见 [docs/README.md](README.md)。运行资源和应用启动入口已补齐，无关部署工具已移除，构建与测试结果已归档，版本、来源及许可记录保持现有内容。

初始化失败清理已修正：`main.c` 进入 pipeline 清理路径，只释放已成功创建的资源，并结束 ISP 线程。40 个 SDK 调用故障点与缺失输入的主机回归通过，每次失败后重新初始化、启动和重复清理通过；该项为主机故障注入验证，未新增硬件测试。

## 目录与交付内容

`src/` 与 `include/` 按平台、sensor、媒体、AI、OSD、录像、状态机划分。`MEMORY.md` 记录决策和问题演变，`research/` 保存历史原型，`validation/` 保存测试证据；这些内容随源码保留。

客户应用源码包保留代码、配置、文档、脚本、测试、SDK 补丁、许可材料，以及 `MEMORY.md`、`research/`、`validation/`。`MEMORY.md` 留在根目录作为上下文入口；研究按课题、验证按日期和主题分目录，并提供索引，便于人工或 AI 阅读。研发记忆、原型和截图均保留。

运行包应另行明确列出程序、模型、PQ、许可、冷启动/运行说明、版本及校验清单，并注明依赖的板型固件和系统运行库。`install/` 当前只是本机安装输出，不是经过核对的完整客户包。

## 开发工作区 SDK 基线记录

以下为开发工作区的版本与修改记录，用于追溯。当前首次编译 SDK 前应用 build/fsbl 补丁；随后 source 环境、选择板卡 defconfig、在 menuconfig 启用 suspend、执行 clean_all/build_all。其余本地修改保留来源记录。

| 仓库 | HEAD | 当前情况 |
| --- | --- | --- |
| 应用 `ipcamera` | `25de0a78` | 应用逻辑基线；当前新增文档/启动脚本，Makefile 安装资源更新 |
| `build` | `a70a64055a2a0cd22ec563a1975d358a81f4f328` | `cv184x_base.dtsi`、ARM defconfig 已修改，未在应用补丁中归档 |
| `linux_5.10` | `cd5b7003c5dab3d85a766ccac55842c5624db02b` | 历史 SD 补丁已归档到 `patch/history/`；当前 SDK 不需要再应用 |
| `cvi_mpi` | `da8ac5a098b69812f24dbd0ac667cac6e25ff2f7` | 已跟踪源码无修改 |
| `tdl_sdk` | `eb0b153d5477a01b0b9f55b0dee4f2ef5039df11` | 已跟踪源码无修改；依赖其本机构建产物 |
| `libsophon` | `79afb6186163a5c9ecafb534818fcf3ebc116085` | submodule 与 TPU kernel 库显示修改，需要明确来源 |
| `ipcamera_aov` | `a17ae0c8adee37a58d35954107f2072900a7ff95` | 仅记录原开发素材来源；所需库/模型已收录到本应用，客户无需此仓库 |
| `cvi_rtsp` | `b95616f234a99c6f1d597eb46987106d254da3f2` | 仅记录原开发基线；当前默认 Makefile 已去除其依赖 |

本机配置选中 CV1842CP、WEvB 0015a SPI NOR、`CONFIG_SUSPEND=y`、`CONFIG_ENABLE_RTT=y`；当前 DRAM/ION 配置为 256MiB/128MiB。固件、RTOS、loader、DTS 和 sensor 接线都应与客户目标保持对应，不能仅修改日志板名视作移植完成。

客户 SDK 编译说明已更新，并只读核对 SDK 命令入口、板卡 defconfig 与 `Suspend to RAM and standby` 配置项。README 已将 build/fsbl 补丁应用命令放在 SDK 构建之前；`linux_5.10` 与 `osdrv` 旧补丁只保留历史记录。此轮没有执行 clean_all/build_all，也没有修改 SDK 配置、源码或产物。

## 本次验证方式与结果

- `readelf -l -d -V`：实际 ARM32 hard-float、musl loader、三项动态运行库和 C++ ABI 要求已确认。
- 读取 Makefile 和 SDK 产物：最初审查时依赖库存在，`make -q AI_LINK=static` 返回 0；SDK 环境脚本的 ARM32 musl 前缀变量与 PATH 设置已核对。
- 从 commit 导出到独立临时源码目录，通过 `SDK_DIR` 和 SDK 工具链完成全量 ARM `make -j4 install`，退出 0、无编译/链接警告错误。验证沿用配套 SDK 可以构建，不要求独立于 SDK。日志 `/tmp/aov-release-review-8dwu9ogc/clean_source_build.log`；原工作区产物未替换。
- `nm -u` 检查 main/state/RTSP 对象：当前没有 RTSP 引用；最初审查时 Makefile 仍有 RTSP 链接输入；现已删除默认 RTSP 依赖。
- 当前应用与安装副本一致：4549108 字节，SHA256 `8a2c402ef7c5b7c7110d3c9da7d57a650060adfdee9fe4f900adcc772789d1d4`。
- 当前 PQ 与安装副本一致；模型/PQ hash 见 [依赖说明](DEPENDENCIES.md)。第一项补齐后，模型已由 `make install` 安装。
- rootfs 存在 musl loader、libgcc 和 libstdc++ 的匹配文件/软链接；没有将它们复制到运行包。
- 新增文档只描述当前功能，使用 SDK 环境变量，并明确 SDK 前提、未打包资产和时间/框延迟；相对链接、代码围栏和空白检查通过。最初仅检查 Mermaid 围栏，未验证实际显示；2026-10-30 已补充真实 Mermaid 11.16.0 解析（原 6 图均通过）及当前 5 图 SVG/PNG 导出，逐图检查文字、分支、箭头。架构文档直接嵌入 PNG，历史图保留文本源码，阅读不再依赖查看器的 Mermaid 支持。未复现用户查看器的具体报错，不能确定其根因。

README 已明确本工程是 `ipcamera` 项目的 `aov` 分支，默认 SDK 根目录为上一级；可执行文件 `aov_demo` 名称保留，符合参考 demo 定位。最初审查仅改文档和图资产。第一项补齐已新增板端启动脚本，并更新 Makefile 安装资源与校验清单；第二项按用户要求删除无关自动部署脚本，没有修改应用逻辑或 SDK。

资源、启动入口、无关工具清理及 SDK 编译说明已完成。最终 ARM 构建、媒体与故障回归结果见 [最终验证记录](../validation/2026-10-30-release-final/README.md)。

## 2026-10-30 第一项运行资源与启动入口

用户提供原 `run_aov_demo.sh`，仅包含 sensor pinmux/GPIO429 reset、固定 2020 年校时、`mkdir stream` 和后台启动。已核对 pinmux 定义，保留 5 条写入和外部 reset 时序，说明这些操作发生在启动时。新脚本默认保留时间，显式参数才校时/写 RTC，默认前台启动便于查看错误与正常退出；删除未使用的 `stream/` 创建。配套 SDK/BSP 作为运行前提，启动入口板测见下文 session_341。

`make install` 新增模型、启动入口和八项文件校验清单，README 统一从安装目录复制运行资产。原应用二进制未重编译、应用逻辑未变；仅运行安装目标、校验文件和 Shell/文档检查。未部署或提交；第二项后续按用户要求改为删除无关自动部署工具。

## 2026-10-30 按客户 SDK 范围收录资源及补充库

用户明确客户 SDK 不含 `ipcamera_aov`；之前把本开发工作区里的参考项目当作客户前提是不成立的。模型和 PQ 已逐字节收录在 `resources/ai_model/`、`resources/isp/`；当前 ARM32 musl 使用的 4 个 FFmpeg 静态库、1 个 TurboJPEG 静态库及头文件收录到 `prebuilt/`。默认 Makefile 和主机 PQ 测试使用本工程资源，默认 RTSP 库/头文件依赖已移除，应用运行逻辑未改。

独立验证目录 `/tmp/aov-local-resources-x2itmox3/sdk/` 只提供配套 SDK 的 `cvi_mpi`、`tdl_sdk`、`libsophon`；没有 `ipcamera_aov`、`cvi_rtsp` 或 SDK 顶层 PQ。从干净应用源码完整 ARM `make -j4 install` 成功，日志 `build.log`，8 项安装校验通过。验证产物 SHA256 为 `6b724810c266f7169b60d940c54bc79cdca0fe157e0e265e71b45eecf397379f`；现工作区已验证的应用未替换，仍为前述 `8a2c...`。这验证当前依赖准备完整，不替代 SDK 全量构建或板端运行验收。

资源和预编译库分别附校验清单、版本及来源记录；许可材料已收录，额外源码/构建材料归档已按用户要求移出当前任务。无需客户另外取得原参考项目才能编译。

补充检查：工程内 PQ 的既有真实文件/ISP mock 测试经 ASan/UBSan 通过（不含 LSan）；模型/PQ、125项预编译文件及8项安装文件校验通过。必需模型/PQ/静态库均可纳入 Git，文档链接和 Shell 语法通过。

## 2026-10-30 session_316 板端基本流程补证

用户粘贴日志确认初始化、无人启动进入 LOW、22 次 TIMER 恢复、两次人形触发 HIGH、一次有效无人 5006ms 回 LOW、11/13 帧模式切换补写，以及 reboot 发送 SIGTERM 后应用正常收尾退出。基本流程不再列为完全未验证，用户确认当前 PQ 参数加载正常。日志使用旧脚本（source、mkdir stream、后台启动），没有重启后再次运行，因此不覆盖新入口冷启动和前台停止；固定 2020 年时间也未验证新脚本保留/可选校时。范围与关键摘录见 [第一步记录](../validation/2026-10-30-release-step1/README.md#用户补充的-session_316-板端日志)。未收到实际录像或板端文件 hash，不推断解码、OSD、精确采样周期和安装文件一致性；本轮仅更新文档，未改应用或 SDK。

## 2026-10-30 session_341 新入口运行验收通过

用户按 `sh ./run_aov_demo.sh` 前台启动，无时间参数；日志保留原系统时间，没有旧脚本 mkdir 输出。初始化成功，连续有效无人计数达到 300 后进入 LOW，累计 27 次 STR 返回。Ctrl+C 后完成正在处理的第 28 帧，补写 28 帧/1677458 字节、关闭 1fps 文件，完成检测/pipeline/platform 清理并返回 shell。新入口启动、短程 LOW/TIMER、前台停止和默认时间行为验收通过，第一步完成。带参数校时/RTC及最终交付复现未由本片段覆盖。关键证据见 [新入口记录](../validation/2026-10-30-release-step1/README.md#session_341-新入口运行验收)。本轮仅同步文档，没有修改代码、部署或提交。

## 2026-10-30 第二项清理完成

用户明确 demo 无需自动部署工具，删除原自动部署脚本及本轮未完成的改写。README 与 Makefile 安装提示统一为使用 SDK 编译，将运行文件复制到 SD，再执行已验证的 `run_aov_demo.sh`；诊断工具按需使用。文档不再要求修复或验收自动推送、远程启动、设备选择流程。第二项完成；应用逻辑、启动脚本和已有资源未改动。

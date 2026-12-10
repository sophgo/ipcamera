# 客户交付第一步：资源与启动入口

更新：2026-10-30。应用逻辑基线 `25de0a78`，资源目录、Makefile 和启动脚本使用当前工作区变更。第一步已完成：工程准备、主机验证和新入口板测通过；session_341 确认前台启动、LOW/TIMER、默认保留时间和 Ctrl+C 补写退出。

## 已完成及证据

| 项目 | 结果与证据 |
| --- | --- |
| 模型与 PQ | 随源码收录到 `resources/ai_model/`、`resources/isp/`；[资源校验清单](../../resources/SHA256SUMS) 两项通过 |
| 补充编译库 | ARM32 musl 的 4 个 FFmpeg、1 个 TurboJPEG 静态库及配套头文件收录到 `prebuilt/`；[预编译文件清单](../../prebuilt/SHA256SUMS) 125 项通过 |
| 默认依赖 | Makefile 默认无需 `ipcamera_aov`、`cvi_rtsp` 或 SDK 顶层 PQ 文件 |
| 启动入口 | [run_aov_demo.sh](../../scripts/run_aov_demo.sh) 保留用户 sensor pinmux/reset 时序；默认保留时间、显式参数才校时，使用前台输出 |
| 新入口板测 | session_341：`sh ./run_aov_demo.sh` 前台启动，进入 LOW，累计 27 次 STR 返回；Ctrl+C 时补写 28 帧并正常退出，见下文 |
| 独立 ARM 编译 | 验证 SDK 目录仅提供 MPI、TDL、Sophon，导出干净应用源码/资源，全量 `make -j4 install` 成功，无编译或链接警告错误；[构建日志](arm_build.log) |
| 安装目录 | 程序、模型、PQ、启动/诊断脚本和许可八项校验通过；`install/` 是生成目录 |
| PQ 路径 | 既有真实文件/ISP mock 测试使用工程内 PQ，经 ASan/UBSan 通过，覆盖导入、SDK拒绝及缺失/空/短文件，不含 LSan |
| 文档与脚本 | README、启动、依赖和交付审查已同步；本地链接、围栏、Shell 语法与空白检查通过 |

独立验证产物 SHA256：`6b724810c266f7169b60d940c54bc79cdca0fe157e0e265e71b45eecf397379f`。现工作区已验证应用未替换，SHA256 仍为 `8a2c402ef7c5b7c7110d3c9da7d57a650060adfdee9fe4f900adcc772789d1d4`。主机验证不代表板端成功。

## 用户补充的 session_316 板端日志

来源：用户在对话中粘贴的串口日志，session 为 `session_316_2899567016440_0`。本节归档核对结果与关键摘录，不是原始完整串口文件；板端程序和资源的 SHA256 未提供，不能据此确认其与当前安装清单完全一致。

| 检查 | 本次证据与结论 |
| --- | --- |
| 初始化 | PQ 加载正常（用户确认）、模型初始化成功、RTSP disabled、应用启动 |
| 无人进入 LOW | 完成 300 个连续有效无人检测帧；启动 HIGH 文件正常关闭，363 帧 |
| TIMER / STR | 连续确认 TIMER cycle=1..22；LOW 的 AI、录像及资源释放返回成功，没有取图/取流失败日志 |
| 人形触发 HIGH | 两次 `persons=1`，触发 LOW→HIGH，并接受新 IDR、打开 30fps 文件 |
| 无目标返回 LOW | `no target for 5006 ms` 后 HIGH→LOW，继续 TIMER 唤醒 |
| 模式变化补写 | LOW 缓存分别以 11 帧/840881 字节、13 帧/1083494 字节同步并关闭 1fps 文件 |
| 正常停止 | reboot 发送 SIGTERM 后四个状态机线程退出、最后 30fps 文件关闭（205 帧），检测/pipeline/platform 清理，出现 `AOV Demo Exited` |
| 新启动入口 | 未覆盖：使用 `source`，出现 `mkdir stream`，应用在后台运行；与当前新脚本的 `sh`、无 mkdir、前台 exec 不符 |
| 冷启动 / 时间 / 录像画面 | 未覆盖：片段没有重启后再次启动；开头显示固定 2020 年时间；没有实际录像或板端校验结果 |

关键原文摘录：

```text
[AOV_PIPELINE] ISP PQ loaded: /mnt/sd/aov_v1.1.bin (135333 bytes, ISP0)
[AOV_STATE] startup complete: 300 valid no-target frames
[AOV_PLATFORM] >>> wakeup source: TIMER <<< cycle=22 rtc=0x40090009 wkint=0x00000040 wdt=0x00000001 mask=0x00000050
[AOV_RECORD] LOW batch synced: 11 frames, 840881 buffered bytes
[AOV_STATE] no target for 5006 ms, switching to low fps
[AOV_RECORD] LOW batch synced: 13 frames, 1083494 buffered bytes
[AOV_RECORD] closed 000005_30fps.mp4 (205 frames)
[AOV_MAIN] === AOV Demo Exited ===
```

用户确认当前 PQ 参数加载正常，按通过记录。本轮仅同步文档，不修改 PQ、应用或 SDK。

没有录像文件，不能验证框、时间戳、文件解码或播放时长。日志中的 `suspend/resume elapsed` 包含 STR 睡眠，内核时间也不能直接当作跨 STR 的实际采样间隔；本次不据此验收精确 1fps 或功耗。未达到 30 帧触发的常规批写与 40MiB 切段，仍沿用其他已有记录及后续最终验收安排。

## session_341 新入口运行验收

来源：用户粘贴的 `session_341_3935990336480_0` 串口日志。开头一段重复粘贴，按同一个 session 计数，不视作两次启动。未收到板端文件校验或完整 boot 日志。

| 检查 | 结果 |
| --- | --- |
| 新脚本启动 | 使用 `sh ./run_aov_demo.sh`，应用在前台运行；没有旧版的 `mkdir stream` 输出 |
| 默认时间行为 | 无时间参数，打印 `Sat Dec 12 13:18:52 UTC 2020`；符合保留既有系统时间、不强制重设成 12:12:12 的默认行为 |
| 初始化 | PQ/模型/pipeline 初始化成功，RTSP disabled，进入状态机 |
| 启动稳定阶段 | 连续有效无人帧计数中途归零后重新累计到 300，再进入 LOW；启动 HIGH 文件关闭，715 帧 |
| LOW/TIMER | 累计 27 次 STR 返回，已超过基础验收所需的两次；AI、录像和资源释放返回成功 |
| Ctrl+C | 前台 Ctrl+C 触发应用清理，状态机结束；已在处理的 LOW 第 28 帧完成，之后没有再次 STR |
| 退出补写 | 不足 30 帧的 28 帧/1677458 字节补写到 1fps 文件，并关闭文件（28 帧） |
| 资源清理 | 检测、pipeline、platform 退出，出现 `AOV Demo Exited`，返回 shell；第二次 Ctrl+C 未阻止收尾完成 |

关键原文摘录：

```text
[root@cvitek]/mnt/sd# sh ./run_aov_demo.sh
Sat Dec 12 13:18:52 UTC 2020
[AOV_STATE] startup complete: 300 valid no-target frames
[AOV_RECORD] closed 000001_30fps.mp4 (715 frames)
[AOV_PLATFORM] >>> wakeup source: TIMER <<< cycle=26 rtc=0x40090009 wkint=0x00000040 wdt=0x00000001 mask=0x00000050
[AOV_STATE] LOW cycle=28: persons=0, record buffered in RAM=28/30 frames
[AOV_RECORD] LOW batch synced: 28 frames, 1677458 buffered bytes
[AOV_RECORD] closed 000002_1fps.mp4 (28 frames)
[AOV_MAIN] === AOV Demo Exited ===
```

新入口的启动、默认时间行为、短程 LOW/TIMER、前台 Ctrl+C 和退出补写验收通过，不再要求重复这些基础测试。日志时间保留在 2020 年，说明没有自动校成真实当前时间；脚本默认行为就是保留系统时间，操作者需按 [启动说明](../../docs/BOARD_STARTUP.md#系统时间与-rtc) 显式校时。带参数校时、RTC 写入及开机恢复没有在本次执行，不能标为实测通过。

## 第一步验收结论

第一步资源与启动入口完成。配套 SDK 常规运行环境作为前提，文档聚焦本 demo 的资源路径、sensor 准备、可选校时及启动停止；不把 SDK 通用驱动加载、挂卡流程列为额外交付项。

PQ 加载、旧入口基本流程/SIGTERM、新入口前台启动/LOW/TIMER/Ctrl+C/补写，以及默认保留时间均已有证据。40MiB、夜间长测、卡满/失败重启属于后续最终验收；本次没有录像文件，不能新增解码、OSD、精确采样周期或功耗结论。

第二步按用户要求改为清理无关自动部署工具，已完成。当时的 SD 补丁和 SDK 编译说明已补齐；当前首次编译要求以根目录 README 和 patch/README 为准。额外第三方材料整理按用户要求取消。提交与最终验证见 [最终记录](../2026-10-30-release-final/README.md)。

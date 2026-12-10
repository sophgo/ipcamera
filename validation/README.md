# 验证资料索引

本目录随客户源码交付，按日期和主题保留验证说明、日志、截图及录像分析，供人工或 AI 查证实现与问题演变。原始大视频通常由用户附件提供或保存在临时目录，具体文件位置见各记录；本目录的截图和统计不是完整视频副本。

当前入口：[项目 README](../README.md)、[当前架构](../docs/ARCHITECTURE.md)、[研发记忆](../MEMORY.md)。

| 记录 | 用途与范围 |
| --- | --- |
| [FSBL 恢复日志静默](2026-11-02-fsbl-quiet-log/README.md) | 默认打开 `AOV_REDUCE_TIME` 并保留 T/ET 时间戳；补丁应用/反向检查通过，未编译 boot 镜像、未上板 |
| [模式边界 PTS 时钟修正](2026-10-30-raw-pts/README.md) | 当前 SDK `osal_gettimeofday()` 改用 RAW 单调时钟；边界截断改 `CLOCK_MONOTONIC_RAW`，修复前复现、专项与完整主机回归、全量 ARM 构建/安装校验通过，未上板 |
| [停组画布占用修正](2026-10-30-canvas-fix/README.md) | 当前 SDK 的 VPSS 源码修正；保留运行/排队 BUSY，主机并发与 ARM 语法/补丁检查通过，待用户编译和板测；C906L 暂缓 |
| [新旧 SDK 切换故障定位](2026-10-30-sdk-migration/README.md) | 新 SDK 人形触发 LOW→HIGH 时画布 BUSY 退出；RGN/VPSS 占用查询、C906L 设备树缺失和 PQ 告警的源码/库/镜像对照，尚未修复板测 |
| [检测初始化失败回归](2026-10-30-detect-init/README.md) | `55e5b6dc` 后的阈值设置失败修正；故障清理、重新初始化和主程序提前退出、模式边界回归及当前 SDK 全量 ARM 应用构建/安装校验 |
| [最终本地验证](2026-10-30-release-final/README.md) | 独立/工作区 ARM 构建、SD 补丁应用、40MiB 切段、ENOSPC 与初始化失败重启回归通过；同时索引已有板端运行和录像证据 |
| [客户交付第一步](2026-10-30-release-step1/README.md) | 已完成；工程资源与独立ARM构建安装、session_316模式往返/SIGTERM、session_341新入口LOW/TIMER/默认时间/Ctrl+C补写退出通过 |
| [session_290 当前 OSD 实际录像](2026-10-29-session_290-osd/README.md) | 最新板端录像：新排版、可见人形框、模式一致，9 段 1891 帧完整解码；记录 LOW 首唤醒时间延迟 |
| [OSD 同行排版](2026-10-29-osd-layout/README.md) | 真实 C 渲染器软件预览、独立时钟/三画布测试与 ARM 编译；实际录像核对见 session_290 |
| [session_355 透明框定位](2026-10-29-session_355-boxes/README.md) | 有人形触发但没有可见框的历史录像，定位 ARGB 格式与 alpha 错误并修复 |
| [检测结果与 OSD 初期验证](2026-10-29-detection-osd/README.md) | 检测快照、坐标与初期 mock 测试；早期预览遗漏透明度问题，须结合后续 session_355 修复和 session_290 实测 |
| [LOW RAM 批量录像](2026-10-29-record-batch/README.md) | 分段录像、30 帧缓存、容量、补写、错误清理与媒体回归 |
| [session_237 人形漏检分析](2026-10-29-session_237-person/README.md) | 坐姿、遮挡与触发画面对照；没有真实模型候选分数，不能据此确定最佳阈值 |
| [醒着时间预算](2026-10-29-active-budget/README.md) | 历史估算和模拟，供后续功耗专项参考，不能当作实测功耗 |
| [session_478 历史录像](2026-10-28-session_478/README.md) | 旧阶段的录像、时间和 OSD 检查 |
| [session_218 历史录像](2026-10-28-session_218/README.md) | 旧阶段的分段与模式边界检查 |

每份记录的验证结论只适用于其注明的源码、配置、板型、输入和检查范围。历史阶段的默认周期、布局及后端可能已变化，阅读时结合最新说明；主机测试、软件预览、板端录像和功耗实测分别说明，不相互替代。

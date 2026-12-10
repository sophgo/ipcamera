# AOV Demo 后续范围与计划

更新：2026-10-30，按当前源码基线 `25de0a78` 和最新板端录像整理。项目定位为供客户快速参考的AOV demo；实际状态图在[当前架构](../ARCHITECTURE.md)，原方案讨论保留在[设计历史](../history/AOV_DESIGN_NOTES.md)。本文的后续项目尚未全部实现，也不表示已启动开发。

## 已实现与验证范围

| 项目 | 当前实现 | 已有证据与边界 |
| --- | --- | --- |
| LOW / HIGH | 默认目标1秒一帧 / 30fps；启动300连续有效无人帧，事件后有效无人5秒回LOW | 多次板端模式往返；精确周期和功耗尚未测量 |
| 按键与WDT | BUTTON1真实STR唤醒；TIMER续计，HIGH停表，下次LOW重启 | 独立脚本和应用往返通过；旧5秒配置夜间片段累计9151次恢复 |
| 录像 | 按帧率命名的fMP4，40MiB软上限、模式切段，LOW30帧/8MiB批写 | 主机媒体、RAM批写、容量切分与失败路径检查通过；板端三次30帧同步有日志 |
| OSD | 左模式、右时间同行；紫色人形框；时间独立于AI | 最新session_290的9段1891帧确认排版、框、模式字样和完整解码；LOW首唤醒日期可能滞后约1～2秒 |
| PQ | 启动导入aov_v1.1.bin到ISP0一次 | 文件/导入路径主机检查通过，用户确认板端 PQ 加载正常；画质与跨STR参数保持无独立验收 |
| 资源与启动 | 工程内模型/PQ及FFmpeg/JPEG补充库、安装清单、sensor准备与可选校时入口 | 第一步完成；独立ARM编译安装及session_341新入口启动、LOW/TIMER、默认保留时间与Ctrl+C补写退出通过 |
| 文档 | SDK编译、手动部署、当前框图与流程、专题及历史入口 | 与资源路径和脚本同步；独立 ARM 构建和新入口板测已通过 |

已实现功能和配置见[项目README](../../README.md)、[录像说明](../AOV_RECORDING.md)、[唤醒说明](../AOV_BUTTON_WAKEUP.md)。各次录像、日志和主机检查的覆盖范围见[验证索引](../../validation/README.md)，旧验证不自动覆盖后续修改。

## 交付前工作

按 [分步交付状态](../RELEASE_REVIEW.md#分步交付状态) 执行，并在每一步同步说明与证据：

1. 资源和启动入口已完成，工程准备、主机验证及新入口板测通过；见 [第一步记录](../../validation/2026-10-30-release-step1/README.md)。
2. 无关自动部署工具已清理，说明统一为 SDK 编译、复制 SD 文件和板端运行；已完成。
3. SDK 编译流程已补齐：先应用必需 build/fsbl 补丁，再 source、板卡 defconfig、menuconfig 启用 suspend、clean_all/build_all。
4. session_316/session_341 板端运行和退出记录已归档；session_290 录像完整解码。本轮独立 ARM 构建、40MiB 切段、解码、ENOSPC 和初始化失败回归通过，见 [最终记录](../../validation/2026-10-30-release-final/README.md)。

## 后续专项

- **唤醒活动时间与功耗**：实测取图、AI、取流、串口、写卡、STR各阶段，再研究100ms目标。历史[预算分析](../../validation/2026-10-29-active-budget/README.md)是旧配置估算，RAM批写不等于已证实整机功耗下降。
- **SD快速恢复**：历史 SD 恢复补丁已归档到 [patch/history/linux_5.10](../../patch/history/linux_5.10/README.md)，当前 SDK 不需要再应用；常供电或跨 STR 保留卡状态的进一步功耗优化留到后续研究。
- **RTSP与预览保持**：当前编译关闭；后续实现参考ipcamera_aov。醒着时接受预览与已STR时网络唤醒是两种能力，后者还需要BSP支持；当前没有PREVIEW状态。
- **产品存储管理**：单文件/预分配文件池接入已撤回，[离线研究](../../research/record_pool/README.md)保留参考。循环回收、事件保护、掉电恢复和App时间轴未纳入当前demo实现。
- **精确帧时间与框对齐**：当前显示最近提交的系统时间和AI结果。需要进一步核对VPSS任务与编码时序，不能用录像中框的延迟直接推断模型漏检。

ISP type0的空队列接口问题已有[源码定位](../history/AOV_BUTTON_WAKEUP_HISTORY.md)，用户决定暂不修改SDK；这不是已修复或已完成量产影响评估的项目。

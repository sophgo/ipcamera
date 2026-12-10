# 研发历史索引

这里保留旧方案、阶段问题定位与验证过程。文中“当前”、旧默认值、文件名、commit、产物hash和“待验证”指当时状态；实际实现见[当前文档](../README.md)，最新证据见[验证索引](../../validation/README.md)。

| 文件 | 历史内容 | 当前对应入口 |
| --- | --- | --- |
| [AOV_RECORDING_HISTORY.md](AOV_RECORDING_HISTORY.md) | 最初fMP4、帧长度与码控、时间戳、首帧OSD问题及阶段验收 | [录像与OSD](../AOV_RECORDING.md) |
| [AOV_BUTTON_WAKEUP_HISTORY.md](AOV_BUTTON_WAKEUP_HISTORY.md) | 独立按键/WDT测试、应用接入、旧5秒夜间片段、ISP type0接口定位 | [唤醒与STR](../AOV_BUTTON_WAKEUP.md) |
| [AOV_DESIGN_NOTES.md](AOV_DESIGN_NOTES.md) | 原产品状态、预览保持、录像容器、文件池和早期实施顺序 | [当前后续范围](../design/AOV_ROADMAP.md) |
| [SD_RESUME_DEBUG.md](SD_RESUME_DEBUG.md) | 2026-10-27 SD恢复错误、正常时序补丁及1000轮阶段验证 | [历史 SD 补丁](../../patch/history/linux_5.10/README.md) |

旧记录引用的/tmp文件和开发机归档路径不保证随源码交付或仍存在。已随源码保存的报告、截图和原型可通过[validation](../../validation/README.md)与[research](../../research/README.md)查找。当前必需 SDK 补丁及历史归档见 patch/；客户 SDK 编译按当前 README 执行。

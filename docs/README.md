# 文档导航

当前说明核对于2026-10-30，应用源码基线 `25de0a78`。客户先读[项目README](../README.md)，再按问题进入下面的专题。

## 当前实现

| 文档 | 内容 | 对应实现 |
| --- | --- | --- |
| [ARCHITECTURE.md](ARCHITECTURE.md) | 媒体与控制框图（PNG/SVG）、LOW/HIGH、线程和模式边界流程 | src/aov_state.c、src/aov_pipeline.c |
| [BOARD_STARTUP.md](BOARD_STARTUP.md) | 运行资源、sensor 板级准备、可选 RTC 校时和启动入口 | scripts/run_aov_demo.sh、Makefile |
| [DEPENDENCIES.md](DEPENDENCIES.md) | SDK环境、业务库、系统运行库、模型/PQ和开发工具 | Makefile、src/main.c、src/aov_pipeline.c |
| [AOV_RECORDING.md](AOV_RECORDING.md) | 分段、帧率命名、RAM批写、播放时间、OSD与错误行为 | src/aov_record.c、src/aov_mp4_timing.c、src/aov_osd.c |
| [AOV_BUTTON_WAKEUP.md](AOV_BUTTON_WAKEUP.md) | BUTTON1、WDT、来源证据、串口等待与板端验证方法 | src/aov_platform.c、src/aov_wakeup.c、src/aov_state.c |
| [RELEASE_REVIEW.md](RELEASE_REVIEW.md) | 本次交付审查结果、已知缺口和配套SDK基线 | 当前构建、部署及BSP资源 |

## 计划、历史与证据

- [当前后续范围](design/AOV_ROADMAP.md)：区分已实现、待验证和用户暂缓项目。
- [历史目录](history/README.md)：旧方案、阶段调试、旧产物标识；按当时时点阅读。
- [研发记忆](../MEMORY.md)：用户要求、决策演变和调试上下文。
- [研究索引](../research/README.md)、[验证索引](../validation/README.md)：离线原型与实测日志/截图。
- [诊断脚本](../scripts/README.md)、[SDK 补丁](../patch/README.md)：工具用法、必需 SDK 补丁与历史验证记录。

## 保持资料与代码对应

修改默认值、LOW/HIGH行为、录像、OSD、依赖或启动方式时，同一笔改动更新README和对应当前专题；图中的状态与流程应与源码一致。图的 `.mmd` 源码和 PNG/SVG 放在 [diagrams/](diagrams/README.md)，修改图时同步更新三种文件并检查实际显示。默认参数入口是[aov_config_get_default()](../include/aov_config.h)，当前没有运行时ini或命令行配置。

交付按 [分步状态](RELEASE_REVIEW.md#分步交付状态) 推进：每一步记录完成内容、验证证据、仍需客户补充的信息，并同步根 README、对应专题及路线图。工程准备完成不能写成板端验收通过。

板端结论必须关联对应版本、配置及验证记录，主机mock结果与实际录像分别说明。历史文档保留旧默认值、失败和撤回方案，新增结论写入当前说明和MEMORY；未来规划不写入当前功能表。

# 当前项目框图与运行流程

本文描述交付基线 `55e5b6dc` 及后续检测初始化失败清理修正的实际行为。当前 RTSP 编译关闭，PIR 电平事件默认关闭，网络预览保持尚未实现。专题与历史入口见 [文档导航](README.md)。

以下直接显示已导出的 PNG，阅读无需 Mermaid 插件。SVG 和 `.mmd` 源码保存在 [diagrams/](diagrams/README.md)，修改流程时应一起更新。

## 图像、检测和录像框图

![图像、检测和录像框图](diagrams/media_pipeline.png)

[查看 SVG](diagrams/media_pipeline.svg) · [Mermaid 源码](diagrams/media_pipeline.mmd)

FFmpeg 负责封装已有 H.264，没有在应用中再做视频编码。模式和时间使用两个小型 ARGB1555 画布，框使用覆盖主画面的 ARGB8888 硬件压缩画布；AI 输入不叠加 OSD。图中的“录像入口”表示接口职责，HIGH 和 LOW 使用不同取流执行路径。

## 控制与系统依赖

![控制与系统依赖](diagrams/control.png)

[查看 SVG](diagrams/control.svg) · [Mermaid 源码](diagrams/control.mmd)

平台通过 `/dev/mem` 访问本板 RTC/WDT/按键相关寄存器，通过 `/sys/power/state` 请求 STR。驱动和固件必须支持这条唤醒链路，应用无法单独提供 BSP 电源管理功能。WDT 在普通 TIMER 周期保持倒计时，HIGH 停表，下一次进入 LOW 时重新开始周期。

## 当前状态图

![当前状态图](diagrams/states.png)

[查看 SVG](diagrams/states.svg) · [Mermaid 源码](diagrams/states.mmd)

图中“无人达 300 帧”指连续有效无人检测帧。启动检测失败不会计成无人；无人帧不足时继续启动采集。启动期间有按键事件时，释放后还需满足有效无人 5 秒才回 LOW。HIGH有人、检测失败或按键按住时继续HIGH，重触发延长保持。初始化、致命录像/媒体/资源释放错误或SIGINT/SIGTERM会停止应用，图中省略退出分支。LOW 在人形触发时先接受触发轮录像帧，再切入 HIGH，模式切换补写尚在 RAM 的帧。

模型加载或 SDK 阈值设置失败属于初始化失败：释放检测资源，随后清理媒体和平台，不启动录像与业务线程。故障注入及重新初始化验证见 [检测初始化失败回归](../validation/2026-10-30-detect-init/README.md)。

## LOW 一轮流程

![LOW 一轮流程](diagrams/low_cycle.png)

[查看 SVG](diagrams/low_cycle.svg) · [Mermaid 源码](diagrams/low_cycle.mmd)

图中展示正常路径。“需要批写”包括达到 30 帧、8MiB 容量边界或需要补写已有缓存。取图/取流失败会打印并保持醒着重试，不假定业务完成；LOW 捕获/等 IDR 约 10 秒活动时间截止，资源释放或录像失败停止。等待 IDR 时可能短暂恢复连续采集。达到 8MiB 上限时先提交已有缓存，再接受下一帧。暂停/退出应使用正常信号，保证录像收尾。

串口等待仍可能增加醒着时间：先尝试stdout，再尝试stderr，每路轮询上限500ms，已空立即继续；stdout失败则跳过stderr，本次失败仍继续STR。该上限不约束阻塞的stdio或驱动ioctl，也不等于固定等待500ms。WDT在LOW处理期间再次到期仍会停止应用，详见 [唤醒专题](AOV_BUTTON_WAKEUP.md)。

## HIGH 与模式边界

HIGH 下取流、录像消费和检测并行；状态线程约每 100ms 更新时钟和判断事件/无人超时。取流线程复制编码字节后立即释放 SDK 码流，FIFO 按序传给录像线程，避免任意丢弃 H.264 参考帧。

模式切换由状态线程统一执行：

![HIGH 与模式边界流程](diagrams/mode_boundary.png)

[查看 SVG](diagrams/mode_boundary.svg) · [Mermaid 源码](diagrams/mode_boundary.mmd)

这保证分段首帧使用新的模式字样和可独立解码起点。普通 LOW 每轮不会重新创建所有 region 或重建 VPSS。日期和框对预先准备的图像任务生效有异步延迟，不能保证与对应编码帧的曝光时刻一致。边界的旧帧过滤与当前 SDK 的 VENC PTS 同用 `CLOCK_MONOTONIC_RAW`，录像日期保持系统时间，见 [PTS 时钟修正](../validation/2026-10-30-raw-pts/README.md)。

## 文件和线程职责

| 文件 | 职责 |
| --- | --- |
| `main.c` | 初始化次序、信号、退出和资源收尾 |
| `aov_platform.c` / `aov_wakeup.c` | MMIO、WDT、BUTTON1、STR、唤醒源识别 |
| `aov_sensor.c` | 本板 CV2003 接线与 sensor 配置 |
| `aov_pipeline.c` | VB、VI/ISP、PQ、VPSS、VENC 和媒体接口 |
| `aov_detect.c` | 模型调用，复制检测结果后释放 SDK 元数据 |
| `aov_osd.c` / `aov_osd_font.h` | 内嵌字体、独立日期和人形框画布 |
| `aov_record.c` / `aov_mp4_timing.c` | 缓存、分段、fMP4、索引与尾帧时长 |
| `aov_state.c` | LOW 串行、HIGH 并行、FIFO 和模式切换 |
| `aov_rtsp.c` | 保留接口，当前功能编译关闭 |

| 线程 | HIGH | LOW |
| --- | --- | --- |
| `aov_state` | 事件、时间刷新、无人超时和模式控制 | 串行 AI/录像/STR 一轮 |
| `aov_venc` | 取流、复制到 FIFO、释放 SDK 码流 | 等待 |
| `aov_stream` | 消费 FIFO 并录像 | 等待 |
| `aov_ai` | 获取 AI 帧并推理 | 等待 |
| ISP 工作线程 | SDK ISP 运行 | 由媒体/STR 机制管理 |
| BUTTON1 轮询线程 | 按键去抖与事件 | 醒着时检查，STR 期间不运行 |

状态机日志中的“4 threads”仅指四个业务线程，应用还创建 ISP 和按键线程。开发文档中的未来预览状态不是当前线程或功能。

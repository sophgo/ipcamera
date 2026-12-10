# 随工程交付的资源

模型和 ISP PQ 已直接包含在本项目，默认编译、安装和运行资源准备使用这里的文件。客户无需其他摄像头示例工程。

| 文件 | 用途 |
| --- | --- |
| `ai_model/yolov8n_det_monitor_person_256_448_INT8_cv184x.bmodel` | CV184X 人形检测模型（bmodel/libsophon），当前 AI 图像输入 448×256 |
| `ai_model/yolov8n_det_monitor_person_256_448_INT8_cv190x.cvimodel` | CV190X 人形检测模型（cvimodel/cviruntime），同款 448×256，来自配套 `ipcamera_cv190x/resource/ai_model/` |
| `isp/aov_v1.1.bin` | 当前 CV2003 配置的 ISP PQ，启动导入 ISP0（CV184X 平台安装；SC2331 暂无调优 PQ） |
| [GO_FONT_LICENSE.txt](GO_FONT_LICENSE.txt) | 内嵌字体许可 |
| [SHA256SUMS](SHA256SUMS) | 模型与 PQ 的校验清单 |

从应用根目录检查资源：

```sh
(cd resources && sha256sum -c SHA256SUMS)
```

`make install` 按 `AOV_PLATFORM` 将对应平台的模型（184 另含 PQ）复制到 `install/`，保持应用使用的文件名。板端复制步骤见 [项目 README](../README.md)，准备和校时见 [板端启动](../docs/BOARD_STARTUP.md)。更换板型、sensor、模型时应验证对应配置和效果。

2026-10-30 从已使用的开发资源收录，文件字节不变。当前 184 模型 986016 字节、PQ 135333 字节；具体 hash 见校验清单。本项目中的资源文件随源码交付，`install/` 仍是本机生成的运行目录。

2026-11-05 收录 CV190X cvimodel（1044336 字节，复制自配套 `ipcamera_cv190x` 工程，字节不变），hash 已入校验清单。

# 随工程交付的补充库

本目录提供默认 ARM32 hard-float musl 构建所需的 FFmpeg 和 TurboJPEG 文件，客户无需另外取得摄像头示例工程。MPI、TDL、Sophon、OpenCV 和 zlib 继续使用配套 SDK 的正常构建产物。

| 位置 | 内容 |
| --- | --- |
| `ffmpeg/include/` | 与当前 FFmpeg 预编译库配套的头文件 |
| `ffmpeg/musl_arm32_lib/` | `libavformat.a`、`libavcodec.a`、`libavutil.a`、`libswresample.a` |
| `jpegturbo/include/` | 原预编译目录附带的 `turbojpeg.h` |
| `jpegturbo/musl_arm32_lib/` | `libturbojpeg.a`，满足 AI 依赖 |
| [BUILD_INFO.json](BUILD_INFO.json) | 收录来源、目标 ABI 与可确认的版本信息 |
| [SHA256SUMS](SHA256SUMS) | 本目录文件校验值 |

只收录当前使用的 5 个静态库及配套头文件，没有收录其他架构的库或 FFmpeg 可执行工具。库文件从原开发工作区逐字节复制，不参与板端的动态库部署。

从应用根目录检查：

```sh
(cd prebuilt && sha256sum -c SHA256SUMS)
```

FFmpeg 头文件版本为 `git-2023-04-11-66311bcfe`，`libavutil.a` 内嵌许可为 LGPL 2.1 or later；TurboJPEG 库内嵌版本为 2.1.2，build 20250427。FFmpeg 许可文本见 [COPYING.LGPLv2.1](ffmpeg/COPYING.LGPLv2.1)，JPEG 许可材料见 [LICENSE.md](jpegturbo/LICENSE.md) 和 [README.ijg](jpegturbo/README.ijg)。附 JPEG 许可材料取自配套 SDK 的 OpenCV 分发目录，原预编译目录仅附头文件。

本轮保留现有版本、来源、校验与许可记录；按用户要求，不追加第三方源码和构建材料整理。当前构建直接使用本目录。

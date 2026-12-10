# 录像与 OSD 开发、验证历史

> 本文保留 2026-10-28～29 的阶段记录。旧默认值、文件名、产物校验值和“待验证”仅反映当时状态，后续修订见 [当前专题说明](../AOV_RECORDING.md) 与 [验证索引](../../validation/README.md)。文中的 `/tmp` 路径是当时调试位置，历史日志不保证仍在该处。

## 本次简化版验证（2026-10-29）

真实C源码的13组原媒体回归、7组RAM批量专项及1000文件fd检查通过ASan/UBSan；120帧同文件、29帧无录像/索引写入、模式/退出补写、8MiB容量、40MiB切分、ENOSPC清理均已核对。ARM构建安装成功、无警告错误；最新二进制和校验值见install/AOV_BUILD_INFO.txt。[验证记录](../../validation/2026-10-29-record-batch/README.md)包含复现日志与边界。后续板测已完成90个LOW帧和三次30帧同步，旧串口排空检查超时后主动退出；这不算长测通过。当前默认逐轮LOW/唤醒源打印及STR前每路500ms串口排空等待，超时或检查失败仍继续STR，恢复后提示；需重新上板超过120轮；不声明功耗或SD时延改善已实测。

## 历史检查与限制

- `git diff --check`、C 文件的 clang-format 格式解析和新增 SDK 头文件/静态库路径核对通过。这些不等同于 C 编译或链接检查。
- 桌面生成的真实 fragmented MP4 验证了 checker：正常 HIGH、LOW 真实时间、LOW 延时播放、帧数/PTS/关键帧标记错误、BOOTTIME 倒退、非法路径及未完成文件/索引尾行。
- 本次已使用 SDK ARM musl GCC 11.3 工具链清理重编全部应用源码并完成链接、strip、安装，没有编译或链接警告；尚未运行板端应用。上述桌面媒体由 ffmpeg 工具生成，不是板端应用产物。
- 待验证：RGN 与当前 SBM wrap 的兼容性、OSD 跨 STR 保持、模式首帧、编码时间戳、SD 写入延迟、播放器兼容性、长循环及异常断电可恢复程度。


## 首次编译历史产物

用户于 2026-10-28 明确要求编译用于上板。已更新 `install/aov_demo`，4666676 字节（约 4.45MiB），ARM EABI5 hard-float、musl。FFmpeg 和 RGN 已链接入应用，不额外依赖 FFmpeg 共享库，仍需要板端既有 libc/libstdc++/libgcc。默认开启 OSD、正常 AOV 休眠、300 帧无人启动条件及真实时间 MP4 录像。

MD5：`00a9b125230a68714d1766a5563389d6`。复制到板端后可用 `md5sum /mnt/sd/aov_demo` 核对。完整构建信息在 `install/AOV_BUILD_INFO.txt`，日志在 `/tmp/aov_record_osd_build_20261028.log`。链接时发现工具链没有可搜索的 `-lz`，Makefile 已改为显式链接 SDK 的 `libz.a`，修正后完整构建通过。本次仅生成应用安装产物，没有重新构建内核或 SDK 镜像。


## 首次上板失败与兼容修订

用户首版上板在首次 HIGH 取流后报告 `invalid/oversized encoder frame or stream release failed` 并主动退出；dmesg 显示初始化期间编码队列满、丢139帧，以及应用退出时编码线程结束。该积压曾见于旧版初始化阶段，日志不能独立确认 OSD 故障，也不能确认这次是超长帧、空 pack 还是释放失败。

原来的取流循环对超过512KiB的帧跳过，新版把复制/时间戳/释放失败合并后停止，存在兼容与诊断不足。已修正零字节pack处理、HIGH队列按实际大小分配（上限2MiB）、零pack返回重试，并清零SDK输入pack数组；Linux ioctl会读取至少两个输入pack，因此分配至少两个。没有取消非空地址、偏移、总大小和释放校验。

新增前三个有效流的 `seq/packs/bytes/pts` 诊断，以及失败时 `size_ret/stamp_ret/copy_ret/release_ret`。SDK释放失败另打印原始返回值；`copy_ret=-90` 是超过2MiB，`-12` 是分配失败。单帧复制、700KiB完整帧、有偏移/空pack、无效地址、空返回、FIFO溢出后IDR恢复、写后清理、超过2MiB和释放失败等主机案例通过ASan/UBSan；当前工具环境不能运行LeakSanitizer，未宣称完成漏内存检测。主机注入SDK返回不替代板端验证。

当时的兼容修订版为4666676字节，MD5 `c03b9d635666d93f2fb5c9ff1b025e19`，SHA256 `db7210247d217b869cf5e4b0369d0337b25c4d92a07f1a3be52d31d6d1a112cc`，无构建警告。日志 `/tmp/aov_stream_compat_build_20261028.log`。该版后续上板成功取流，但仍有下述录像问题，已经被当前产物替代。

## HIGH 溢出与时间戳修订、第三版历史产物

用户后续日志显示 seq=0/1/2 分别为 1096462/1014828/1014842 字节，随后 8 槽 FIFO 持续溢出，300 个 AI 启动帧期间正常段只有 42 帧，并出现 FFmpeg duration=-1、pts has no value。因此此前“程序能跑”和 LOW 1000 轮通过不代表 HIGH 完整录像通过：旧 HIGH 超 512KiB 直接跳过，消费者慢时覆盖成最新帧；LOW 每秒一帧的写盘压力也远小于 HIGH。

本次源码发现并修正：

- 只 CreateChn 会设置公开 RC 默认值，但 enc_impl 的 QP 上下限没有通过 SetRcParam 下发。补齐 SDK 例程的 Get/SetRcParam 序列，在 StartRecvFrame 前设置 first QP=35、I/P QP=20..51、Iprop=1..10，并保留取得的其他默认参数。这是异常大帧的主要源码依据，是否解决板端码率仍待实测；不把 FIFO 扩容当成解决。
- HIGH 使用稳定的累计媒体间隔并处理回绕；按写入时 BOOTTIME 决定同步周期，避免排队时间戳推迟持久化。HIGH 批量封片，LOW 每轮完整封片；封片后的首帧保留精确 PTS/DTS，修复固定 duration 与下一帧间隔不匹配的 movenc 警告。
- LOW/HIGH 模式边界按输入 PTS 宽度比较，避免低 32 位值小于完整 epoch 而持续过滤。
- 保留前三帧长度诊断，新增 HIGH 每 60 帧的平均/峰值字节数，便于上板确认码控效果和持续溢出是否消失。

`python3 -B tests/run_record_mux_tests.py` 直接编译并调用当前 C 录像模块，使用桌面 libx264 H.264 输入和 FFmpeg 58，ASan/UBSan 通过（不含 LSan）。8 组覆盖 32 位回绕、64 位、交付积压、媒体 PTS 重置、LOW 真实时间/延时、NORMAL→LOW→NORMAL→LOW 及未正常收尾的 `.part`。HIGH 各保存 300 帧、仅 10～11 个片段；LOW 6 帧均在同步后可读。FFprobe 的 PTS=DTS、索引和关键帧数量一致，ffmpeg 可解码，C muxer 没有时间戳警告。取流复制及 FIFO 注入回归也通过。此测试不验证 ARM 板端编码器、OSD 或实际 SD 性能。

当时的 `install/aov_demo`：4666676 字节，MD5 `8568453ab17d9d0f502fd8aefb1467a9`，SHA256 `da6dd3c2e4df266e3e351721f10c31d866db3d70a00fcf6fcd1749c7a1d02d60`。已 ARM 清理重编、链接、strip、安装，无警告错误；日志 `/tmp/aov_record_rc_timing_build_20261028.log`，信息 `install/AOV_BUILD_INFO.txt`。再次上板先确认 `VENC RC applied`、平均/峰值帧长度、无持续 FIFO 溢出与 MP4 警告，再验证 LOW 首帧、OSD 和实际录像播放。没有重新编译内核或新增 commit。


## 当前版本首次上板反馈

用户反馈已执行 RC 下发；平均帧约 8.5～9KB，接近 2048kbps/30fps，正常段写入302帧。成功切LOW，10个LOW处理均录像/释放/同步成功，前9次STR恢复已见日志。此前持续大帧/溢出和MP4警告在此段日志中消失。仍有启动一次FIFO溢出和一次PTS回退，原因待查；不能宣称启动零丢帧。OSD字样、实际文件解码、LOW时间线、事件往返和长循环仍待验证。


## 板端实际录像文件核对

已收到session_207_80267912960_0.zip。6个完整MP4的帧数/索引/PTS=DTS均一致，完整解码无错误。000002_aov为61帧/60.240秒/5.47MiB，是60秒时长阈值切段；000003_aov继续9帧/8秒后person切入000004_normal。其后再次LOW和person事件也分别切段，事件索引正确。

实际首尾OSD截图暴露模式切换首帧缺陷：000002/000005首帧仍NORMAL，000004/000006首帧仍AOV，000001首帧无字；各段末帧与000003首帧正确。模式边界过滤尚未保证RGN实际生效，待修正。LOW片段的1ms样本duration也使ffprobe平均帧率元数据显示1000fps，尽管实际PTS约一秒一帧且播放跨度正确，后续须完善兼容性。启动seq0到seq10缺9帧，媒体PTS约5秒跳跃触发2秒阈值的序号回退；事件HIGH段没有内部序号缺口。

## 第一优先级修订（2026-10-28）

按用户确认完成首帧边界、LOW duration/FPS 和初始化积压修订，源码行为见前文。`tests/run_record_mux_tests.py` 可重跑主机验证：真实 C 录像模块配 libx264 输入，检查每个 MP4 样本时长、PTS/DTS、索引、首帧 IDR、完整解码和同步后未收尾文件。另有真实状态函数/OSD 渲染配 SDK 模拟、取流/FIFO/旧 IDR 过滤，以及 moof 尾字段隔离和畸形长度检查。模拟验证不能替代 VPSS/SBM 硬件运行。

上板先完整经过 NORMAL→AOV→NORMAL→AOV，再正常退出复制 session。期望启动无 FIFO 溢出、正常录像无时间戳回退，各段首帧都与文件模式一致；LOW 真实时间回放接近每秒一帧，checker 显示合理 `average_fps` 和含尾帧的时长。长循环与 SD 写入性能需在这次边界验收后再确认。最新二进制及校验值见 `install/AOV_BUILD_INFO.txt`。

## 本轮板端录像验收（session_478）

用户再次提供 `session_478_7317405995040_0.zip`。7个完整MP4共2188帧，三次LOW/person/NORMAL往返，各段首/末帧字样全部正确，全部121个LOW画面也与AOV MODE模板一致。完整解码无错误，索引/PTS=DTS/逐样本时长核对通过。LOW为53帧52.713s/1.005fps、50帧49.433s/1.011fps、18帧18.200s/0.989fps；NORMAL约30fps。启动303帧seq0..302连续，所有NORMAL段内部均无序号缺口，未再看到旧录像的启动9帧缺口或编码PTS异常跳跃。

本次短时验收通过；没有运行日志或板端二进制MD5，不能据此宣称所有日志从未报错。每次LOW入口仍按现有策略清理3个过渡流，随后序号连续。尾帧1秒是估计，未来跨模式App回放应依据下一段实际开始时间裁剪，不能直接累加文件完整时长。长循环、卡满及掉电恢复另行验证。逐段数据与首尾截图见 [验收记录](../../validation/2026-10-28-session_478/README.md)。

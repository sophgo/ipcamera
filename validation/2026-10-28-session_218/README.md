# 2026-10-28 BUTTON AOV 板端录像复核：session_218

> 阶段记录：本文的配置、旧产物hash及待验项反映对应开发时点。当前行为见[文档导航](../../docs/README.md)，最新OSD实际录像见[session_290](../2026-10-29-session_290-osd/README.md)；旧结果不自动覆盖后续版本。

输入：`session_218_194312382320_0.zip`；SHA256：`11ab0d105336243b3f269ba192e65a539561b42650ff1e8006e633b2b08e6586`。实际session配置：1920×1080 H.264、HIGH30fps、STR实验周期5000ms、LOW实际时间回放。

结论：本次短时录像通过完整解码、索引/时序、模式OSD和BUTTON事件录像边界检查。15个文件全部正常收尾，共1716帧（NORMAL1659、AOV57），采样索引跨约341.910秒。结合用户之前贴出的程序日志，BUTTON→HIGH→无人LOW→TIMER往返成立；压缩包本身不包含完整应用日志或板端二进制MD5，不能据此宣称长压测、所有按键事件与物理操作一一对应。

| 文件 | 模式 / reason | event | 帧数 | 播放时长（秒） | 首末OSD |
|---|---|---:|---:|---:|---|
| 000001_normal.mp4 | normal / startup | 0 | 303 | 10.099 | NORMAL MODE / NORMAL MODE |
| 000002_aov.mp4 | aov / no_target | 0 | 5 | 25.774 | AOV MODE / AOV MODE |
| 000003_normal.mp4 | normal / button | 1 | 153 | 5.099 | NORMAL MODE / NORMAL MODE |
| 000004_aov.mp4 | aov / no_target | 1 | 3 | 15.467 | AOV MODE / AOV MODE |
| 000005_normal.mp4 | normal / button | 2 | 153 | 5.099 | NORMAL MODE / NORMAL MODE |
| 000006_aov.mp4 | aov / no_target | 2 | 3 | 16.432 | AOV MODE / AOV MODE |
| 000007_normal.mp4 | normal / button | 3 | 153 | 5.099 | NORMAL MODE / NORMAL MODE |
| 000008_aov.mp4 | aov / no_target | 3 | 11 | 58.366 | AOV MODE / AOV MODE |
| 000009_normal.mp4 | normal / button | 4 | 636 | 21.199 | NORMAL MODE / NORMAL MODE |
| 000010_aov.mp4 | aov / no_target | 4 | 13 | 67.333 | AOV MODE / AOV MODE |
| 000011_aov.mp4 | aov / no_target | 4 | 13 | 67.999 | AOV MODE / AOV MODE |
| 000012_aov.mp4 | aov / no_target | 4 | 8 | 41.000 | AOV MODE / AOV MODE |
| 000013_normal.mp4 | normal / button | 5 | 153 | 5.099 | NORMAL MODE / NORMAL MODE |
| 000014_aov.mp4 | aov / no_target | 5 | 1 | 5.000 | AOV MODE / AOV MODE |
| 000015_normal.mp4 | normal / button | 6 | 108 | 3.599 | NORMAL MODE / NORMAL MODE |

![首帧与末帧 OSD](osd_first_last_grid.png)

所有1716帧解码后裁剪主通道(16,16)处288×48 OSD区域，灰度阈值128后与当前src/aov_osd.c的5×7字形/4倍缩放/8像素padding模板核对，全部匹配（像素不匹配率0），不只抽查首末帧。ffmpeg完整H.264解码无错误，实际首包AnnexB均含SPS/PPS和NAL type5 IDR，各段可独立播放。ffprobe包数、关键帧标记、PTS=DTS与逐帧索引一致。独立读取每个moof/trun确认时长为下一帧PTS差，尾帧NORMAL33ms/AOV5000ms，LOW播放PTS对应BOOTTIME实际间隔。

NORMAL各段约30fps，段内seq全部连续，启动seq0..302/303帧；000009_normal seq810..1445/636帧/21.199秒，event4/reasonbutton保持在同一段，与日志中的HIGH重触发延长保持一致。索引共6个reasonbutton的NORMAL入口（event1..6），没有新增button文件类型。录像不能证明8次while-awake事件对应8次真实短按，这一点仍须对照用户操作；如果只按一次/一直按住，重复上报应另行排查。

AOV段间隔多为约5～6秒，与配置5000ms及含STR的系统时间一致。多次首次LOW入口清理3～4个过渡流，段内相应seq跳跃与既有排空策略一致；不能称所有阶段零丢帧。000010/000011/000012为连续AOV，reasonno_target/event4保持，跨段seq1463→1464、1476→1477连续；由60秒软上限切段。前两段67.333/67.999秒，包含等待下一个可切换IDR/采样的时间和估计尾帧，不是严格60秒硬切。这次真实板样本补充了连续LOW自动切段的验证。

已有边界限制在5秒实验周期下更明显：LOW尾帧按5000ms估计，BUTTON提前唤醒后NORMAL可能已开始。六次LOW→NORMAL的估计尾帧与下一段开始索引重叠0.805～3.773秒（详见boundary_checks.json）；在单文件回放或直接顺序拼接时会多保留静止画面。未来跨段回放应按下一段实际索引时间裁剪。NORMAL→LOW还有约0.24～0.31秒模式切换间隔。当前按用户要求暂停继续完善录像管理，本次只记录，没有修改录像源码或拼接策略。

最后000015_normal仅3.599秒，但已正常收尾、解码/时序/OSD完整；压缩包无退出日志，不能单凭较短时长确认主动停止或其他退出原因。此前运行日志中的定时elapsed约4.8/5.8秒跳变，可能与秒级RTC休眠补时有关，视频索引也采用同一BOOTTIME，不能反过来证明实际硬件定时精度；精确时序须独立外部计时。

未验证长按硬件复位、冻结窗口脉冲、功耗、SD卡满/拔卡/断电恢复或长循环稳定性。未改C源码/SDK、未重新编译或提交commit。复核原始媒体位于/tmp/aov-board-218-32_6_m85，报告、指标和首末OSD图已保存至本目录；原始ZIP/录像不加入Git。

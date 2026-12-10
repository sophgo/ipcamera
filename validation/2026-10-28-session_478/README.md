# 2026-10-28 板端录像验收：session_478

> 阶段记录：本文的配置、旧产物hash及待验项反映对应开发时点。当前行为见[文档导航](../../docs/README.md)，最新OSD实际录像见[session_290](../2026-10-29-session_290-osd/README.md)；旧结果不自动覆盖后续版本。

输入：`session_478_7317405995040_0.zip`；SHA256：`6e5fb89d82add61cdc7faf929c043df2404e7e7b53d19be3b96b729f83fb0028`。

结论：本次短时录像通过模式首帧 OSD、LOW 播放时长/FPS、启动连续性验收。包含三次 LOW→person→NORMAL 往返，共 7 个已收尾 MP4、2188 帧；未提供运行日志或板端二进制校验值。索引包含新版本的 `sample_timing=next_pts_nominal_tail` 标记。

| 文件 | 模式 | 帧数 | 播放时长（秒） | 平均 fps | 首/末帧 OSD |
|---|---|---:|---:|---:|---|
| 000001_normal.mp4 | normal | 303 | 10.099 | 30.003 | NORMAL MODE / NORMAL MODE |
| 000002_aov.mp4 | aov | 53 | 52.713 | 1.005 | AOV MODE / AOV MODE |
| 000003_normal.mp4 | normal | 573 | 19.099 | 30.002 | NORMAL MODE / NORMAL MODE |
| 000004_aov.mp4 | aov | 50 | 49.433 | 1.011 | AOV MODE / AOV MODE |
| 000005_normal.mp4 | normal | 609 | 20.299 | 30.001 | NORMAL MODE / NORMAL MODE |
| 000006_aov.mp4 | aov | 18 | 18.200 | 0.989 | AOV MODE / AOV MODE |
| 000007_normal.mp4 | normal | 582 | 19.399 | 30.002 | NORMAL MODE / NORMAL MODE |

![首帧与末帧 OSD 对照](osd_first_last_grid.png)

7 个文件均为 1920×1080 H.264，索引帧数/关键帧标记/PTS 与 MP4 一致，PTS=DTS，完整解码无错误，首帧均为 IDR。直接读取 moof/trun 验证每一帧时长等于下一帧 PTS 差，尾帧 LOW=1000ms、NORMAL=33ms，符合配置估计策略。所有 LOW 帧都单独封片，可见 53/50/18 个 moof；三个 LOW 段的全部 121 帧叠字逐像素阈值核对与 AOV MODE 字形模板一致。

启动 NORMAL seq=0..302 共303帧，无此前 seq0→seq10 的9帧缺口。其余 NORMAL 段 seq=361..933、989..1597、1621..2202 均连续；媒体 PTS 与编码原始 PTS 间隔匹配，未见复位/异常跳跃。压缩包没有运行日志，因此不能直接断言应用日志中从未打印错误或 PTS 回退。

每次首次进入 LOW 后，seq=305→309、936→940、1600→1604，各清理3个过渡流，与现有 continuous→single-frame 的排空策略相符；随后 LOW 序号连续，采样间隔中位数1000ms。不能将本次验收描述为所有阶段零丢帧。

尾帧1000ms是配置估计，不是精确阶段结束时刻。LOW→NORMAL 下一段约在最后一帧后226～227ms开始，按各文件完整时长直接拼接会保留额外尾帧停留；未来 App 时间轴应结合下一段实际开始时间裁剪边界。当前尚未实现该 App 拼接策略。

本次只验证了约188秒录像/121个 LOW 样本，没有验证60秒 LOW切段、超过1000轮 STR、SD卡满/拔卡/断电恢复或整机功耗。用户另行安排长循环；录像容量、循环覆盖、跨启动恢复和 SD 快速 resume 优化暂缓，当前优先按键唤醒与实际来源识别。

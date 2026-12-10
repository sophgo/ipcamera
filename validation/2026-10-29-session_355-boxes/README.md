# session_355 录像没有人形框的定位与修复

> 阶段记录：本文的配置、旧产物hash及待验项反映对应开发时点。当前行为见[文档导航](../../docs/README.md)，最新OSD实际录像见[session_290](../2026-10-29-session_290-osd/README.md)；旧结果不自动覆盖后续版本。

2026-10-29。输入 SDK 根目录 `session_355_4072593112760_0.zip`。本次分析原录像，没有给已有录像补画或重写内容。

## 录像证据

7段、1994帧：LOW共44帧，HIGH共1950帧。索引显示 `000003_30fps.mp4`、`000007_30fps.mp4` 由 `reason=person` 触发，`000005_30fps.mp4` 由button触发。这证明有成功的人形触发，不能把没有框全部归因于阈值。

![首帧、中间与末帧抽图](contact_sheet.jpg)

110张每秒采样图做紫色线段筛查，另人工核对每段首/中/末图：时间和模式字样正常，典型有人HIGH画面没有预期矩形。候选紫色出现在LOW转动摄像头后拍入的显示器UI，不是人形框。[采样统计](samples.json)只记录采样筛查，不宣称对1994帧逐帧识别或完整筛查。ZIP没有应用运行日志、检测框坐标/分数或二进制hash，无法单靠文件确认每次SDK调用结果。

## 根因与改动

应用原来把压缩检测框region及canvas命令配置为 `PIXEL_FORMAT_ARGB_1555`，矩形颜色却传 `0xffff00ff`（ARGB8888）。SDK `osd_cmpr.c:get_color` 按画布格式读取颜色，ARGB1555只取低16位 `0x00ff`，alpha位为0，所以框透明。

修复只把检测框region和压缩命令格式统一为 `PIXEL_FORMAT_ARGB_8888`；4px/紫色颜色值、128KiB×2压缩容量、16框上限、原文字ARGB1555与独立录像时钟均保留。阈值仍0.60，未改模型/SDK/STR/WDT/录像后端。

之前主机mock预览固定使用紫色，没有解析真实颜色alpha，遗漏了这一问题。本次测试链接SDK的实际 `get_color`：旧格式alpha=0、新格式alpha=255，验证region/命令格式一致；预览根据实际命令颜色及alpha绘制。

## 验证与安装包

`osd_detection`、`mode_boundary` ASan/UBSan通过（不含LSan）；应用测试编译 `-Wall -Wextra -Werror`，未修改SDK颜色解析源码以 `-Wall`编译。覆盖真实颜色alpha、画布格式、缩放/清框/重试和独立时间、模式切换。[本次日志](focused_tests.log)，临时产物 `/tmp/aov-osd-argb-51hyjxwf`。未重复无变化的媒体全套测试，也没有在电脑执行板端bmodel。

ARM `make -j4 install`通过，无编译/链接警告错误；构建日志 `/tmp/aov_osd_argb_build_20261029.log`。安装文件 `install/aov_demo` 与构建文件一致，PQ资产与根目录一致；4540916字节。

- 构建：2026-10-29T17:33:45.432242+08:00
- MD5：`ba5f1a79c9ec756a386d3ac4ded9509e`
- SHA256：`1dd8d2fabe33081ffb39cb4bf4e19ac25b5c538ca5adc0db217a6001b801facf`

当前没有板端修复后录像，必须重新上板确认框实际可见、颜色/位置正确和动态延迟；这次主机测试证明了格式/alpha错误及修复，没有代替硬件压缩/渲染验收。LOW画框仍为最近结果，异步时序限制保留。

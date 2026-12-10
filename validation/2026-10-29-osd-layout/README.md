# 同行模式字样与右上时间排版

> 阶段记录：本文的配置、旧产物hash及待验项反映对应开发时点。当前行为见[文档导航](../../docs/README.md)，最新OSD实际录像见[session_290](../2026-10-29-session_290-osd/README.md)；旧结果不自动覆盖后续版本。

2026-10-29。用户要求时间移到右上角，与左侧AOV MODE/NORMAL MODE平行，同时改善两种模式字样外观。

![NORMAL与AOV软件渲染预览](osd_layout_preview.png)

两行分别表示NORMAL、AOV的样式预览；实际录像只显示当前模式的一行。图由真实C文字渲染器生成，不是板端截图。

1920×1080默认模式区域位于(16,16)，时间区域位于(1552,16)，左右各留16px。模式画布256×48，时间画布352×48，均ARGB1555；单独的ARGB8888硬件压缩画布保留紫色4px人形框。两个普通文字region不重叠，SDK自动与压缩region分配不同VPSS GOP层。

模式使用28px Go-Bold平滑粗体白字，深色圆角底，AOV青色标记、NORMAL绿色标记。时间使用28px Go-Mono等宽白字，与模式同排放置，格式YYYY-MM-DD HH:MM:SS。覆盖率掩码4-bit预先生成并内嵌，板端无字体文件/字体引擎依赖；许可文本见 `resources/GO_FONT_LICENSE.txt`，安装包提供相同许可文本。开发机仅改字体时运行 `python3 scripts/generate_aov_osd_font.py`。

时间保持独立板端时钟刷新、同秒跳过，更新只写时间画布；模式画布只在模式切换时更新。没有增加线程、固定等待或AI采集。框的异步时序、录像/检测阈值/WDT策略保留。默认配置最小主画面宽度656px，以保证两个文字区之间16px间隔；640px主画面需关闭OSD或调整布局，当前默认1920px不受影响。

## 验证和安装包

`osd_detection`和`mode_boundary` ASan/UBSan通过（不含LSan）；应用测试 `-Wall -Wextra -Werror`，SDK颜色解析源码 `-Wall`。核对1920/1280画面的偶数右侧坐标/边距、同行、圆角透明边界/模式色标、时间不改模式、三个region初始化/失败清理/退出、缩放/清框、真实SDK颜色alpha，以及原模式边界顺序。真实硬件色彩/STR保持/框位置与时间生效延迟还需上板确认；预览没有执行bmodel。[测试日志](focused_tests.log)，产物 `/tmp/aov-osd-layout-exrahgy4`。

ARM make -j4 install通过，无编译/链接警告错误。构建日志 `/tmp/aov_osd_layout_build_20261029.log`。构建/安装字节一致，PQ文件不变、字体许可文件已安装。

- 构建：2026-10-29T17:46:19.889206+08:00
- 应用：install/aov_demo，4549108字节
- MD5：`ce636ab573b15fb2b11dcbc6444eafc0`
- SHA256：`8a2c402ef7c5b7c7110d3c9da7d57a650060adfdee9fe4f900adcc772789d1d4`

未重复无变化媒体回归，未部署/提交/修改SDK。前一版透明框根因见[session_355定位](../2026-10-29-session_355-boxes/README.md)，本版保留其修复。

# BUTTON1 / WDT 开发、验证历史

> 本文保留 2026-10-28～29 的阶段记录。旧默认值、文件名、产物校验值和“待验证”仅反映当时状态，后续修订见 [当前专题说明](../AOV_BUTTON_WAKEUP.md) 与 [验证索引](../../validation/README.md)。文中的 `/tmp` 路径是当时调试位置，历史日志不保证仍在该处。

## 应用接入阶段说明（原专题前半）

以下保留原说明，包括旧阶段待验项。串口恢复过程、RTSP关闭及后续验收以当前专题为准。

# PWR_BUTTON1 STR 验证与 AOV 接入

## 当前 AOV 应用行为（2026-10-29）

独立脚本四次板端测试通过后，已接入 BUTTON1 + WDT 和每轮 RTC 来源证据。恢复后先保存锁存、RTC子中断、WDT_STATUS、使能值；纯 TIMER 只读 EOI 清中断、保持计数，BUTTON/同时来源/未知来源则停止 WDT。记录只能消费一次；失败或被按键取消的STR不复用旧记录。不再用恢复后的PIR电平冒充硬件来源。

| 操作 / 来源 | 应用行为 | 录像与 OSD |
|---|---|---|
| LOW无按键，WDT超时 | `wakeup source: TIMER`，继续LOW | 保持`AOV MODE`及AOV段 |
| STR中短按BUTTON1 | `wakeup source: BUTTON`、`BUTTON event (STR wakeup)`，进入HIGH | 重建模式边界/请求新IDR，`NORMAL MODE`，normal段索引`reason=button` |
| 按键与WDT同时有证据 | 保留`BUTTON+TIMER`，进入HIGH | 同上，保留两种来源 |
| 醒着时短按，包括LOW处理阶段 | 软件去抖后消费一次；LOW进HIGH，HIGH延长保持 | HIGH重触发不额外切模式段或改OSD |
| 按键未松开 | 软件维持HIGH，不连续重触发 | 正常录像；硬件原有长按复位策略未改 |
| 松开后连续有效无人满默认5秒 | 回LOW；有人或检测失败重新计时 | `AOV MODE`，下一AOV段 |

RTSP暂时编译关闭，HIGH只维持采集、AI及本地录像，不启用RTSP服务；后续参考ipcamera_aov接入。

唤醒源重点显示为`>>> wakeup source: BUTTON <<<`。终端输出使用加粗颜色：纯TIMER青色、纯BUTTON绿色、混合/其他来源黄色、含UNKNOWN红色；寄存器字段恢复普通颜色。重定向到文件时不写ANSI颜色码。默认逐轮打印所有唤醒源，包括普通TIMER；`AOV_VERBOSE_LOW_LOG=1`同时恢复LOW各步骤日志。

启动仍需300帧连续有效无人检测；启动期间发生按键事件时还要满足松开后的无人计时，不能由300帧条件提前回LOW。真实PIR未接入，PIR电平业务事件默认关闭。

WDT 在应用初始化时配置一次周期和模式，随后停住，首次进入 LOW 的 STR 前启动并重载一次。普通 TIMER 超时由硬件自动重新计数；恢复后只读 EOI 清中断，帧/AI/写卡期间继续计时，下一轮普通 STR 不再重载。BUTTON 提前唤醒后先保存来源，再停住剩余计数、清中断；AI 或醒着时按键触发 HIGH 也先停止 WDT，直到 HIGH→LOW 的首次 STR 才重新启动完整周期。当前默认周期1000ms对应TORR=`0x00`、TOC=`0x4000`，不会沿用脚本的16秒配置。之前按键实验5000ms对应TORR=`0x11`、TOC=`0xa000`。

这项改动去掉了每轮处理时间导致的主动周期延长，**仍需上板测量计数时钟/固件时序；不能承诺曝光严格每1秒一次**。录像采样时间是 GetStream 完成时的 `CLOCK_BOOTTIME`，系统 RTC 秒级补时也可能导致日志/索引跳秒。纯 TIMER 后若下一次中断已经在 LOW 处理期间到来，STR 前检查会报 `WDT expired again before STR; LOW processing exceeded its interval`，停止 WDT 并退出；不带旧中断继续休眠，也不静默重载掩盖漏周期。若压测遇到这条日志，应结合取帧、AI、写卡耗时检查。

HIGH 无需这一路定时唤醒。若 BUTTON 唤醒后继续运行 WDT，HIGH 期间仍会产生超时中断；当前应用没有常驻 WDT 中断处理。Mars3 数据手册 WatchDog 章节说明，超时自动重载，若第二次到期前还未清中断则请求 `WDT_SYS_RST`。最终复位是否发生取决于固件/复位路由，但保持 WDT 运行会引入额外中断及风险，因此 HIGH 期间停止其时钟。

## 上板验证应用

替换`install/aov_demo`到板上`/mnt/sd/aov_demo`，停止旧应用后按原方式运行`source ./run_aov_demo.sh`。先松开按键，启动日志应包含：

```text
wake paths: TIMER(WDT/REQ_WAKEUP) + BUTTON1, falling edge, mask=0x00000050
WDT LOW period=1000ms TORR=0x00 TOC=0x4000; configured once, TIMER keeps period, HIGH pauses
BUTTON1 live level=1 raw=... debounce=20ms (release=1, press=0)
```

mask上电高字段可能非零，只需低7位=`0x50`。RTC_DEBUG0（`0x050260dc`）bit4实时输入来自用户提供的HTML参考；session_218启动日志已显示松开为`live level=1`，醒着时短按也有事件记录。重复事件次数与实物操作、按住保持仍未全部核对；松开时若`live level=0`，先停止应用并反馈原始值，该读取会影响按住保持/入睡检查。

画面中暂时无人，按以下顺序短测：

1. 不按键，进入LOW后观察数轮TIMER来源、录像同步及STR正常。首次打印 `WDT counter=start`，后续普通 TIMER 轮次应为 `counter=continue`。
2. 串口进入STR后短按，检查BUTTON→HIGH、normal段索引`reason=button`和`NORMAL MODE`。
3. 松开，连续有效无人约5秒后回LOW；第一次 STR 再打印 `counter=start`，后续 TIMER 为 `continue`。再延迟短按，重复往返。
4. HIGH中再短按一次，应延长保持且不为重触发另开模式段；有人时继续HIGH，无人计时重新开始。

长按只在确认硬件复位配置后验证。首版用户态5ms轮询、20ms去抖及STR前复查处理醒着时可见的按键；**完全落在内核冻结至RTC真正入STR之间的短脉冲仍需专门验证**，当前没有增加内核IRQ/wakeup_count协议，不能承诺该窗口零丢事件。

主机ASan/UBSan检查已通过：四次板端来源样本、同时/未知/被屏蔽来源、去抖/单次消费、WDT周期、真实platform模拟STR（配置继承、失败/取消/旧记录）、BUTTON状态与录像/OSD边界；原13组H.264/MP4回归也通过。命令：`python3 -B tests/run_record_mux_tests.py`。这些检查不能替代实际MMIO/实时输入/应用STR往返验证。ARM已编译安装，哈希见`install/AOV_BUILD_INFO.txt`；当前未提交新commit。应用首轮日志与session_218录像复核已通过BUTTON模式往返、索引、IDR及逐帧OSD；详情见[板端录像复核](../../validation/2026-10-28-session_218/README.md)。HIGH重复事件仍需核对物理按键次数，长循环另验。

最新主机检查另验证 TIMER 连续周期不写 CRR、BUTTON 后停住及下一 LOW 重新启动、处理超周期拒绝 STR。夜间片段已显示累计9151次成功恢复，包含普通TIMER的`counter=continue`、BUTTON进HIGH及返回LOW首次`counter=start`；完整夜间日志和录像尚未归档，不认定全程无错误。用户另确认真实人员检测能触发HIGH，保留为用户板测结论。

当前Demo默认LOW周期已恢复1000ms，HIGH松开后的有效无人超时仍为5000ms；历史日志中的5000ms是之前按键实验配置。LOW改为30帧/8MiB内存批次落卡，帧数据允许跨STR留在自有内存；见[AOV_RECORDING.md](../AOV_RECORDING.md)。1秒配置下批量写卡若超周期，仍会触发原来的超期诊断，需上板核对。

当前日志/串口策略：默认`AOV_VERBOSE_LOW_LOG=1`，逐轮打印LOW步骤、RAM待写帧数、STR与全部唤醒源。STR前先flush stdout/stderr，再逐路等待TTY发送队列与硬件发送器排空，每路500ms轮询上限；已空就立即继续，不是固定等待500ms。任一路超时或检查错误仍继续STR，恢复后打印提示；串口排空失败不再停止WDT或退出应用。保留就绪先检查及重复EINTR也消耗预算的修正；上限只限制轮询，不限制已阻塞的stdio写入/ioctl。用户第439～449轮日志缺少普通应用行，是此前每30轮限频的预期结果，未证明这些轮次的日志在UART丢失；之前“改回”只恢复了50ms尽力等待、仍限频，已纠正。等待后复查按键，WDT周期/录像RAM批次/PQ/颜色保持。其他内核/固件并发输出仍可能交错，实际串口可读性和活跃时间需上板确认。

## 夜间压测的录像资源

录像模块最多保留session目录、`index.jsonl`和当前MP4共3个fd；LOW首次落卡前尚无视频fd，仅有目录和索引2个fd。FFmpeg 的自定义 AVIO 复用同一个视频 fd。切段先关闭旧 MP4，再打开新文件，已经关闭的文件不会占 fd。实际 C 模块主机测试创建1000个MP4分段、反复初始化20个session，同时验证模式切换、超时切段、模拟 `ENOSPC` 写入失败及重新初始化：仅录像时增加3个 fd，关闭后回到基线，没有随文件数增长。完整应用还包含媒体 SDK、AI、RTSP 等 fd，应由板端长测观察是否泄漏。

可在板上醒着时执行以下只读命令，比较多次切段后的数量；RTSP 客户端连接会带来正常变化：

```sh
test_pid=$(pidof aov_demo)
ls -1 /proc/$test_pid/fd | wc -l
df -h /mnt/sd
```

当前没有循环覆盖/容量回收，夜测真正会持续累积的是 SD 占用。若持续 HIGH、码率2048kbps，视频负载约0.9GB/小时，另有容器/索引开销；LOW 通常更少。卡满时会停止应用并保留未完成的 `.part`，不要把存储空间足够与 fd 数量稳定混为一件事。

## 独立脚本使用

脚本：[scripts/verify_button_wakeup.sh](../../scripts/verify_button_wakeup.sh)。安装副本在 `install/verify_button_wakeup.sh`；只复制脚本即可，无需编译或启动 `aov_demo`。

适用于当前 CV184X 板正常启动后的手动验证，按键须接到 PWR_BUTTON1，松开为高、按下为低。脚本检查 `aov_demo` 已停止；不要通过 `source` 执行，也不要与其他休眠测试同时运行。

拷贝到板上后，先做不按键基线：

```sh
cd /mnt/sd
sh ./verify_button_wakeup.sh --baseline
```

看到提示后不按键，等待 WDT 自动唤醒。预期 `source=TIMER_WDT` 和基线 `PASS`，默认约16秒；打印的 STR 耗时包含休眠与进出内核时间。

再验证按键：

```sh
sh ./verify_button_wakeup.sh
```

启动前松开按键，串口安静后短按一次，尽量早于 WDT 超时。预期迅速恢复，`source=BUTTON` 和按键 `PASS`。`--timeout 8` / `16` / `32` 可选，实际超时以基线实测为准。

## 配置与证据

- PWR_BUTTON1 pinmux/latch 沿用提供的 K5556PS 文档；RTC_DB_SEL_PWR 只清 bit1，采用去抖后的下降沿，保留其他模式位，不配置长按复位。
- RTC_EN_PWR_WAKEUP 低7位选择 `0x50`（BUTTON1 + REQ_WAKEUP），保留上电开机字段；WDT 外设中断 mask 保持 `0xbf`，其余沿用已验证应用序列。
- TOC 保持 `0x4000`，默认 TORR=`0x44`，同时设置初始/重载范围，配合现有自定义周期模式将原约1秒间隔乘16；开始 STR 前清旧 WDT 中断并重载计数。
- 恢复后先抓 `RTC_ST_ON_REASON`、RTC 最终唤醒中断状态、WDT_STATUS 和实际使能值，再清理定时器和保存 dmesg。来源判断要求低4位为9且使能匹配；BUTTON1 用整个寄存器 bit19（低有效），REQ_WAKEUP 用 bit30，WDT 用子中断/状态证据确认。
- 测试结束只关闭 `clk_wdt`，其他 RTC 时钟保持；WDT 的 enable 位不可直接清零，因此使用时钟门控停止本次计数。下一次脚本或 `aov_demo` 的STR准备会重新打开WDT时钟。脚本保留此次 pinmux/触发模式等测试配置，不声称恢复了所有旧寄存器。

结果与原始写入/恢复值保存到 `/tmp/button_wakeup_<pid>.txt`，内核日志在同前缀 `.dmesg.txt`；不清空 dmesg，不做录像或 SD 读写测试。

| 结果 | 含义 |
|---|---|
| `BUTTON` | 锁存到按键输入且没有 REQ_WAKEUP，独立按键唤醒观察通过 |
| `TIMER_WDT` | REQ_WAKEUP 与 WDT 子状态匹配；基线通过，普通按键测试则尚未证明按键唤醒 |
| `BUTTON+REQ_WAKEUP` | 两个输入同时锁存，重测并提前短按以隔离按键 |
| `REQ_WAKEUP_WDT_NOT_CONFIRMED` | 锁存到请求，但恢复后的 WDT 证据不足；保存原始值检查清除顺序 |
| `UNKNOWN` | 状态/使能或来源无法确认，不默认判 TIMER |

退出码：0=当前测试目标通过，1=执行错误，2=尚未证明目标或来源不明确。BusyBox shell 语法与12组模拟寄存器/失败路径检查已通过；板端 WDT 基线与独立 BUTTON1 唤醒均已通过。


## 2026-10-28 板端 WDT 基线通过

用户执行 `sh ./verify_button_wakeup.sh --baseline`，未按键，STR 调用耗时16.020秒，脚本报告 `TIMER_WDT` / `PASS`。恢复值：

```text
reason=0x40090009 wkint=0x00000040 wdt_status=0x00000001 wake_mask=0x00000050
```

RTC低4位为9，确认STR返回；bit19为1，BUTTON1未按下（日志`button_snapshot=0`表示“按下”这个判断为假）；bit30为1，REQ_WAKEUP已锁存；RTC子中断bit6及WDT_STATUS bit0均为1，WDT证据吻合。默认16秒兜底在本板得到验证，尚不能据此认定按键唤醒通过。

本次结果日志 `/tmp/button_wakeup_1005.txt`，内核日志 `/tmp/button_wakeup_1005.dmesg.txt`。下一步去掉`--baseline`，休眠后尽早短按一次BUTTON1，检查是否明显早于16秒返回并得到独立`BUTTON`来源。

## 2026-10-28 板端独立 BUTTON1 唤醒通过

紧接同次开机的 WDT 基线，用户执行不带参数的脚本并短按按键；第二次 STR 调用耗时2.770秒，脚本报告 `BUTTON` / `PASS`。恢复值：

```text
reason=0x00010009 wkint=0x00000000 wdt_status=0x00000000 wake_mask=0x00000050
```

RTC低4位9，BUTTON1 bit19为0（按下快照），REQ_WAKEUP bit30为0，WDT与RTC子中断状态也均为0。较16.020秒不按键基线提前返回，确认当前板的独立BUTTON1 STR唤醒通路有效；不再需要仅凭另一项目文档猜测该通路是否可用。2.770秒包含休眠及用户等待按键的时间，不用于评估恢复延迟。

日志 `/tmp/button_wakeup_1066.txt` 和 `/tmp/button_wakeup_1066.dmesg.txt`。未接入 `aov_demo` 的事件/模式切换。后续将已验证的配置和锁存读取接到应用，使BUTTON进入HIGH并记录`reason=button`；录像与SD快速恢复优化仍暂缓。

## 同次开机连续四次测试复核

用户补充完整顺序：基线不按键、普通测试早按、普通测试不按、普通测试延迟按。四次STR均恢复，实际来源与操作一致。

| 次序 / 日志 PID | 用户操作 | STR调用耗时 | RTC reason | wkint / WDT_STATUS | 来源及结论 |
|---|---|---|---|---|---|
| 1 / 1005 | 基线，不按键 | 16.020s | `0x40090009` | `0x40` / `1` | TIMER_WDT，基线通过 |
| 2 / 1066 | 普通测试，很快短按 | 2.770s | `0x00010009` | `0` / `0` | BUTTON，独立按键唤醒通过 |
| 3 / 1125 | 普通测试，不按键 | 15.350s | `0x40090009` | `0x40` / `1` | TIMER_WDT，兜底正常；脚本对按键目标报INCONCLUSIVE符合操作 |
| 4 / 1181 | 普通测试，延迟短按 | 6.280s | `0x00010009` | `0` / `0` | BUTTON，延迟按键独立唤醒通过 |

各轮恢复mask均为`0x50`、来源状态均为9，脚本退出时WDT时钟均已门控。reason在TIMER→BUTTON→TIMER→BUTTON之间按本轮来源更新，第三轮未误用上一轮按下快照，第四轮也没有依赖刚进入休眠的短暂窗口。

当前确认最小硬件配置及独立来源识别在这四个样本中有效。WDT约16秒的两次测量为15.350/16.020秒，未隔离精确计数/时钟/重载误差；不把按键测试耗时当恢复延迟。同时触发、长按、休眠边界竞态、多轮压测和AOV应用往返仍另验。

## 2026-10-28 session_218 BUTTON应用首次板端日志复核

用户提交启动至LOW cycle13以及cycle18..26/27待STR的应用串口日志。启动配置5000ms/TORR11/TOCa000/mask50，BUTTON1松开实时level1/raw380e585c，正常进入HIGH等待300帧无人，启动normal段303帧。贴出日志的BUTTON周期5/8/11/22均reason00010009、wkint0/WDT0，进入HIGH/NORMAL MODE，接受新IDR并打开normal段；对应定时来源reason40090009/wkint40/WDT1。前三次事件normal段各153帧，约5.1s，无人5003～5004ms回LOW；之后TIMER继续有效。cycle22后normal段000009连续636帧，出现8次while-awake BUTTON retrigger但未切模式段，随后无人5003ms回LOW，cycle23再次TIMER5042ms、24/25/26仍TIMER。重复事件是否对应8次真实短按已向用户异步询问；尚未确认，不直接把单次消费/防抖列为板端通过。

日志中释放、录像、同步返回0，未出现record queue overflow/sequence gap/错误停止。模式边界清理1～4个过渡流是既有策略，不算normal内部队列溢出。启动Grp not yet started提示可由首次mode boundary的非阻塞检测帧排空触发；初始化VPSS尚未StartGrp，之后出流正常，本次不修改代码。OSD仅日志标签切换及MP4正常开关得到验证；用户尚未提供本次录像文件/index或板端MD5，不认定视觉OSD、索引reason或长压测已经通过。

TIMER STR elapsed测量约4.48～5.89s（常见4.89s/5.89s相差约1s），不能当精确硬件5s或resume耗时。程序使用CLOCK_BOOTTIME；cv184x RTC read_time仅读取秒寄存器，Linux rtc/class.c有秒级睡眠补时及漂移补偿，可能解释测量跳秒，实际路径与外部串口计时待隔离。不据此断定WDT失效，也不改周期补偿。该串口日志支持BUTTON→HIGH→无人LOW→TIMER应用往返短测通过；HIGH重复按/按住/临界窗口需对照实际操作。没有C源码改动、重编/新commit/SDK变动。


## 2026-10-29 夜间压测片段：cycle8942～8948

用户提交 session_312_2803012995920_0 串口片段。TIMER周期8942/43/44均rtc40090009、wkint40、wdt1、mask50，普通STR为counter=continue，elapsed4887～4889ms。cycle8945由BUTTON提前888ms恢复，rtc00010009/wkint0/wdt0，进入HIGH，结束000665_aov（6帧），NORMAL MODE/新IDRseq9254/打开000666_normal。有效无人5003ms回LOW，normal收尾153帧，AOV MODE/新000667_aov；cycle8946 STR明确counter=start，5140ms后来源TIMER，cycle8947继续counter=continue/4889ms/TIMER；8948的AI/录像/释放/同步均完成并准备下次STR，未展示8948恢复。支持新版TIMER保持计数、BUTTON→HIGH→LOW首次重启周期的板端验证；固件累计8947次成功resume，不能仅片段认定此前全程无任何错误或全部MP4有效。睡眠elapsed不等于帧间隔，也未证明严格5秒曝光。

注意cycle8946恢复时出现ISP两条错误：get_pipe_by_event_type:146 Unknown event type:0 / CVI_ISP_Run:249 Invalid pipe from event type:0。核对cvi_mpi/modules/isp/platform/linux/src/cvi_isp_linux.c:125～150/247～250，这两条由同一个type0事件触发，返回无效pipe后continue跳过当前事件，不退出ISP主循环。后续8947/8948取图AI/录像正常，片段无WDT超周期、SD写卡失败、队列溢出或应用退出。type0来源/频率仍待完整日志与驱动事件路径检查，不修改SDK、不认定该ISP异常无害；既有BMSP T18/ET19不是新增异常。

本次没有录像ZIP、完整整夜日志、板端MD5或fd计数，不能确认fd长期稳定/录像完整性/实际总时长。未修改应用/SDK、未编译/commit；录像管理与SD快速恢复继续暂缓。


## 2026-10-29 cycle9148～9152：ISP type0 空队列接口缺陷定位

同一session用户追加日志：9148回LOW首次STR counter=start，BUTTON在4140ms唤醒，000684_aov只有1帧收尾合理；进入HIGH fresh IDR seq9777/000685_normal，5004ms无人回LOW，normal153帧。9149首次counter=start/5141ms/TIMER，9150/9151 counter=continue/4890/4889ms/TIMER，9152记录同步后进入STR（未显示恢复）。成功resume累计9151次。ISP type0错误在9148 BUTTON和9149 TIMER恢复各出现一次；后续普通TIMER未出现，不能归因BUTTON来源本身。

深入只读定位osdrv/VI与cvi_mpi/ISP：
- osdrv/interdrv/vi/platform/linux/vi_core.c:174～194：vi_poll根据事件队列非空返回POLLPRI。select就绪与实际DQEVENT之间不是原子操作。
- osdrv/interdrv/vi/driver/vi.c:5185起vi_suspend调用vi_csi_stop_streaming；最后CSI停流走clean_misc_resources（4734），4759～4765清空事件list/count。模式切换进入LOW后的首次STR有连续采集/过渡事件，日志的发生窗口与该清理一致；未捕获现场交错，不断言每次StopGrp或每次STR必然触发。
- osdrv/interdrv/vi/driver/vi_ioctl.c:406～432的VI_IOCTL_DQEVENT存在确定缺陷：只在队列非空时复制事件，队列空仍无条件rc=0。vi_core的vi_get_user先从用户复制零结构到内核，vi_put_user原样复制回去，空事件实际为type0。
- cvi_mpi/modules/isp/platform/linux/src/cvi_isp_linux.c:234～250：memset事件0，ioctl返回成功后无空事件保护，直接解码；type0=VI_EVENT_BASE不是有效SOF/EOF，get_pipe报Unknown，再Run报Invalid并continue。两个E对应一个空事件，不是两个不同故障。正常vi_event_queue入队调用产生SOF/EOF类型1～9，未发现主动产生0的常规路径。

源码确认空队列返回成功足以造成这两条日志。最可能的现场链条是select已认为有事件→用户线程冻结/VI suspend清空队列→resume后DQEVENT拿到成功的零事件；具体线程时序需出队处诊断验证，尚未完成板端根因验证。正确修复需两端配合：驱动空队列返回-EAGAIN（锁内判断并保持正常出队/计数）；ISP对EAGAIN安静继续，其他ioctl错误及真实非法类型仍报错。此次用户问原因，仅定位与说明，没有改SDK/应用、编译或commit。

VPSS快照处于HIGH：主grp0 LostCnt0/StartFailCnt0，硬件StartCnt=IntCnt9904，硬件最大9695us；grp3 StartCnt=IntCnt9884，硬件最大498us。grp0软件MaxCostTime约5999989us不是硬件处理耗时，源码vpss.c用gettimeofday时间差统计在线job，可能跨STR/系统补时；不直接当6秒硬件卡顿。片段后续取图/AI/录制仍正常，不能据此认定空事件缺陷完全无害，也不宣称整夜所有文件有效/没有fd泄漏。

只读检查cvi_mpi工作区干净；osdrv有既有未提交interdrv/rgn/driver/rgn.c、interdrv/vi/driver/vi_dma_setup.c、interdrv/vi/platform/linux/vi_common.h改动，未触碰；未来SDK修复仍按ipcamera/patch分仓库归档，不把既有客制改动混入新patch。

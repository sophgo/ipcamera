# BUTTON1、WDT 与 STR 唤醒

核对：2026-10-29，应用源码基线 `25de0a78`。当前默认BUTTON1 + WDT周期唤醒，PIR电平业务事件关闭；按键已接入真实STR唤醒和HIGH/LOW模式切换。整体流程见[当前架构](ARCHITECTURE.md)，旧测试参数和ISP type0定位见[开发历史](history/AOV_BUTTON_WAKEUP_HISTORY.md)。

## 当前应用行为

| 操作 / 来源 | 应用行为 | 录像与 OSD |
| --- | --- | --- |
| LOW，WDT超时 | 记录TIMER，继续LOW | 保持AOV MODE，接受一帧录像 |
| STR中短按BUTTON1 | 记录BUTTON，进入HIGH | 新模式段等待IDR，NORMAL MODE，索引reason=button |
| 按键与WDT同时有证据 | 保留BUTTON+TIMER，进入HIGH | 保留两个硬件来源，业务原因是button |
| 醒着时短按 | LOW进入HIGH，HIGH重触发延长保持 | HIGH重触发不额外切模式段 |
| 按键按住 | 保持HIGH | 持续正常帧率录像；硬件长按复位配置未改 |
| 松开且连续有效无人满5000ms | 回到LOW | 关闭正常段，更新AOV MODE，下一次STR重启WDT周期 |

启动先持续HIGH采集，等待300个连续有效无人检测帧；有人或检测失败重置计数。启动期间发生按键事件，还需满足按键释放后的有效无人超时，不能由300帧条件提前回LOW。当前HIGH执行采集、检测和本地录像，RTSP编译关闭。

## 硬件来源与按键事件

恢复后，在清中断和停表之前保存RTC锁存、RTC子中断、WDT_STATUS和使能值。来源解码见[aov_wakeup.c](../src/aov_wakeup.c)，MMIO与读取顺序见[aov_platform.c](../src/aov_platform.c)。

| 证据 | 当前用途 |
| --- | --- |
| RTC_ST_ON_REASON，0x050260f8 | 低4位为9表示STR返回；bit19为0是按键按下快照，bit30为1是REQ_WAKEUP锁存 |
| RTC_EN_PWR_WAKEUP，0x050260bc | 低7位配置0x50，BUTTON1 + REQ_WAKEUP；解码只采用已使能来源 |
| RTC子中断 / WDT_STATUS | REQ_WAKEUP配合任一WDT证据确认TIMER；不足时保留REQ_WAKEUP和UNKNOWN |
| RTC_DEBUG0，0x050260dc bit4 | 醒着时实时按键电平：松开1、按下0，用于消抖和按住检查 |

硬件唤醒记录只消费一次；失败或被按键取消的STR不会复用旧记录。硬件来源与业务触发分开：TIMER恢复后AI检出人，来源仍是TIMER，录像触发原因是person。默认不读取PIR GPIO来判断硬件来源。

醒着时按键线程每5ms轮询，软件消抖默认20ms；STR期间暂停轮询，恢复后抑制同一次按下再次成为软件事件。STR前在串口等待之后复查按键。完全落在内核冻结到真正STR之间的短脉冲仍需专项验证，当前没有增加内核IRQ或wakeup_count协议。

## WDT 周期

周期和模式在初始化时配置一次。默认wakeup_interval_ms=1000对应TORR=0x00、TOC=0x4000；参数换算见aov_wakeup_wdt_period()。

- 首次LOW的STR前启动并重载一次，日志为WDT counter=start。
- 普通TIMER超时自动重新计数，恢复后只读EOI清中断，帧、AI、写卡期间继续计时；下一次STR不重载，日志为counter=continue。
- BUTTON、混合或未知来源恢复后先停表；AI或醒着时按键触发HIGH也停表。HIGH→LOW的首次STR重新启动完整周期。

目标周期包含LOW处理时间，实际曝光间隔仍受硬件、固件和处理影响。suspend/resume elapsed包含休眠及进出STR，不能当作唤醒活动时间；内核单调时钟日志也不能用于推算完整睡眠周期。

若下一次WDT中断已经在LOW处理期间到来，STR前会报告 `WDT expired again before STR; LOW processing exceeded its interval`，停表并使应用退出。这项超周期处理仍保留。HIGH停表也避免其WDT中断无人清理；WDT enable不可直接清零，源码通过时钟门控停止。

## 日志与串口等待

默认 `AOV_VERBOSE_LOW_LOG=1`，逐轮打印LOW步骤、RAM待写帧数、STR和全部唤醒源；设为0并重编后，普通LOW/TIMER信息主要每30轮打印，首次和特殊来源仍打印。

唤醒源突出显示为 `>>> wakeup source: BUTTON <<<`：终端下TIMER为粗体青色、BUTTON绿色、混合/其他来源黄色、含UNKNOWN红色；寄存器字段保持普通颜色。重定向到文件时不输出ANSI颜色码。

STR前依次尝试flush及排空stdout、stderr。每路TTY轮询最多500ms，已空就立即继续；stdout检查失败时直接结束本次排空尝试，不再检查stderr。超时或检查失败仍继续STR，恢复后打印 `console output did not drain: ...; STR continued`。该预算不限制已阻塞的stdio写入或驱动ioctl，内核/固件并发输出仍可能交错。

串口排空失败不会主动退出；WDT超周期、媒体资源释放失败和录像失败仍按各自错误路径处理。短时排查可用[RAM日志诊断脚本](../scripts/README.md)，文件输出不轮询UART。

## 应用上板验证

按[快速上手](../README.md)部署程序、模型和PQ，并使用配套BSP完成多媒体模块初始化。启动日志应包含：

```text
wake paths: TIMER(WDT/REQ_WAKEUP) + BUTTON1, falling edge, mask=0x00000050
WDT LOW period=1000ms TORR=0x00 TOC=0x4000; configured once, TIMER keeps period, HIGH pauses
BUTTON1 live level=1 raw=... debounce=20ms (release=1, press=0)
```

mask高字段可以非零，低7位应为0x50。松开时若实时电平仍为0，先核对接线、板型和原始寄存器值。

1. 无人且不按键，进入LOW，观察TIMER、首次start及后续continue、每30帧批量同步。
2. STR中短按，确认BUTTON→HIGH、NORMAL MODE及索引reason=button。
3. 松开并保持无人，约5秒后回LOW，确认首次start及后续TIMER continue。
4. HIGH中重复短按，确认延长保持且不额外切模式段；有人或检测失败不能计为无人。
5. 正常退出，核对剩余LOW缓存补写和完整录像解码。长按、同时来源、临界短脉冲及长循环另行验证。

独立BUTTON1与应用往返已有板端证据；最新session_290同时包含两次person和两次button模式切换，见[验证索引](../validation/README.md)。旧5秒配置的夜间片段累计9151次恢复，不能替代当前1秒/30帧批写配置的整夜无错验收。

## 独立脚本

[verify_button_wakeup.sh](../scripts/verify_button_wakeup.sh)用于隔离硬件来源，不执行录像。make install提供安装副本；停止AOV及其他休眠测试，在已正常初始化的板上直接执行，勿source：

```sh
cd /mnt/sd
sh ./verify_button_wakeup.sh --baseline
sh ./verify_button_wakeup.sh
```

第一条不按键等待WDT；第二条进入STR后尽早短按。脚本默认约16秒兜底，--timeout 8、16、32可选，和应用默认1秒配置不同。默认脚本TORR=0x44、TOC=0x4000，STR前清旧中断并重载；结束时关闭WDT时钟，保留此次pinmux/触发模式，不恢复全部原寄存器。

| 结果 | 含义 |
| --- | --- |
| BUTTON | 独立按键来源；普通按键测试通过 |
| TIMER_WDT | WDT证据吻合；基线通过，普通测试尚未证明按键唤醒 |
| BUTTON+REQ_WAKEUP | 两个输入同时锁存，需要提前按键复测以隔离 |
| REQ_WAKEUP_WDT_NOT_CONFIRMED | 请求已锁存，但WDT证据不足 |
| UNKNOWN | 来源或使能无法确认 |

退出码0=当前目标通过，1=执行错误，2=来源不明确或未证明目标。报告写到板端/tmp/button_wakeup_<pid>.txt和.dmesg.txt，不清空dmesg。同次开机四次板测已确认TIMER→BUTTON→TIMER→BUTTON，原始值和历史结论见[记录](history/AOV_BUTTON_WAKEUP_HISTORY.md)。

## 长测资源观察

录像模块最多保留session目录、index和当前视频共3个fd；首次LOW落卡前尚无视频fd。已关闭文件不会继续占fd。模块级1000文件/20session检查通过，完整应用仍需观察媒体SDK、AI等资源；当前RTSP关闭。

板端醒着时可比较多次切段后的数量和SD余量：

```sh
test_pid=$(pidof aov_demo)
ls -1 /proc/$test_pid/fd | wc -l
df -h /mnt/sd
```

当前没有循环回收，持续HIGH的2048kbps视频负载约0.9GB/小时，另有容器与索引开销；卡满会停止。fd稳定与存储空间充足需要分别检查。

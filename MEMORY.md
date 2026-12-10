# AOV Demo 项目记忆

> 本文件记录 aov_demo 的开发进展、板端验证状态与踩坑记录。
> 更新日期：2026-11-17（文末最新记录优先于历史阶段）

## 当前实现入口与阅读顺序

### 2026-11-30 补丁应用规则

以后应用 `ipcamera/patch` 中的补丁时，默认使用 `git am --keep-non-patch` 在目标仓库形成 commit，避免只把 diff 直接留在别人工作区。`git apply --check` / `git apply --reverse --check` 只用于只读检查或临时验证；若为了对比临时 `git apply`，验证结束必须立即反向撤回。

### 2026-11-16 冷启动 fastboot eFuse 优化（板端已验证）

CV184X 冷启动中 `/tmp/boottime` 的 `fsbl_start` 曾约为 1230ms，主要包含 ROM code 的 download wait。板端确认 fastboot eFuse 初始为空。注意 `efuser_word` 参数是 word index，打印时会左移 2 位；`efusew_word` 参数是 byte offset：

```sh
efuser_word 0x1   # byte offset 0x04, expected before write: 0x00000000
efuser_word 0xb   # byte offset 0x2c, expected before write: 0x00000000
```

烧写默认 `efusew FASTBOOT` 等价配置后，`fsbl_start` 降到约 230ms，省掉约 1s ROM 等待：

```sh
efusew_word 0x4 0x1E1E64
efusew_word 0x2c 0x05400000
```

代码依据：`u-boot-2021.10/cmd/efuse.c` 中 `CVI_EFUSE_EnableFastBoot()` 对 CV184/CV181 族写 customer word `0x1E1E64`，并在 `SW_INFO` 写 `bit22|bit24|bit26 = 0x05400000`，表示 SD/USB/UART download 均进入 fastboot mode。若只写 `0x01000000`，只覆盖 USB 位，不等价于默认 `efusew FASTBOOT`。

后续 Confluence 经验《mars3 boot 频率提升和改4线模式》还提到三项 ROM 阶段优化：`0x04 bit31` 提升 boot 频率，`0x2c bit4` 改 4 线模式，`0x2c bit2` 关闭 ROM 打印。它们与已烧的 fastboot 位不冲突，可继续 0->1 追加。2026-11-17 板端读回默认 fastboot 后 `0x0004=0x001e1e65`、`0x002c=0x05400000`，实烧：

```sh
efusew_word 0x4 0x801E1E65
efusew_word 0x2c 0x05400014
```

读回 `0x0004=0x801e1e65`、`0x002c=0x05400014`。断电冷启动后 `/tmp/boottime` 中 `fsbl_start`/`ROM elapsed time` 从约 230ms 继续降到 17ms，符合 20ms 级预期。注意 eFuse 只能 0->1、不可擦；量产或客户指导前必须先按当前板的读回值 OR 目标位，优先使用带检查路径。该项是板端/量产配置经验，不属于 ipcamera 客户首次编译 SDK 必打 patch。

### 2026-11-17 RTC 域休眠功耗优化（默认 FSBL 补丁）

CV1842CP RTC 域休眠功耗优化已整理成默认 FSBL 补丁：`patch/fsbl/0002-fsbl-add-rtc-low-power-suspend-sequence.patch`。默认 `patch/fsbl/series` 包含该补丁；首次应用 SDK patch 时应随 `0001` 一起应用，并重编 FSBL/boot 镜像。

背景：`rtc_power_saving_settings_for_suspend()` 本身是每次 STR suspend 前执行的 RTC 域省功耗配置。徐建鑫 Jira/wiki 记录了一组更激进的 CV1842CP RTC 域低功耗序列，在 `date/hwclock/wakealarm/echo mem` STR 休眠唤醒流程下备注 `0.34mA 1842cp`。默认补丁在现有 LDO 降压、power-off sequence 扩展等公共配置后追加：

```c
mmio_write_32(0x05025084, 0x00030002);  // mcu domain power off
mmio_write_32(0x05025080, 0x000F000B);  // mcu domain power off
mmio_write_32(0x05025098, 0x10024000);  // sram sleep
mmio_write_32(0x05025028, 0xE0328C00);  // allow 25M clock off during suspend
mmio_write_32(0x05026490, 0x00000001);  // internal macro low-power sequence
mmio_write_32(0x0502648C, 0x00000001);
mmio_write_32(0x0502648C, 0x00000000);
mmio_write_32(0x050250AC, 0x00000002);  // keep RTC reset state across suspend
```

应用该补丁后仅替换 `aov_demo` 不生效，必须重编并更新 `boot.spinor`。上板复测至少包括 RTC/WDT 唤醒、SD resume 和休眠电流。

当前应用逻辑包含初始化失败清理修正，验证覆盖见 [最终记录](validation/2026-10-30-release-final/README.md)。先读 [项目 README](README.md)、[当前架构](docs/ARCHITECTURE.md) 和 [文档导航](docs/README.md)，再查本文件的决策与调试历史。正文按开发时间累积，其中“当前”、旧配置、旧产物 hash 和待办只指对应阶段，不能直接当作现版本行为。

`55e5b6dc` 之后补充检测初始化失败处理：SDK 阈值设置失败时释放模型/句柄并停止启动，默认阈值仍为 0.60。最新主机回归、当前 SDK 全量 ARM 应用构建及安装校验见 [检测初始化失败回归](validation/2026-10-30-detect-init/README.md)。

切换当前 v6.3.2 SDK 的板端 LOW→HIGH 画布 BUSY 退出已完成 [差异定位](validation/2026-10-30-sdk-migration/README.md) 和 [VPSS 画布源码修正](patch/osdrv/README.md)；主机回归通过，SDK 编译和板测待用户执行，C906L 内存问题暂缓。原 SDK 的板测不能自动覆盖该版本。详见文末最新分析。

当前 SDK 的 `osal_gettimeofday()` 使用 RAW 单调时钟，VENC PTS 随之改变来源；模式边界截断已改用 `CLOCK_MONOTONIC_RAW`，录像日期/OSD 保持系统时间。完整主机回归、全量 ARM 构建与安装校验见 [PTS 时钟修正](validation/2026-10-30-raw-pts/README.md)；该修正与画布驱动修正需一起上板复测。

当前默认 LOW 目标1000ms、HIGH30fps，启动300个连续有效无人检测帧；BUTTON1已接入真实STR唤醒，HIGH释放按键后有效无人5000ms回LOW。录像为按帧率命名的分段fMP4、40MiB软上限、LOW30帧/8MiB批写；RTSP关闭，PQ导入ISP0一次。模式与独立时间同行、人形框可见性已有session_290板端录像证据，LOW首唤醒日期仍可能滞后。串口逐轮日志和每路最多500ms排空尝试已恢复，超时仍继续STR。初始化失败已补媒体清理和ISP线程结束，主机故障回归通过，板端运行与录像结果见 [最终记录](validation/2026-10-30-release-final/README.md)。具体限制以当前专题为准。

当前运行入口已收录 `scripts/run_aov_demo.sh`，保留 sensor pinmux/GPIO429 reset，默认保留时间、显式参数才校时；模型/PQ已直接收录到 resources，FFmpeg/JPEG补充库收录到 prebuilt；`make install` 提供模型/PQ/启动入口及 SHA256SUMS。第一步已完成，工程/主机与session_341新入口板测通过，LOW/TIMER、默认保留时间和Ctrl+C退出补写已确认；配套SDK常规运行环境作为前提，见 [板端启动](docs/BOARD_STARTUP.md)。

自动部署脚本已删除。运行流程为SDK编译、复制运行文件到SD和板端启动。SDK编译前的SD补丁与suspend步骤已补齐；独立ARM构建及主机媒体、故障回归通过。

SDK准备流程：编译前应用必需SD恢复补丁；再source build/envsetup_soc.sh、对应板卡defconfig、menuconfig启用Suspend to RAM and standby（CONFIG_SUSPEND=y）、clean_all、build_all。SDK完成后编译ipcamera应用，已包含SD补丁的SDK无需重复应用。

旧研究、截图和历史说明随客户源码保留；未来改动同步更新当前文档，并追加决策与验证记录，不抹去旧方案。

## 一、项目概况

AOV（Always On Video）demo 独立应用，芯片 CV184X（cv1842cp_wevb_0015a + CV2003 sensor 1080p30 1L MIPI）。
与 ipcamera 主应用解耦，直接调 cvi_mpi API，独立 Makefile 编译。

## 二、第一阶段架构（历史，板端已验证）

```
sensor(CV2003) → ISP
  ├─ VI 内部 offline（内存驱动自管）；VI chn 输出与 VPSS 输入间硬件直连
  │   （VI_OFFLINE_VPSS_ONLINE，无 bind）
  └─ VPSS DUAL（dev0=MEM, dev1=ISP），grp0 dev=1
       ├─ CHN0 → SBM wrap(64行×5) → [bind 先于 CreateChn] → VENC H.264 CBR 30fps
       └─ CHN1 → RGB888 448×256 → VB 池(唯一池 1.3MB) → TDL PD 人形检测
```

**关键指标**：
- VENC 30fps 编码稳定零丢帧（启动窗口 ~4.6s 丢约 139 帧属正常，状态机取流线程启动前的积压）
- 主码流链路零 VB：VB 池仅 1.3MB（448×256 RGB888 × 4）
- strip 后约 3.6MB：gc-sections + TDL/多媒体/opencv 静态链接；仍依赖系统 musl、libstdc++、libgcc 等共享库，不是完全静态 ELF
- 参数对照：`/home/jigang.wang/workspace/mars3_master_aov_0203/aov_demo/param_config_aov_pd.ini`

## 三、板端踩坑记录

| # | 问题 | 根因 | 修复 |
|---|---|---|---|
| 1 | EnableDev INVALID_PARA | 漏调 `CVI_VI_SetDevBindAttr` | 补上（SetDevAttr 之前） |
| 2 | StartPipe 申请 512MB ION 失败 | pipe_attr 漏设 enBitWidth/stFrameRate | 对齐 ipcamera（12bit + -1） |
| 3 | sensor 未初始化 | 原 demo 缺整套 sensor 流程 | 补齐（对照 ipcamera app_ipcam_vi.c：SNS 配置→MIPI 上电→probe→ISP→SNS init） |
| 4 | VENC 编码 1 帧停 | bind 晚于 CreateChn（PixFmt N/A） | bind 提前到 CreateChn 之前 |
| 5 | VENC 持续丢帧 17% | 帧率不匹配（VENC 25fps vs sensor 30fps） | 帧率改用 sensor 查表值 |
| 6 | VB 块耗尽（waitq full → fill_buffers NG） | 状态机串行单帧流水，VENC 消费跟不上 | get_frame 持续排空 + 丢帧策略 |
| 7 | 改 .h 不重编 | Makefile 无头文件依赖 | 加 -MMD -MP + include .d |
| 8 | 首次 STR 后每 5s LOW/HIGH 来回切、不再休眠 | 恢复后 GPIO 356 高电平被判为 PIR，状态机缓存该事件后永久重复触发 | 唤醒事件只在本次 resume 消费；默认 pir_gpio_num=-1，先验证 TIMER 循环；代码修复并通过状态模拟，待板端复测 |
| 9 | TIMER 恢复 6 轮后第 7 轮停在 suspend 固件日志 | 根因未确认；前 6 轮日志显示约 995ms 周期。10 条唤醒寄存器写入及顺序与 ipcamera_aov 完全相同 | LOW FPS 改为状态线程串行取图/推理/释放、取流/写卡/释放、fflush、每轮 IDR，再 STR；后台业务线程停在用户态等待处。修复取帧超时被当作无人完成的问题；已通过主机模拟，待板端复测 |

## 四、第一阶段调试手段（历史）

- `AOV_DEBUG_NO_SUSPEND` 宏（include/aov_config.h）：1 = 持续 HIGH FPS 出流且跳过 SYS AOV mode；0 = 正常 AOV 休眠逻辑（CV190X 当前使用 high-only 验证）
- 用户已确认：当前与 ipcamera_aov 一样，只有定时器触发，PIR 尚未接入。PIR GPIO 默认 -1，不读取 GPIO 356；上一版日志中的 PIR 来自高电平误判，不是真实 PIR 事件。后续接入 PIR 时需确认实际引脚、有效电平及硬件唤醒配置；当前按 TIMER 路径处理，并非硬件唤醒原因查询。
- stdout 使用行缓冲；日志增加 LOW FPS 无人决策、PIR 初始电平和 suspend/resume 总耗时（CLOCK_BOOTTIME，包含休眠时间）。
- LOW FPS 当前由状态线程独占图像检测及录像，其他 3 个业务线程暂停；HIGH FPS 恢复并行消费。每轮日志打印 cycle、取图、推理结果与释放、取流、录像与释放、休眠阶段。进入 LOW 前等待后台调用退出，超时打印 busy_mask；图像取帧失败不休眠，写卡/资源释放失败停止应用。
- 内核已构建 CONFIG_PM_DEBUG=y / CONFIG_PM_SLEEP_DEBUG=y，可在板端启动前启用 /sys/power/pm_print_times 和 /sys/power/pm_debug_messages，辅助定位 STR 卡住阶段。
- 启动条件已对齐 ipcamera_aov：startup_no_target_frames 默认 300，先持续出流并统计连续有效无人检测帧，再进入 LOW；检测失败或有人重置计数，设为 0 可直接 LOW。新增启动计数及完成日志，待板端验证。
- 与 ipcamera_aov 尚存在的差异：原例程在 STR 前后给 GPIO 358 产生脉冲，本应用未添加（用途待确认）；本应用保留录像文件并每轮 fflush + fdatasync，原例程切入 LOW 时关闭文件；本应用 LOW 在每次 suspend 前完成检测和写卡，原例程 resume 后先取流写卡再取图检测。
- 用户提供的正常 ipcamera_aov 日志显示每轮均成功取图并检测；WARNING T:18 / ET:19 在正常例程同样存在，不能单凭这些警告判定故障。内核 CLOCK_MONOTONIC 日志不含 STR 时间，不能用其相邻时间差推断真实休眠周期。
- 板端状态：`cat /proc/soph/{vi,vpss,venc,vb}` 看各模块运行指标
- 编译：`source build/envsetup_soc.sh && oldconfig && make`（本目录，SDK 顶层为上一级）

## 五、当时待办（第二阶段，历史）

1. RTSP 拉流段错误定位（cvi_rtsp 已实现，VLC 拉流曾崩溃，未定位）
2. AOV 功能完善（当前 SD 恢复补丁已超过 1000 轮验证；优先设计工作模式、OSD、LOW/HIGH 录像共存及按键/PIR 唤醒，见 docs/design/AOV_ROADMAP.md；SD 每轮快速恢复优化暂缓）
3. AI 检测结果实测（TDL PD 模型已加载，检测链路未验证）
4. 可选：mars3 SDK 中间件 -O0 问题（cvi_mpi/Makefile.param musl_arm 分支漏设 OPT_LEVEL）

## 六、SD runtime PM 修复（2026-10-23，编译与主机检查通过，未上板）

本节为已撤回方案的历史记录，其中 `kernel/` 路径和 `install/kernel*` 产物已于 2026-10-27 清理；当前有效方案见文末 SD 恢复及 `patch/` 记录。

- 串行 LOW 板端成功 226 轮后，先出现 CMD8/CMD55 超时和 `mmc0: error -110 doing runtime resume`，随后 CMD24/CMD12 超时及 READY/STBY 状态 `0x700`（此前误记为编程状态；PRG 的 state 为 7）；下一轮 STR 耗时 16836ms，之后 AI 取帧失败。VPSS 在线硬件 `StartCnt=1302, IntCnt=1301`，说明已提交的处理未完成；SD 错误在先，但不能据日志确认对多媒体的直接因果。
- 驱动原 `clk_sd0 enable` 使用 `(reg & 0x4) >> 3`，恒为 0。补丁改为注释所指 `BIT(3) >> 3`；原日志不能证明 SD 时钟关闭。
- 应用 STR 前增加 `fdatasync`，等待录像实际 I/O 完成并返回同步错误；原 `fflush` 仅写页缓存，无法证明已写卡。写卡、释放、同步失败停止应用，不再进入 STR。
- `kernel/aov-sd-runtime-pm.patch`：设备树属性 `cvi,aov-sd-runtime-pm` 启用 CV184X SD AOV 策略；活动 SD 在 STR 中保电和保持卡状态，主控恢复 saved ios / PHY / 电压后校验 CMD13，必要时完整断电重初始化。普通 idle runtime PM 约 7000ms 后断电（内核计时，不含 STR 睡眠时间）；冷恢复使用正常上电延时和完整 SD 初始化。恢复失败保持 suspended，阻止数据请求；block queue 仍解除暂停，使请求能够返回错误。
- 补丁另含 `kernel/aov-sd-board-dts.patch`，用于 SDK canonical board DTS；否则 SDK 重生成内核 DTS 会丢失属性。SDK 原有 `mmc-always-power-on` 未找到解析实现，不能依赖。
- 内核通过 ARM 编译与 checkpatch（0 error/0 warning）；应用主机 ASan/UBSan 状态模拟、实际 flush/sync 顺序及 EIO/ENOSPC 错误测试通过。板端电源保持、PHY 恢复及长期循环尚未验证。
- `install/kernel/boot.itb` / `rawimages/boot.spinor` 为原始 FIT；`install/kernel/boot.spinor` 带 SDK CIMG 升级封装，不能直接 dd 到 MTD。ARM/LZMA、入口 `0x80208000`、无 ramdisk、单 DTB，与 SDK 原镜像一致；BOOT 分区 3MiB，打包检查尺寸。内核 release 保持 `5.10.4-tag--gcd5b7003c5da`，不改变公共 mmc_host 布局；模块兼容仍需板端验证。
- 构建使用 `/tmp` 源码 overlay 与独立 O= 输出，未修改 SDK 原内核/board，未烧录。具体构建与板端检查见 `kernel/README.md`。

### 常供电配置修订

用户进一步确认之前 SD 卡本身常供电，不能把原故障判定为卡断电。上一版默认 7 秒 idle poweroff 与失败后的电源循环不能保证在常供电硬件实际生效，因此修订默认：`cvi,aov-sd-runtime-pm` 仅保留卡状态/恢复主控，禁用 aggressive runtime poweroff；新增显式 `cvi,aov-sd-idle-poweroff`，确认硬件供电开关可控后才启用 7 秒断电和电源循环。STR 前 CMD13 检查 READY/TRAN/错误位，不满足则拒绝 STR。固定供电恢复失败打印 status/clock/timing/voltage，标记错误并阻止后续 I/O，不伪造 power-cycle 或重新识别；hw_reset 返回不支持。新启动日志为 `AOV SD: fixed supply, retain card across STR, idle poweroff disabled`。实际回调主机 ASan/UBSan 测试通过，内核重新编译并更新镜像；仍待上板。以上为当前交付行为，取代本节上一版默认断电策略描述。

### 直接应用到 Linux 仓库

2026-10-23 用户要求直接修改 Linux 仓库，已完成：相邻 `linux_5.10`（分支 master）5 个 MMC/SDHCI 源文件直接应用常供电修订补丁；相邻 `build` 仓库 canonical board DTS 添加 `cvi,aov-sd-runtime-pm`。内核 DTS 为指向该 board DTS 的未跟踪符号链接，实际属性修改看 build 仓库 git diff。两个仓库均未提交；未覆盖原镜像、未烧录。前文“未修改 SDK 源码”仅描述先前隔离构建阶段，当前已按用户明确要求落地。`stage_kernel.py` 已支持 SDK 补丁已应用的情形，避免重复应用。

### 第 69 轮附近再次停止：串口诊断（未确认根因）

板端已确认新 SD 驱动 fixed-supply 日志出现。新日志中第 59～62 轮取图、推理、取流、fdatasync 成功，应用输出在约第 62 轮后消失，但固件及 MIPI 仍恢复到第 69 轮，没有此前的 SD CMD/runtime resume 错误。约 7 轮后才停，与 4KiB UART xmit buffer 逐渐填满、应用阻塞 tty_write 的机制相符，但尚需 SSH 线程栈/独立日志验证，不能直接判为 SD 或整机卡死。

当前应用加入 STR 前 fflush + TIOCOUTQ/TIOCSERGETLSR 检查发送队列和硬件发送器，轮询超时 500ms，失败停止后续 STR；普通文件输出不进行 UART 检查。此超时限制针对排空轮询，不保证已堵塞的 stdio write/驱动 ioctl 自身有时限。信号处理移除非异步安全 printf，使用 sig_atomic_t。线程命名 aov_state/aov_ai/aov_venc/aov_stream，便于 /proc 诊断。

新增 scripts/run_aov_debug.sh，把 stdout/stderr 写到 /tmp/aov_demo.log（RAM，避免串口业务输出）；scripts/collect_aov_diag.sh 保存线程 wchan/syscall/stack、串口状态及 interrupts 到 /tmp/aov_diag.txt。make install 复制两个脚本。应用重新编译通过，主机模拟验证队列/FIFO未空、重复EINTR、500ms超时、文件/伪终端输出及STR错误；状态模拟验证控制台失败后不重试STR。内核未增加新的改动，当前为诊断与预防带未发送日志进入STR，不能声称UART根因已确认或卡死已修复。
## 2026-10-27 SD 策略撤回（取代此前交付状态）

用户开机阶段出现 CMD17 数据超时和分区无法挂载。此前新增的 fixed-supply hw_reset 返回 EOPNOTSUPP，SDK core 会将复位负返回误标记 ever_unplugged，放大后续 I/O 失败；最初数据超时根因未确定。提出的 core.c 分类补丁未落地，不能声称板端已验证。已按范围撤回 Linux 五个 MMC/SDHCI 文件的新增修改及 build board DTS 新属性，保留基础 DTS 的 mmc-always-power-on。Linux tracked diff 已清空，build 无关修改保留。历史 kernel 补丁和镜像不可继续作为当前交付方案。

用户明确要求：只负责源码修改，由用户编译、烧录、验证。之后不要主动编译或打包。应用此前修改未撤回。撤回是恢复基线，不是已证明根因修复。

## 2026-10-27 撤回后复测：SD 正常恢复时序与失败保护

用户的 SDK boot.spinor 已解包核对：内核时间 15:37:16、FIT 时间 15:38:05，旧策略确已撤回。板端第 49 轮又出现 CMD8/CMD55 超时和 runtime resume -110，后续卡为 READY/STBY `0x700`，应用继续 STR 后恢复耗时约 11 秒、VENC 取流失败。日志没有当前应用的 console drain 字段，已请求用户核对板端应用 MD5，尚未收到结果。

直接修改 linux_5.10 三个文件：sd.c 对 cvitek,cv184x-sd 恢复正常 power/CMD0/ACMD41 初始化时序，成功才清除 suspended，runtime resume 返回真实错误，STR 前检查恢复结果和 READY/TRAN；block.c 拒绝向仍 suspended 的 SD 卡发请求；sdhci-cv184x.c 修正时钟 enable 的 bit3 打印。没有修改 DTS、MMC 公共结构、普通 hw_reset 恢复流程，也未重新应用历史 kernel 补丁。正常时序增加活跃时间，省略等待是否为硬件超时根因仍待验证。

采集脚本增加应用版本、SD PM/ios 和媒体状态。说明见 docs/history/SD_RESUME_DEBUG.md。只完成 diff/checkpatch 静态检查，没有编译或打包；用户负责后续验证。

### 用户编译后的验证进展（已超过 1000 轮）

用户已编译并上板，启动内核时间为 2026-10-27 17:32:55，FIT 为 17:33:44。当前 boot.spinor 已解包验证包含三条新增 SD 日志，内核与 SDK Image 一致，CIMG/FIT 校验通过；boot SHA256 为 e42e24204325d882457e015398686031c62d3c766821b968e923cfaeaf294fc4。用户重启后手动 STR 已捕获 `[71.041166] mmc0: SD resume uses standard power/CMD0 timing`，确认执行了修改后的恢复分支。标记在初始化之前打印，本身不证明初始化或读卡成功。

用户先报告 500 多轮未复现，随后补充已超过 1000 轮，并提供第 1000～1003 轮日志：第 1000 轮完成录像/同步，第 1001、1002 轮 AI、VENC、录像及同步返回成功，完成 STR 恢复，第 1003 轮完成录像/同步并进入休眠。所贴恢复耗时含睡眠约 834～871ms，没有先前约 11 秒的异常恢复。此次至少 1000 轮的基线验证目标已完成，未复现此前 49/226 轮的故障；随后用户才重启并执行手动验证。仍不能单独证明等待不足是根因，也不能用包含休眠的耗时评估高电平或功耗。当前内核留作后续常供电/保留卡状态优化的对照；用户偏好该优化，暂未实现。助手仅更新记录，没有再改源码或编译。

用户重启后执行 scripts/verify_sd_resume.sh，已确认恢复标记；旧脚本的 `dd iflag=direct` 被板上 BusyBox 拒绝，读操作未执行，不是 SD 故障证据。脚本现改为恢复后 sync、`drop_caches=1`、普通 dd 只读 4KiB，并分别报告分支标记与读卡结果。仍使用与两份现有实现完全相同的十条 WDT 命令，完整日志保存在 /tmp/aov_sd_resume_dmesg.txt。用户已在同一次开机的第二次 STR 执行新版脚本，dd 返回 `1+0 records in/out`，脚本报告 `SD read completed successfully`，恢复后读卡验证通过。标记仍为首次 STR 的 71.041166 时间戳，因为 pr_info_once 每次开机只打印一次；不能把旧标记当作第二次初始化的独立跟踪。无需编译，助手仅更新记录。

### SDK 补丁归档（2026-10-27）

按用户要求新增 `ipcamera/patch/`，按 SDK 仓库目录名管理客制化补丁，用于迁移到新版 SDK。当前有效补丁为 [patch/linux_5.10/0001-cv184x-sd-resume-timing-and-error-handling.patch](patch/linux_5.10/0001-cv184x-sd-resume-timing-and-error-handling.patch)，基于 `cd5b7003c5dab3d85a766ccac55842c5624db02b`，完整保存当前 Linux 三文件的 58 行新增、6 行删除。该版已通过超过 1000 轮 AOV 和手动恢复后读卡验证。

管理说明见 [patch/README.md](patch/README.md)，仓库基线、应用/回退和验证记录见 [patch/linux_5.10/README.md](patch/linux_5.10/README.md)；附 `series` 与 `SHA256SUMS`。在 `/tmp` 还原基线验证应用后逐字节匹配当前源码、回退后逐字节匹配原基线，当前 SDK 反向应用检查与 checkpatch（0 errors、0 warnings）通过。本次只归档及更新记录，没有改 SDK 源码、编译或打包。`build` 既有修改未纳入此补丁；旧 `kernel/` 内已撤回策略已移至历史归档。

### 清理旧内核目录和应用安装目录（2026-10-27）

用户指出旧 `kernel/` 和 `install/` 内的内核文件易造成混淆。已核对当前 Makefile/应用诊断流程没有依赖旧内核构建脚本；将原 `ipcamera/kernel/` 完整压缩保存到 `conversation_archive/01a16763-2d09-7f73-96da-cffe0768e01e/retired_sd_kernel/`（开发机历史归档，位于应用仓库之外），核对压缩内容后删除原目录。删除 `ipcamera/install/kernel/`（旧保留卡策略）及 `ipcamera/install/kernel-sd-baseline/`（撤回时旧对照）的 23 个产物文件，共约 24.8MB，保留文件名、大小及 SHA256 作为历史记录。

`ipcamera/install/` 保留 aov_demo、run_aov_debug.sh、collect_aov_diag.sh 和 lib/；应用产物、新 patch 文件及 SDK 顶层当前 boot.spinor 清理前后 SHA256 一致。当前内核产物仍位于 SDK 顶层 `install/soc_cv1842cp_wevb_0015a_spinor/`，本次没有编译、打包或修改 SDK 源码。后续应用安装目录用于应用，SDK 客制化源码补丁统一放在 `patch/<repo>/`。

## 2026-10-27 下班前：后续优先 AOV 功能

用户明确暂缓 SD 常供电下每次 resume 避免重新初始化的优化，后续再继续。当前稳定内核与 patch 保留作对照。用户不满意 ipcamera_aov 的产品完成度，要求用它作硬件参考而非完整设计约束；可借鉴 SigmaStar，也要提出本项目的方案。

用户提出下一阶段重点：AOV 工作模式与产品流程；LOW 录像图像叠加 `AOV MODE` 字样以区分阶段；LOW 与持续唤醒 HIGH 的录像如何保存、共存和回看；真实唤醒源识别及按键模拟 PIR；进一步补足尚未想到的功能。今天用户下班，只要求先思考和记录，明天再一起实现；不要自行修改功能源码、编译、打包或提交新 commit。

初步设计及明天讨论项已保存到 [docs/design/AOV_ROADMAP.md](docs/design/AOV_ROADMAP.md)：周期低帧率留痕、事件高帧率录像、预览保持；编码前的阶段 OSD；按模式分段并用统一时间/事件索引关联；区分真实唤醒源与 AI 等业务触发原因，按键先验证事件流程再验证真实 STR 唤醒。录像实际时间轴/缩时播放、OSD 生效边界和硬件按键接线均待确认，尚未实现。

当前 ipcamera 提交为 `98e8a05d`，已按公司 git-commit-template 修正，未推送。后续用户要求提交时默认读取 `/home/jigang.wang/.claude/skills/git-commit-template/SKILL.md` 及同目录 `git_templates.txt`，使用对齐的公司模板字段。


## 2026-10-28 录像与 OSD 首版（源码完成，待编译和板端验证）

用户授权“先做录像和 OSD”，并询问市面 AOV 录像设计。本项目采用低帧率持续留痕、事件触发正常帧率、分段文件加统一索引的结构。SigmaStar 本地资料是社区总结；本次外网获取失败，不能声称已确认具体厂商的容器/分段实现。用户尚未回答可选播放偏好，已在合理等待后说明默认 LOW 真实时间播放，同时配置支持延时播放。

新增 aov_osd：ARGB1555、288×48 黑底白字，VPSS CHN0 附着 RGN，LOW 显示 AOV MODE、HIGH 显示 NORMAL MODE；AI 子通道不附着。初始化时创建，模式变化时更新，正常 STR 不重建。SBM wrap 兼容性、画布生效和 STR 保持尚待上板。

aov_record 改为 fragmented MP4：session 原子预留、段文件 O_EXCL、按模式/60秒实际时间/64MiB 软上限切段，首帧要求 IDR 和缓存 SPS/PPS；每帧提交片段，成功 trailer/sync/close 才把 .mp4.part 改名为 .mp4。索引记录打开、逐帧、关闭、模式/reason/event，保留 BOOTTIME、REALTIME、播放 PTS、原 VENC PTS 和序号。时间戳是 GetStream 完成时间，不是精确曝光时刻。LOW 每轮同步视频、索引、目录，HIGH 默认1000ms同步；错误保留 part 并停止，收尾失败返回失败状态。容量覆盖/事件保护/自动修复未实现。

HIGH 用8×512KiB FIFO 替换最新帧覆盖，实际长度复制后立即释放SDK码流；溢出/序号断裂清队列等待IDR，会产生可见录像缺口。状态线程暂停业务、排完已复制帧，再协调录像和OSD模式边界，先保存检出人的LOW录像帧再切HIGH。首次LOW与IDR恢复时短暂连续采集，有效录像同步后启用单帧并清理残留队列，再请求下次IDR/STR；正常每轮不重复。LOW在调用之间检查约10秒活动等待上限，不能保证阻塞的ioctl或文件系统调用有该上限。线程创建失败回收已启动线程，RTSP停止前先暂停发送。

重要SDK时钟发现：VI/VPSS输入图像使用osal_gettimeofday（Linux CLOCK_REALTIME），SYS GetCurPTS经BASE_GET_TIMESTAMP调用read_time_us（cost-time 32位计数），不能直接比较。模式边界按输入图像时钟过滤，接受首个IDR后清除；实际VENC传递PTS和OSD首帧必须板端核对。录像LOW播放用包含STR的BOOTTIME，HIGH保留与交付间隔相符的编码PTS，否则回退。

新增脚本 scripts/inspect_aov_record.py：电脑ffprobe检查尺寸、首帧关键帧、递增PTS、索引数量/关键标记、LOW播放时序和未完成文件。已用实际生成的正常/低帧率/延时fragmented MP4以及帧数/PTS/标记/时间倒退/非法路径/不完整尾行案例检查，通过；该媒体由桌面ffmpeg生成，不是C录像模块的产物。C代码只做diff检查、clang-format格式解析、SDK头文件/API/静态库路径和符号依赖核对，没有C编译、链接、打包或板端测试。

使用和验收详见 [docs/AOV_RECORDING.md](docs/AOV_RECORDING.md)，后续顺序先验证模式OSD/独立分段播放/LOW-HIGH-LOW/STR首帧，再进行长循环和异常空间/断电检查。原SD内核补丁及build仓库没有修改；快速恢复继续暂缓。没有新增commit；当前98e8a05d。用户负责编译和部署，后续提交仍用claude的git模板skill。


### 本次用户授权编译与产物更新（2026-10-28）

用户明确要求“编译一下，我要上板验证一下”，已依本次授权使用 SDK ARM musl GCC 11.3 工具链清理并重编全部9个C源文件、链接、strip、make install，最终构建没有警告或错误。新增RECORD_LIBS中的-lz在工具链搜索路径找不到，已修正为显式链接SDK现成libz.a，随后清理重编通过。未重新构建内核或SDK镜像，未上板、未提交。

更新产物 `ipcamera/install/aov_demo`：4666676字节（约4.45MiB），MD5 `00a9b125230a68714d1766a5563389d6`，SHA256 `ff13efb6bc1e4e9363195b3d476ba24c2d5b642a4d865e02cdb1067b056c5229`。ARM EABI5 hard-float/musl；FFmpeg/RGN静态链接，动态依赖仍仅libc.so、libstdc++.so.6、libgcc_s.so.1。已核对源目录和安装目录哈希一致，二进制含AOV MODE/NORMAL MODE及新MP4/队列诊断标记。默认正常STR、OSD开启、300帧启动无人条件、LOW真实时间播放。构建信息 `ipcamera/install/AOV_BUILD_INFO.txt`，日志 `/tmp/aov_record_osd_build_20261028.log`。当前等待用户部署验证；本次编译授权取代此前本轮不编译的约束，不代表板端功能已经验证。


### 首次录像/OSD上板失败与取流兼容修订（2026-10-28）

用户00a9b125版本在启动HIGH第一次取流报告合并校验错误，应用主动停止，尚未进入LOW。补充dmesg显示AI初始化期间编码队列满、丢139帧，随后应用退出、编码线程结束；这种初始化积压在旧版已有记录，不能独立确认OSD故障，也不能确认具体是空pack、超512KiB、时间戳或释放失败。首版合并错误信息不足，旧版对超512KiB会跳过、新版改为停止，属于本次应用路径/错误策略变化。

修正：aov_record_stream_size独立校验/测量；零字节pack不要求有效地址，空流不当成损坏；HIGH FIFO改为8个精确长度所有权缓冲（每帧上限2MiB），避免固定512KiB截限，生产/消费/溢出/切换/停止都有释放路径。pipeline清零输入pack并至少分配2个（Linux ioctl会copy_from_user两个），GetStream零pack返回重试，Release打印原始错误。前三个有效流打印seq/packs/bytes/pts，失败分别输出size_ret/stamp_ret/copy_ret/release_ret。没有撤销非空地址、offset、总大小和释放校验。

实际copy/size与状态机队列代码的主机注入案例通过ASan/UBSan：带偏移+零pack拼接、空返回、700KiB完整帧、FIFO溢出IDR恢复、写后/退出清理、超2MiB及释放失败。LSan受工具ptrace环境限制，未通过泄漏检测。修订已ARM清理重编/链接/strip/install，无警告错误；新MD5 `c03b9d635666d93f2fb5c9ff1b025e19`，SHA256 `db7210247d217b869cf5e4b0369d0337b25c4d92a07f1a3be52d31d6d1a112cc`，4666676字节。产物ipcamera/install/aov_demo，日志/tmp/aov_stream_compat_build_20261028.log。旧MD5 00a9b125版本为失败历史。当前故障具体分支尚未确认，修订待用户板端复测；没有改内核、没有提交。


### HIGH 录像溢出、码控下发与时间戳修订（2026-10-28，当前续接点）

用户后续日志：成功取流，前三帧约 1.10/1.01/1.01MB；HIGH 8 槽队列反复溢出，启动 300 个 AI 帧期间只录 42 帧，出现 movenc duration=-1 / pts has no value，最后停留于 AOV MODE 字样。取流已成功，不可描述为 SDK GetStream 本身失败；上一版录像仍不合格。旧 HIGH 超 512KiB 默默跳过、消费慢时覆盖为最新帧，之前 LOW 1000 轮只能证明低帧率循环基线，不能证明 HIGH 全帧录像正常。用户询问原因后已解释并明确让继续。

源码依据：CreateChn 只设置公开 RC 默认值；enc_impl 的 QP 上下限没有 SetRcParam 下发时仍为零。补齐 Get/SetRcParam，在 StartRecvFrame 前设 first QP=35、I/P QP=20..51、Iprop=1..10，保留其他取得的默认参数，NORMALP IP delta=2。异常大帧很可能由这一遗漏导致，板端实际码率尚未验证，不宣称已确认解决。每 60 帧新增平均/峰值字节诊断，仍保留前三帧诊断。

在线 VPSS 时间戳秒乘微秒无 64 位 cast，用户 PTS 符合 CLOCK_REALTIME 微秒低32位（1607775132 秒低32=1369382656，与用户首帧1370163574相差约0.78秒）。模式过滤之前错误比较低32位与全epoch，会导致 LOW 一直丢帧，现按 PTS 宽度用模差/64位比较。模差仅用于短模式边界；SYS GetCurPTS 不可替代。

HIGH 时间线累加微秒间隔、处理回绕；零值/重置/异常间隔按序号帧率补一个区间并诊断，不再在积压时来回切绝对时钟。LOW 用BOOTTIME。HIGH 批量封片，按写入时 BOOTTIME 每1000ms持久化；累计输入1MiB先封片以限制muxer内存（软上限加当前一帧）。LOW每轮同步完整片段。FFmpeg封片后用frag_discont保留新片段PTS/DTS；未知尾帧时长只留1ms，避免固定33ms/1s覆盖下一帧的timestamp，文件结束于最后帧PTS+1ms。

真实 C 录像模块的主机 ASan/UBSan 回归已通过（非先前单纯CLI造MP4）：tests/run_record_mux_tests.py 用libx264 fixture，覆盖32位回绕、64位、交付积压、PTS重置、LOW真实/延时、NORMAL→LOW→NORMAL→LOW事件/段索引、LOW同步后未写trailer的.part。各HIGH300帧无丢失，仅10～11个moof；LOW6帧6片段均可读；ffprobe核对PTS=DTS、索引、IDR和数量，ffmpeg可解码，无C muxer警告。源流copy/FIFO注入回归也通过；不含LSan，不替代板端编码/SD/OSD/STR验证。日志/tmp/aov_record_mux_regression_20261028.log，产物/tmp/aov-record-regression-6aujhvtw。

已ARM clean重编9个源码、链接strip/install，无warning/error。当前install/aov_demo为4666676字节，MD5 8568453ab17d9d0f502fd8aefb1467a9，SHA256 da6dd3c2e4df266e3e351721f10c31d866db3d70a00fcf6fcd1749c7a1d02d60。构建日志/tmp/aov_record_rc_timing_build_20261028.log，构建信息install/AOV_BUILD_INFO.txt。待用户上板确认VENC RC applied、平均/峰值帧长、无持续溢出和MP4警告、LOW首帧/STR以及OSD画面和实际文件播放。未改Linux/SDK build，未新增commit，SD快速恢复优化继续暂缓。


### 当前版本首次上板反馈（2026-10-28）

用户日志确认执行 VENC RC applied。前三帧19327/708/10427字节；每60帧平均9018、8781、8630、8556、8530字节，30fps下约2.16→2.05Mbps，与2048kbps配置相符；峰值约107KiB以内。此前连续约1MiB帧问题在本次启动HIGH样本中未再出现，有力支持遗漏SetRcParam的源码诊断，但未验证其他场景/时长。

HIGH正常段关闭时302帧（此前42帧），与300个AI帧启动条件不要求一一相等，两线程独立。成功切LOW并打开000002_aov.mp4.part；第1～10个LOW处理均record=0、release=0并同步后进入STR，第1～9次STR恢复已见日志，第10次只有进入休眠，没有后续恢复。普通循环未重复切AOV模式；elapsed约890～892ms含睡眠，console drain约12ms。未见本段日志中的SD错误、持续HIGH溢出或movenc警告。OSD API日志正确，不代表画面字样或跨STR效果已经验证。

仍有启动时一次queued=8 seq=9溢出并IDR恢复，以及一次non-progressing/reset VENC PTS回退。这说明启动有录像丢帧/时间推算，不能记为无丢帧验收通过。初始化编码积压快速排出是溢出的合理待查假设；回退可能由零/不递增/大于2秒间隔触发，日志未记录具体PTS/seq，不能独立确认实际时钟重置。后续单独排查，不为这次短期成功删除诊断或继续扩队列。

当前建议先正常退出收尾MP4，验证NORMAL MODE/AOV MODE画面、LOW约一秒一帧的实际回放、有人→HIGH→无人→LOW模式往返和分段共存，再继续长循环。没有收到录像文件或index，板端MP4解码/OSD/实际时间线尚未验收；没有源码修改、重新编译或新增commit。


### 用户录像压缩包核对（2026-10-28）

用户提供SDK根目录session_207_80267912960_0.zip，并询问为何000002/000003同为aov仍切文件。实际解包到/tmp/aov-board-recording-x8zh6cko/session_207_80267912960_0，共6个完整MP4与index，无.part。check脚本通过；6文件均1920x1080 H264，ffprobe完整解码计数与index/close一致，ffmpeg完整解码无错误。段号/帧数/播放时长：1 normal 302/10.334s，2 aov 61/60.240s，3 aov 9/8.000s，4 normal 463/15.417s，5 aov 29/27.401s，6 normal 498/16.567s。索引PTS与MP4一致且PTS=DTS。

000002大小5731808字节（约5.47MiB），首尾BOOTTIME跨度60.239s，远不到64MiB；与源码时长阈值和下个IDR切段一致。因此000002/000003是同一LOW阶段按60s切开的连续片段；000003后reason=person进入000004 normal event1。000005再次无目标LOW，000006再次person event2。当前index未显式记录rotation cause，以上结合时长/大小/源码判断。

OSD重要实际缺陷：截取并查看6文件首尾的左上角，1 normal首帧无字样、末帧NORMAL；2 aov首帧仍NORMAL、末帧AOV；3 aov首末均AOV；4 normal首帧仍AOV、末帧NORMAL；5 aov首帧仍NORMAL、末帧AOV；6 normal首帧仍AOV、末帧NORMAL。正常循环后有正确OSD，但模式切换首帧边界不正确，不能记为OSD完整验收通过。拼图/tmp/aov-board-recording-x8zh6cko/osd_first_last_grid.png。首帧时间过滤并未保证RGN更新生效，需要继续设计硬件画布生效/管线边界；不能凭API成功宣称已解决，也不能仅任意等待或扩大队列。

启动索引seq0→seq10缺9帧，与日志一次启动FIFO溢出相符；seq10 VENC PTS比seq0相差约5秒，超过代码2秒阈值，触发了序号时间回退。后两个事件HIGH段内部序号连续。LOW段2和5在首次进入单帧清理后分别有2个序号缺口，与已记录的进入LOW丢弃2个过渡流相符。本次LOW的ffprobe avg_frame_rate显示1000/1（1ms片段样本时长导致的统计），实际帧PTS间隔约1s、播放跨度匹配BOOTTIME；播放器兼容性/帧率元数据仍需注意。没有改应用源码或重编，仅检查文件并记录发现。


### AOV产品录像管理讨论：预分配文件池（2026-10-28）

用户观察竞品SD上预先存在多个满尺寸大文件，录像向其中写入，询问与App回放关系。解释为符合预分配文件池/循环录像的典型外观，但无竞品样本，不能确认厂商/格式，也不能把大文件逻辑长度视为有效录像量或真实物理分配。主要收益是减少文件分配/删除与碎片、元数据操作和写延迟波动；App通过时间/事件索引获得回放能力，文件池本身不等于回放索引。

建议目标为物理固定文件池+逻辑录像块+时间/事件索引：LOW/HIGH可共处一物理文件，逻辑边界保留模式、实际时间和IDR入口；App按时间查文件号/偏移，连续呈现，导出标准MP4。循环覆盖最旧未保护且未被读取占用数据，使用代次防旧索引误读覆盖内容，需掉电恢复和预留工作空间。LOW小量追加/提交/同步，HIGH顺序批写。真正预分配需要核对FAT等文件系统支持，ftruncate不保证分配；不能据文件系统连续推断SD内部连续或保证功耗/掉电安全。

分步建议记录到AOV_ROADMAP.md：先修OSD首帧和LOW元数据兼容性，再完善当前MP4的容量回收/跨开机索引/恢复/时间查询，存储后端随后可换预分配池；不强制私有格式。用户尚未确认新方案、实现顺序或池参数，当前仅讨论与记录，没有更改C源码、重编、格式化SD或覆盖录像。

### 第一优先级实现（2026-10-28）

用户明确“好的 先做第一项”，范围为模式/启动首帧 OSD、LOW 回放 duration/FPS、启动积压与误导 PTS 回退，随后编译供用户上板。未授权新的 commit、循环删除或 SD 文件池；SD 快速 resume 优化继续暂缓。

源码依据：RGN SetBitMap 更新 VPSS 通道 rgn_cfg；vpss_online_prepare 和 vpss_online_full_job 提前复制画布配置到 job->cfg，故仅按更新后的采集时间过滤仍可能保留旧字样。现于 VI 通道初始化后 gate 输入，VPSS/VENC 只创建不启动，服务就绪才准备任务并开始编码。每次模式边界暂停工人、排复制队列、gate/drain、StopGrp、更新 OSD、StartGrp、请求 IDR、恢复连续输入。普通 LOW 循环不重复 VPSS 重建；首次 LOW 仍写好一帧才进入单帧并 STR。边界过滤期间保留参数集，过滤掉旧 IDR 时重请求，首个有效 IDR 日志可确认控制流程。VPSS/SBM 重启硬件效果必须上板核对。

新增 aov_mp4_timing：同步封片后只定位/改写尾帧四字节时长，尾帧先按配置 1000ms/33ms 发布；下帧到来后改为实际 PTS 差。movenc 内部保留最小尾时长避免其 frag_discont 前置重叠校验，磁盘不再是每个 LOW 样本 1ms。总时长包含配置尾帧估计，六帧 0..5s 为 6s/1fps；不是声称最后一帧后又真的休眠一秒。解析有箱体/样本数检查，不动尺寸、偏移、码流；未知结构失败停止保留 .part。此方案有尾字段定位小写入，真实 SD 时延及断电行为尚待验证。HIGH 长间隔结合 BOOTTIME/REALTIME 判别，不把所有超过 2s 的间隔压缩；真实异常日志输出前后 PTS/序号和交付间隔。

持久化测试位于 tests/：13 组实际 C 录像模块 H.264 输入通过 ASan/UBSan，包括32/64位、积压、复位、5s真实间断、1ms短间隔、校时、LOW变间隔/1秒/延时、混合模式、未收尾1/6帧。逐样本 duration、FPS、PTS/DTS、索引、IDR 与完整解码通过；普通1秒 LOW 六帧为 6.000s、avg_frame_rate=1/1。另有真实 state/OSD 配模拟在线任务、取流/FIFO/旧 IDR 参数保留，以及 MP4 畸形长度和字段隔离测试。LSan 未启用；主机模拟不替代板端。日志 /tmp/aov_priority1_mux_20261028.log；人工模式边界测试日志 /tmp/aov_priority1_boundary_20261028.log。

ARM 清理重编与最终依赖重编无警告，install/aov_demo 4670772 字节，MD5 71f0a8b221b0d09b8564acf1fd097da3，SHA256 e7b81ed4e75626492b582f0e71b4c6d59664191c2765d9a391103b928077a889；构建日志 /tmp/aov_priority1_build_20261028.log，manifest install/AOV_BUILD_INFO.txt。上板重点：启动无 FIFO 溢出/正常 PTS 回退，NORMAL→AOV→NORMAL→AOV 每段首帧字样正确，LOW 时长/FPS 合理，随后长循环。没有更新内核、SDK 镜像或新增 commit。

### 第一项短时上板验收通过：session_478（2026-10-28）

用户上传SDK根目录session_478_7317405995040_0.zip，安全解包到/tmp/aov-board-478-uroj2qk6/session_478_7317405995040_0。含7个收尾MP4与index，无运行日志/二进制MD5；index有sample_timing=next_pts_nominal_tail新实现标记。共有2188帧，段序normal/aov/normal/aov/normal/aov/normal，person事件1/2/3。

各段首尾OSD经截图人工核对全部正确；3个LOW段全部121个画面又按真实渲染字形/灰度阈值核对，AOV MODE模板像素零差异。7段均1920x1080 H264，完整解码无错误，MP4/index帧数、IDR、PTS=DTS一致；直接解析moof/trun，所有样本时长与下帧PTS差一致，尾帧LOW1000ms、NORMAL33ms。段号/帧数/时长秒/fps：1 normal303/10.099/30.003；2 aov53/52.713/1.005；3 normal573/19.099/30.002；4 aov50/49.433/1.011；5 normal609/20.299/30.001；6 aov18/18.200/0.989；7 normal582/19.399/30.002。普通LOW间隔中位1000ms。

启动seq0..302连续，后续NORMAL seq361..933、989..1597、1621..2202连续，媒体PTS与VENC原始增量匹配，没有旧版seq0→10的9帧缺口或异常5秒跳跃。没有日志，不能直接认定运行时从未打印错误/回退。LOW入口仍有305→309、936→940、1600→1604的3帧清理；各段其余序号连续，符合进入单帧时排空策略，不能宣称全阶段零丢帧。

本次约188秒、121个LOW样本，属于第一项短时验收通过；长STR循环、60s连续LOW切段、容量/拔卡/断电与功耗另验。LOW尾帧1000ms估计，而下一NORMAL开始通常距最后LOW帧仅226～227ms；未来App跨段时间轴必须依据索引裁剪尾边界，不能直接拼接整段文件时长。暂不扩大本次修订范围。验收数据、序号检查及首尾图持久化于validation/2026-10-28-session_478/；没有改C源码/重编/commit，SD快速resume继续暂缓。

### 最新任务：提交阶段成果，优先按键唤醒（2026-10-28）

用户明确录像逻辑先到这里，后续再做，当前希望接入按键唤醒并检测具体唤醒源；在开发前先提交录像/OSD 阶段成果。按既有 Claude git-commit-template skill 的公司模板提交本应用源码、测试、文档和短时验收记录，不提交生成物或原始录像。用户计划今晚长循环压测，不能把 session_478 的短时验收记为新版本已通过千轮。

下一步核对 CV184X 的 RTC/PM 唤醒锁存、固件清除顺序与实际板上按键接线。现有 aov_platform_get_wakeup_source 只看恢复后的 PIR 电平，否则默认 TIMER，不能作为真实来源证明，也无法保证短脉冲不漏报。按键引脚和有效电平尚未提供，不猜 GPIO 356；保留当前 SD 内核补丁，SD 快速恢复及录像容量/循环覆盖/跨启动恢复继续暂缓。

## 2026-10-28 BUTTON1 / 实际唤醒来源接入应用

用户授权继续独立脚本之后的下一步。新增aov_wakeup纯逻辑（RTC state9/使能匹配、低有效bit19、REQ bit30与WDT子状态、同时/UNKNOWN来源；WDT周期；按键去抖与一次消费）。平台改为/dev/mem mmap寄存器、BUTTON1 mux/latch/下降沿及mask50，恢复先保存reason/wkint/WDT_STATUS/mask，再停WDT；失败/按键取消的STR使旧缓存失效。单状态线程取记录一次，BUTTON包括混合来源进入HIGH，沿用已有OSD/IDR/MP4边界、reason=button。PIR仅可选电平业务事件，默认关闭，不冒充来源。

应用每次STR前重设WDT（1000ms -> TORR0/TOC4000），覆盖脚本TORR44/16秒；打开clk_wdt后写配置，重载；醒着/HIGH gate bit26，EOI在证据保存后。LOW周期变为配置STR间隔+帧/AI/写卡时间，通常>1s，非严格1fps，录像仍按BOOTTIME实际时间。5ms轮询RTC_DEBUG0 bit4、20ms软件去抖，按键事件仅消费一次；RTC按键与醒着事件去重，按住保持HIGH，松开后有效无人5秒回LOW；HIGH重按仅延长，不额外切段。启动300帧条件也不提前结束按键保持。UART排空后复查按键，取消时只重试STR，不重取已保存的LOW单帧；STR错误停止。

主机ASan/UBSan新增来源/去抖/周期、真实platform内存寄存器STR（四次板值+混合、继承16秒覆盖、mask高字段/无关位保留、缓存消费、失败/取消），扩展真实state/OSD测试覆盖BUTTON切HIGH/reason/重触发/有效无人计时。原13组C H.264/MP4回归、FIFO/输入/IDR及尾帧字段隔离全部通过；日志/tmp/aov_button_integration_tests_20261028.log，产物/tmp/aov-record-regression-ihtqbxyh。平台纯逻辑-Wall/-Wextra/-Werror语法与diff检查通过。

ARM make -j4 install通过，无编译/链接警告；新install/aov_demo 4674932字节，MD5 46e865ca005e46e11bdb6fdb76b2d258，SHA256 e86a06b68537c06ede75010de24a430198d6de249939ed3ccd93e06bcd727fac；构建日志/tmp/aov_button_integration_build_20261028.log，manifest install/AOV_BUILD_INFO.txt。应用接入未上板，不沿用旧session_478验收或早期1000轮结果宣称新版通过。

实时RTC_DEBUG0 bit4来自用户HTML参考、尚未在本板证明；启动松开应live level1，若0先停止反馈raw值。内核冻结至RTC真正STR之间完整短脉冲仍有窗口，未加kernel IRQ/wakeup_count；长按硬件复位策略未改。用户需要板测TIMER数轮、STR早/延迟短按、HIGH重触发、松开无人回LOW及录像OSD/reason。步骤见AOV_BUTTON_WAKEUP.md。应用未commit（本次未要求），录像管理和SD快速恢复继续暂缓，未改SDK仓库。

### 2026-10-28 WDT归位策略确认与收敛

用户确认BUTTON提前唤醒后要将WDT归位；这不是BUTTON导致周期配置失效。实现已改为应用初始化时开启WDT时钟、配置TORR/TOC与模式一次（覆盖脚本16秒残留），随即门控停止。每次实际STR前恢复时钟、核对原周期、清中断、CRR写76重载完整周期，不重复写周期/模式。每次成功恢复先保存RTC/wkint/WDT证据再门控停止/EOI，HIGH不继续计数。周期被外部改动时拒绝STR并停止WDT，不静默沿用错误周期。帧间隔仍为STR定时+处理时间，录像、BUTTON事件语义未变。

新增测试断言初始化已覆盖TORR44、每轮重载、外部周期变更拒绝/缓存失效/时钟停止。focused wakeup/platform测试用-Wall/-Wextra/-Werror及ASan/UBSan通过，日志/tmp/aov_wdt_lifecycle_tests_20261028.log，产物/tmp/aov-wdt-lifecycle-ujcxb9h9；未无必要地重跑已通过且未涉及的13组mux测试。ARM依赖重编install成功，无编译/链接警告；日志/tmp/aov_wdt_lifecycle_build_20261028.log。新install/aov_demo 4674932字节，MD5 871c98c415cae6f8d18b565c7bbf99de，SHA256 0d418599fe835ca41a6c947d0e700c1a0fd309c18ec2e67bdd67f4674827b032，manifest已更新。仍待上板验证RTC实时输入与BUTTON/LOW往返；无新commit请求，未改SDK。

### 2026-10-28 按键实验周期改为5秒

用户要求留出按键操作窗口，将默认wakeup_interval_ms改5000。WDT一次配置/每次STR重载策略继续使用，5000ms转换为TORR11/TOCa000；LOW实际帧间隔另含帧/AI/写卡时间，MP4未知尾帧按5秒估计。平台测试补验5秒设置/重载，原1秒生命周期及录像回归fixture显式固定1000ms，避免绑定应用实验默认值。完整新增wake/platform/state与原13组MP4 ASan/UBSan回归通过；日志/tmp/aov_button_5s_tests_20261028.log，产物/tmp/aov-record-regression-5l4q3pih。ARM依赖重编/install无警告，日志/tmp/aov_button_5s_build_20261028.log；新install/aov_demo 4674932字节，MD5 06de45dcfef104e15f80b7fe4109369e，SHA256 b44671bf4064d4fb991198ead8061e453a227cc19906738a7187d08839c73cc9。manifest及AOV_BUTTON_WAKEUP说明已更新；未上板或commit，未改SDK。

## 2026-10-28 session_218 BUTTON应用首次板端日志复核

用户提交启动至LOW cycle13以及cycle18..26/27待STR的应用串口日志。启动配置5000ms/TORR11/TOCa000/mask50，BUTTON1松开实时level1/raw380e585c，正常进入HIGH等待300帧无人，启动normal段303帧。贴出日志的BUTTON周期5/8/11/22均reason00010009、wkint0/WDT0，进入HIGH/NORMAL MODE，接受新IDR并打开normal段；对应定时来源reason40090009/wkint40/WDT1。前三次事件normal段各153帧，约5.1s，无人5003～5004ms回LOW；之后TIMER继续有效。cycle22后normal段000009连续636帧，出现8次while-awake BUTTON retrigger但未切模式段，随后无人5003ms回LOW，cycle23再次TIMER5042ms、24/25/26仍TIMER。重复事件是否对应8次真实短按已向用户异步询问；尚未确认，不直接把单次消费/防抖列为板端通过。

日志中释放、录像、同步返回0，未出现record queue overflow/sequence gap/错误停止。模式边界清理1～4个过渡流是既有策略，不算normal内部队列溢出。启动Grp not yet started提示可由首次mode boundary的非阻塞检测帧排空触发；初始化VPSS尚未StartGrp，之后出流正常，本次不修改代码。OSD仅日志标签切换及MP4正常开关得到验证；用户尚未提供本次录像文件/index或板端MD5，不认定视觉OSD、索引reason或长压测已经通过。

TIMER STR elapsed测量约4.48～5.89s（常见4.89s/5.89s相差约1s），不能当精确硬件5s或resume耗时。程序使用CLOCK_BOOTTIME；cv184x RTC read_time仅读取秒寄存器，Linux rtc/class.c有秒级睡眠补时及漂移补偿，可能解释测量跳秒，实际路径与外部串口计时待隔离。不据此断定WDT失效，也不改周期补偿。该串口日志支持BUTTON→HIGH→无人LOW→TIMER应用往返短测通过；HIGH重复按/按住/临界窗口需对照实际操作。没有C源码改动、重编/新commit/SDK变动。

## 2026-10-28 session_218 ZIP录像验收

用户上传session_218_194312382320_0.zip，SHA256 11ab0d105336243b3f269ba192e65a539561b42650ff1e8006e633b2b08e6586。安全解包/tmp/aov-board-218-32_6_m85。15个已收尾MP4/index，共1716帧（NORMAL1659/AOV57），约341.910秒索引跨度；配置5000ms、HIGH30fps。实际首包NAL5 IDR/SPS/PPS、完整解码、索引/PTS=DTS、每样本duration全部通过。1716个OSD区域逐帧与字形模板匹配，不匹配率0；包括全部57LOW帧。NORMAL全部段内seq连续，启动303帧；000009_normal重触发期间636帧/21.199s/同event4，6个button原因NORMAL入口均记录正确。真实用户按键次数尚未回复，不能仅录像证明重复事件没有误报。

连续AOV000010/11/12同reasonno_target/event4，跨段seq连续，真实LOW60秒软限自动切段通过，播放67.333/67.999/41秒。LOW5秒估计尾帧在BUTTON提前唤醒时与下一NORMAL索引重叠0.805～3.773秒，需未来App回放裁剪，已知策略限制本次不改。NORMAL→LOW边界约0.24～0.31秒；首次LOW过渡流清3～4帧保留。最后normal15已正常收尾3.599s，无退出日志不推断原因。附件无完整应用日志/板端MD5，短时验收不替代长压测或硬件定时测量。

报告/指标/首末图保存ipcamera/validation/2026-10-28-session_218/；分析日志/tmp/aov_board_218_media_checks.txt，脚本/tmp/review_aov_218.py，复核helper用项目existing inspect及MP4 box parser。未改应用C/SDK/编译/commit，录像后续管理及SD快速恢复继续暂缓。

## 2026-10-28 普通 TIMER 保持 WDT 周期与 fd 压测

用户再次讨论每轮写卡后重载，明确授权“合理，这样改吧”，要求普通 TIMER 不再重载，BUTTON/进入 HIGH 时归位暂停、下一 LOW 首次 STR 重启；并询问 BUTTON 后不停 WDT 与夜间文件/fd 风险。此记录替代前文每轮恢复停住/每次 STR kick 的生命周期说明，默认周期仍5000ms。

`aov_platform.c` 用状态控制线程拥有的 running 标记：初始化配置 TORR11/TOCa000/模式一次后停住；首次 LOW STR 启动时恢复时钟、EOI、CRR76。纯 TIMER 返回先保存硬件证据，随后只 EOI 清中断，硬件超时自动重载的倒计时穿过帧/AI/写卡及下一次 STR，普通轮不写 CRR。BUTTON/同时/未知返回停止 WDT；`switch_to_high_fps()` 在模式准备前显式暂停，覆盖 AI/醒着时按键/启动路径。HIGH→LOW 首次 STR 重启完整周期。STR 失败/被按键取消仍停 WDT/丢弃旧来源。周期被外部改变或下一 IRQ 已在 LOW 处理时到来，拒绝 STR 并停应用；超周期日志 `WDT expired again before STR; LOW processing exceeded its interval`，不会静默重载掩盖漏周期。

依据 Mars3 WatchDog 章节：到零产生中断并在下一计数时钟自动重载；第二次到期仍未清中断则请求 WDT_SYS_RST。当前 HIGH 不需要这一唤醒计数器，也没有常驻 WDT 中断处理，暂停避免额外超时/可能复位请求；最终复位路由仍取决固件。新策略只去掉处理时间带来的主动延长，真实硬件计数/固件与 RTC 秒级睡眠补时未隔离，不能承诺严格5秒曝光。

新增 `tests/record_fd_test.c`，集成完整回归。真实 C 录像模块创建1000个MP4分段/20个session（模式切换与时间切段各500个分段），逐次检查 `/proc/self/fd`：主机基线3，录制6，切模式旧视频关闭后5，关闭session回3；模拟 ENOSPC 片段写入失败后所有录像fd关闭，下一session重新初始化通过。录像长期仅保留当前MP4、自定义AVIO复用视频fd、索引及目录共3fd；已关闭文件不占fd，完整SDK/RTSP仍需板端观察。当前无容量回收/循环覆盖，持续HIGH2048kbps视频负载约0.9GB/小时，卡满停止并保留part；用户今晚准备长循环。

完整 ASan/UBSan 检查与原13组真实 H264/MP4/OSD/队列/时间回归通过，日志 `/tmp/aov_wdt_periodic_tests_20261028.log`，产物 `/tmp/aov-record-regression-xqz_pgqo`。WDT与状态 focused -Wall/-Wextra/-Werror 检查通过，连续 TIMER 不写 CRR、BUTTON暂停/重启与超周期拒绝均已模拟验证；实际板端待用户复测。ARM编译/install成功、无编译/链接警告，日志 `/tmp/aov_wdt_periodic_build_20261028.log`；新版4674932字节，MD5 `d2d715434983e0fa2639f521cf3c5b6c`，SHA256 `abeab4c8aa7d8554977da26aebcb1d4964c8952c29f80ef83aabe7aad99fff6e`。构建manifest与按键说明/路线图更新；首次STR日志counter=start，普通TIMER后continue，从HIGH回来首次又start。没有新commit请求，未改SDK/录像产品逻辑/SD快速恢复。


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

## 2026-10-29 活跃时间预算与后续顺序

用户要求模拟1秒一次LOW休眠唤醒时活跃窗口能否在100ms内。用其当前板端相邻MCLK恢复点的内核时间戳差估计Linux活跃部分，普通轮次约149.975ms，所选当前样本最大168.207ms；假设1秒实际唤醒周期且每轮处理成本不变，对应约15%～16.8%活跃占比。不是电气高电平脉宽实测，也不是功耗数据，样本不能建立最坏延迟保证。首次LOW/IDR恢复的编码流排空另有100ms空队列等待；普通LOW没有HIGH分支的100ms固定轮询等待。分析脚本、输入与报告在validation/2026-10-29-active-budget/，未改应用周期或增加性能埋点。

用户随后明确将缩短唤醒持续时间和功耗优化留到后续专门研究，当前默认5秒不变，SD快速恢复和录像管理继续暂缓。已更新AOV_ROADMAP；建议先归档并提交按键/WDT阶段，再验证真实人形检测触发完整LOW→HIGH→LOW闭环，之后复核历史RTSP拉流问题并补预览保持。当前日志主要为无人/按键路径，尚无完整真实人员触发实测记录；推荐顺序未当成已授权的新实现。本轮只更新文档，未修改应用/SDK、编译或commit。

## 2026-10-29 按键/WDT阶段提交与录像工作范围

用户明确授权先提交按键/WDT阶段；同时确认人员检测触发已经板测可用，不再安排重复验证。RTSP/预览保持暂不做；功耗和SD快速恢复继续留待后续。提交后转入录像研究与完善，按此前讨论的预分配大文件方向，使LOW/HIGH写在同一物理大文件里，以逻辑边界和时间索引区分阶段。已异步确认用户希望固定大小文件池还是每次启动单个增长文件，整理提交期间不依赖该回复。

此次阶段归档包含BUTTON1独立验证脚本、真实来源识别与按键去抖/保持、WDT初始化配置一次/纯TIMER续计/HIGH暂停/LOW首轮重启、主机回归和session_218验收记录。保留默认5秒实验周期，仅修正配置注释和过时的板测状态说明。既有ARM构建、ASan/UBSan回归和1000分段fd检查通过；最新板端片段累计成功resume9151次，不扩展为整夜录像全部通过。人员触发按用户确认记录，未提供新的人员测试附件。完整夜间结果、实物重复次数/按住/休眠边界与ISP空事件仍保留已知限制。此阶段提交不含录像存储重构或SDK修改。

按公司git-commit-template技能提交成功：`30f525e6` `[fix](aov_demo): 接入 BUTTON1 双唤醒并完善 WDT 周期管理`，Change-Id `Id2bc8563c83e9ad0c4300c2cff33fc4bd4042f1e`。28文件包含验收与活跃时间分析，无生成二进制/原始录像/SDK；提交后工作区干净，无push。唯一源码收尾修改是WDT配置注释，行为与此前通过检查的二进制一致，没有重复构建。

提交后按文件池推荐假设开展录像研究，异步问题尚未回复，不把固定容量选择记为用户明确确认。新增research/record_pool/pool_prototype.py、verify_prototype.py、README.md和proof_results.json。实际session_218媒体总19513391字节；15个完整逻辑MP4及索引共装入1个32MiB池文件（真实分配33554432字节，有效范围19808256）。全部导出SHA256/索引一致、1716帧完整解码通过；逐帧时间查询定位逻辑块和前一个IDR通过，查询裁剪BUTTON后LOW估计尾帧且越界返回空。8MiB时容量换3文件、强制顺序写零预分配、无提交/损坏最后块保留前14块、容量不足拒绝通过。日志/tmp/aov_pool_proof_20261029.log；媒体产物/tmp/aov-pool-proof-z32zea3k；新增边界查询focused复核结果纳入proof_results.json。

原型只是电脑端导入已完成MP4，不是流式接入或循环覆盖，不证明功耗/SD时延或真实断电安全；应用仍为30f525e6的分段MP4后端。报告具体指出AVIO逻辑偏移/AVSEEK_SIZE、共享fd所有权、逻辑模式边界、每轮fragment提交、已同步尾duration回改与校验冲突，以及generation/跨启动恢复；建议先接直接写入池与导出，再容量轮换/恢复，最后覆盖与回放占用保护。未修改应用/SDK、编译或操作板端SD；研究及最新文档保持独立未提交。

## 2026-10-29 用户改为简化Demo录像

用户明确要求撤回刚接入但未提交的单文件录像，保留分文件便于客户快速出原型；默认改1秒一帧、文件用1fps/30fps后缀、40M大小再切、LOW先攒30帧编码数据到内存再落卡（帧数可调）。授权直接实施，不需要再次确认。已从30f525e6恢复原分段MP4/v1索引和检查器，移除aov_record_store、专用导出工具及单文件测试/说明；此前research/record_pool离线研究保留但暂缓应用接入。没有撤销BUTTON1/WDT、OSD或修改SDK。

配置wakeup_interval_ms=1000、record_segment_seconds=0、record_segment_mb=40（MiB）、record_low_batch_frames=30；HIGH仍30fps/sync1000ms，无人超时仍5000ms。LOW以1000/间隔命名，非整数如0.2fps；表示目标采样帧率而非实测平均或缩时播放帧率。模式/参数集变化仍切段，大小等下个IDR为软上限。LOW编码字节和原始stamp自有堆节点跨STR缓存，队列含元数据上限8MiB，达到帧数/内存容量、模式变化、参数集变化、正常退出时送入旧muxer并同步；状态线程不再每帧强制flush，日志显示RAM待写帧数。视频/索引在前29帧没有写入，首次LOW文件延迟到实际落卡才创建；SDK帧及时释放。突然掉电/崩溃丢未落卡一批，默认约30秒；批量写卡超1秒仍可能触发原WDT超周期诊断，需上板验证，无新功耗承诺。

新版主机原13组媒体回归与7组RAM专项、wake/platform/state/OSD/FIFO/input/MP4边界全部ASan/UBSan通过（不含LSan）。RAM专项证明前29帧不创建LOW视频且索引不变，后续批次间视频/索引也不变；120帧超过60s仍1文件；模式/退出补写、参数集变化隔离、崩溃留下30帧并丢RAM5帧、2MiB合法filler触发8MiB提前落卡和40MiB下个IDR切段、5秒/0.2fps与25fps/4帧批次、ENOSPC清理/重新初始化均通过。原1000真实分段/20sessions fd基线3、录像最多6、退出3。日志/tmp/aov_segment_batch_tests_20261029.log，产物/tmp/aov-record-regression-1exaauq5，持久报告validation/2026-10-29-record-batch/README.md。ARM make -j4 install无警告错误，install/aov_demo 4674932字节，MD5 a867600ed8ba74f0fb0e829e2463f649，SHA256 fa491b2c79375ba441814525ffdebf088f785289c6ba1de72b39e8124d667cdf；manifest和安装检查器已更新，日志/tmp/aov_segment_batch_build_20261029.log。未部署/改SDK/提交新commit，旧板测不能替代本次1s RAM批量验收。

## 2026-10-29 RTSP暂时禁用

用户指出启动停在AOV_RECORD session日志后几秒。源码调用顺序和实际ARM库反汇编确认后续CVI_RTSP_CreateSession→rtspURL→ourIPAddress，存在5秒组播回环select等待、失败后hostname路径；旧日志URL0.0.0.0，未实测细分耗时。用户一度要求缩短等待，应用层IPv4/临时ReceivingInterfaceAddr修改刚写入后，用户明确取消这条路线：先注释RTSP，后续参考ipcamera_aov实现。因此恢复src/aov_rtsp.c的原实现，不继续地址探测修复。

新增集中编译开关AOV_ENABLE_RTSP=0，原aov_rtsp实现及main初始化/清理/URL、状态HIGH/LOW启停与发流路径编译关闭，main显示RTSP: disabled；不改SDK库，不运行RTSP网络探测。main错误清理合并到err_record，状态模式/录像/WDT保留。相关模式边界测试核对BUTTON仍切HIGH、OSD/计时正确且RTSP启动数0，FIFO测试断言不调用RTSP状态查询。focused ASan/UBSan通过，/tmp/aov_disable_rtsp_tests_20261029.log，产物/tmp/aov-no-rtsp-6rlvsh5o；未无必要重复未变化的13媒体回归。ARM依赖重编/install无编译/链接警告，应用对象无aov_rtsp/CVI_RTSP未解析调用，src/aov_rtsp.o无实现。新版install/aov_demo 4401204字节，MD5 e35b7e0e822f2a22c36579dcfa56ca66，SHA256 14965e11fa2708e9906071a3a2646034ee00ddf4a32cb790f8b90593d06b8c74；manifest更新，构建/tmp/aov_disable_rtsp_build_20261029.log。未上板/提交，仍需用户验证启动卡顿消失及1s/30帧批量录像。

## 2026-10-29 cycle90串口保护退出与收敛

RTSP禁用版板测启动无原5秒RTSP等待，LOW达到90帧；第三次批量同步30帧/2807900字节成功，随后旧500ms控制台排空超时，平台拒绝STR，状态机主动退出并完成90帧1fps文件。不是录像写入错误，也不能凭日志确认UART卡死或写卡导致；此前UART根因本就未确认。用户问“那怎么办，为什么要去检查串口”，已解释这是诊断保护而非AOV业务要求，直接收敛不必要的致命策略。

AOV_VERBOSE_LOW_LOG=0，普通LOW/TIMER默认首轮及每30轮汇总，保留批次同步/模式/按键/错误。stdout/stderr共用50ms排空轮询预算；先判断UART已空，再判断超时，重复EINTR也消耗预算。未排空仍进入STR，成功恢复后首个/每30个失败限频警告；移除专门的控制台失败退出码/分支。取帧、AI、录像、释放、真实STR失败和WDT超周期保护保留；TIMER续计/HIGH暂停/下一LOW重启不变。50ms不保证阻塞fflush或驱动ioctl有时限，不声称已修复UART底层问题或测得功耗改善。

当前真实源码platform_wakeup/mode_boundary/stream_queue focused ASan/UBSan通过（不含LSan），含队列繁忙、硬件未空、反复EINTR、共享预算、延迟后已空及控制台超时后仍执行STR/有效TIMER证据。日志/tmp/aov_console_best_effort_tests_20261029.log，产物/tmp/aov-console-best-effort-hfoadcsq。ARM make -j4 install成功、无编译链接警告，RTSP仍无应用对象调用；install/aov_demo 4401204字节，MD5 ea1f1eeb88252e5a76a4c0c51a4c5b88，SHA256 82cab5574eb5390c8ba32ab1c3fa81fa55f512cbed9a87bf49be63d076cb69bb。构建/tmp/aov_console_best_effort_build_20261029.log。媒体实现未变化，未重复全部媒体回归；历史证据保留。未部署/提交/改SDK，当前产物待板端超过120轮及模式往返验证。

## 2026-10-29 完全移除休眠前串口检查

用户明确要求“不用检查，浪费时间，拉高高电平持续时间”。50ms短时尝试也取消，不增加其他日志等待机制。src/aov_platform.c删除platform_drain_terminal及ioctl头文件、STR前stdout/stderr fflush、排空计时和恢复后排空警告；同步删除过时返回码说明、UART注释及排空专项测试。必要按键/资源/业务/真实STR和WDT保护保留；TIMER继续、HIGH暂停、下次LOW首次重启不变。普通LOW首轮/每30轮日志策略保留，休眠不等待这些日志发完。没有声称实测活跃时间已达到100ms。

现有platform_wakeup/mode_boundary/stream_queue主机ASan/UBSan通过（不含LSan）；/tmp/aov_no_console_tests_20261029.log，产物/tmp/aov-no-console-r03aqfi5。ARM make -j4 install成功，无编译/链接警告；platform对象无ioctl/isatty/fileno/fflush引用，应用对象RTSP仍关闭，产物无旧console drain诊断。install/aov_demo 4401204字节，MD5 e058f21a04baf42fd40938c2606dc9a7，SHA256 1dae85ac29e9079aea236d5975691804de2ca2b3c358c1d7f5dec5f1a515cba0；构建/tmp/aov_no_console_build_20261029.log，manifest更新。媒体实现未变化，未重跑全套媒体回归；未部署/提交/修改SDK。待用户上板越过120轮观察批次和模式，活跃时间/功耗仍以测量为准。

## 2026-10-29 恢复STR前串口排空等待

用户明确要求“还是改到之前的方案，等串口输出再str”。按近期方案恢复stdout/stderr flush、TTY队列/硬件发送器排空，两路共用50ms轮询上限；已空即STR，非固定延时。超时/检查错误仍STR，恢复后首个/每30次失败警告；未恢复旧500ms致命退出。等待后复查按键，WDT生命周期和媒体同步/释放不变，普通LOW首轮/每30轮汇总保持。50ms仅限制轮询，不保证阻塞fflush/ioctl有时限，也不保证其他输出源或超时期间零交错。

platform_wakeup/mode_boundary/stream_queue真实源码ASan/UBSan通过（不含LSan），覆盖共享预算、队列/HW忙、重复EINTR、延迟后已空、超时仍STR及WDT/来源。/tmp/aov_restore_console_tests_20261029.log，产物/tmp/aov-restore-console-5kemaccn。ARM make -j4 install成功、无警告错误，RTSP仍关闭；install/aov_demo 4401204字节，MD5 ea1f1eeb88252e5a76a4c0c51a4c5b88，SHA256 82cab5574eb5390c8ba32ab1c3fa81fa55f512cbed9a87bf49be63d076cb69bb（与之前50ms版本字节一致）。构建/tmp/aov_restore_console_build_20261029.log；manifest/当前说明更新。未重跑不变的全媒体回归，未部署/提交/修改SDK；板端日志可读性、批量落卡/120轮及按键往返待测。

## 2026-10-29 唤醒源彩色重点显示

用户要求唤醒源用不同颜色重点标识。aov_platform_take_wakeup输出`>>> wakeup source: ... <<<`，仅TTY stdout使用加粗ANSI：纯TIMER青色、纯BUTTON绿色、混合/其他黄色、含UNKNOWN红色；来源后立即reset，寄存器普通颜色，文件重定向纯文本。原普通TIMER首轮/每30轮和其他来源每次打印保持，STR前共享50ms排空等待不变。

现有platform_wakeup ASan/UBSan通过（不含LSan），/tmp/aov_wakeup_color_tests_20261029.log，产物/tmp/aov-wakeup-color-dy3i0ejt；仅展示变动未新增测试或重跑媒体全套。ARM make -j4 install无警告错误，install/aov_demo 4401204字节，MD5 fd8fcd95a018c0994534405ad4b9e0bc，SHA256 010abef9695735b5a41a27b68dc8f03bdec04ced60bbd67ab1ce297c9f162503，构建/tmp/aov_wakeup_color_build_20261029.log；manifest更新。未部署/提交，终端实际颜色效果待板端查看。

## 2026-10-29 实际加载ISP PQ aov_v1.1.bin

用户要求加载ISP PQ文件aov_v1.1.bin。发现原pipeline_isp_start仅CVI_BIN_SetBinName登记路径，没有导入。SDK根目录已有135333字节参数文件，MD5 41e87963ea0a2c7b7785ba8db049a321；SDK支持CVI_BIN_LoadParamFromBinEx。新增pipeline_load_pq实际读取完整文件，在CVI_ISP_Init后、运行线程启动前导入ISP0；只启动加载一次。保留后续sensor30fps设置和工具BinName路径。文件打开/读取/最小头长度/分配/SDK失败明确报错并返回pipeline初始化失败；不静默跳过。未引入自有PQ解析器或修改SDK。make install复制SDK根目录PQ文件到install，静态部署提示同时复制应用与bin到/mnt/sd。

新增tests/pq_load_test.c真实文件IO配ISP导入mock，验证SDK收到完整文件/ISP0、SDK拒绝、缺失/空/短文件和资源清理，集成既有主回归runner。focused pq_load/mode_boundary/platform_wakeup ASan/UBSan通过（不含LSan），/tmp/aov_pq_tests_20261029.log，产物/tmp/aov-pq-8lqyibm6。ARM make -j4 install无编译链接警告，pipeline对象有CVI_BIN_LoadParamFromBinEx引用，install PQ与根文件字节一致。install/aov_demo 4520404字节，MD5 abd46460f8ac48633008c56f7bec468d，SHA256 5c42ca7c4f35ba251a638b63c093bbc2d9f22dc3f9bcb46479fc514203c89c56；构建/tmp/aov_pq_build_20261029.log，manifest更新。SDK真实解析/画质/STR参数保持尚待板端，未重跑不变的媒体回归，未部署/提交。50ms串口等待、唤醒颜色、1秒LOW/30帧批量保持。


## 2026-10-29 完整恢复最初逐轮日志与500ms串口保护

用户指出要求改回后仍看不到cycle439～449应用日志。此前恢复不完整：只恢复共享50ms尽力排空，仍保留AOV_VERBOSE_LOW_LOG=0的首轮/每30轮普通LOW/TIMER汇总。这些轮数不在打印点，因此应用成功步骤和TIMER来源被主动省略；不能将此片段认定为UART丢字。已向用户明确说明，恢复完整原策略，不再沿用50ms超时仍STR。

默认AOV_VERBOSE_LOW_LOG=1，每轮打印LOW取图/AI/取流/录像结果/释放及每次唤醒来源。STR前flush stdout/stderr，各终端独立500ms队列/硬件排空轮询预算，已空立即返回；超时/检查失败停止WDT、返回-2、拒绝STR并退出应用，原cycle90退出行为可能再次发生。保留先检查已空再判断超时及反复EINTR耗预算修正；500ms仅限制轮询，阻塞fflush/ioctl无整调用时限保证，独立内核/固件输出仍可能交错。保持颜色/PQ加载、1s目标周期、30帧/8MiB RAM录像和RTSP禁用，不恢复逐帧写卡。

platform_wakeup、mode_boundary、pq_load真实源码ASan/UBSan通过（不含LSan），平台含-Wextra/-Werror；断言成功fake wake cycle1～8全部打印，普通TIMER不再省略，排空失败不写STR，已空无固定等待。日志/tmp/aov_full_console_tests_20261029.log，产物/tmp/aov-full-console-iyudm_07。ARM make -j4 install成功，无编译链接警告；build/install字节一致，PQ资产保持一致，应用包含逐轮步骤/500ms guard/彩色来源/PQ加载日志。install/aov_demo 4520404字节，MD5 707a1b4f4af77cec672436256c285e2b，SHA256 2f8364a96de0bab60a58f0a6f19ad90fc6f01f153bcafcdda1a9d4b3326c222c；构建/tmp/aov_full_console_build_20261029.log。以上产物替代此前50ms及日志限频版；未部署/提交/修改SDK，板端完整打印及超过120轮/模式往返待测，未重复不变的全媒体回归。


## 2026-10-29 串口排空失败不再拒绝STR

用户明确要求“超时就拒绝str拿掉”。保留逐轮LOW/唤醒源打印、500ms每路排空轮询、已空立即返回；串口超时或检查失败只保存错误，仍继续原STR流程并在成功恢复后提示，不停止WDT、不因串口失败退出应用。删除专用-2返回码及状态机退出分支；真实STR错误、按键复查和WDT超周期逻辑保持，颜色/PQ/RAM批量录像不变。

platform_wakeup、mode_boundary ASan/UBSan通过（不含LSan），平台同时-Wextra/-Werror。覆盖stdout/stderr各自队列繁忙、硬件繁忙、反复EINTR和EIO，共8次失败仍执行STR、TIMER续计且返回新鲜唤醒来源；16次成功唤醒逐轮打印，已空无固定等待。日志/tmp/aov_console_nonfatal_500ms_tests_20261029.log；产物/tmp/aov-console-nonfatal500-ctd9gvpt。ARM make -j4 install无警告错误，build/install字节一致，PQ资产相同，二进制不含旧拒绝/退出日志。新版4520404字节，MD5 70555d2f826f755db6d5e52b23ba7453，SHA256 75e929ba6b26843dd870fa406fd4e98d5efbe6566fc92fd1721370cc4be22af5；构建/tmp/aov_console_nonfatal_500ms_build_20261029.log。未部署/提交/修改SDK；仅更新本次相关测试，不重复不变的媒体回归，板端待测。以上策略替代上一条超时拒绝STR的策略。


## 2026-10-29 session_237 人形未触发画面分析

用户怀疑录像人形漏检/阈值过高，并指定session_237_887506325480_0.zip。11个MP4共3791帧（LOW337、HIGH3454），解码取得帧数与索引一致；逐段抽帧并逐帧复核第4段及第6/8段末尾。第4/6/8 LOW段约69.733/95.566/124.733s，白衣坐姿人物长期可见却仍LOW，桌面/设备遮下半身，第8段前景显示器进一步遮上身；第4末尾姿态变化、第6/8末尾转动相机后，下一HIGH索引reason=person。第3/5/7/9均person触发，第11为button。不能确定每次触发的具体人物，不能把button算检测成功。

当前源码阈值0.60、448×256 RGB planar、YOLOv8n monitor person；参考ipcamera_aov也0.60。典型可见白衣上身约70×100像素，坐姿/遮挡突出，不宜只当极小目标问题。没有完整运行日志、板端hash、真实AI子帧或置信度，索引无检测分数；SDK预先过滤低分，应用只保存人数。长时间可见仍LOW难用1fps偶然未采到解释；有person事件支持通路能工作，但不证明逐帧AI/录像匹配或所有帧推理都成功。

建议同一批画面对照0.60/0.40，并临时低阈值导出候选分数，区分阈值过滤和模型/输入漏检；空场误触发同时比较以免增加HIGH功耗。0.40仅建议起点，未宣称最优或已有效。报告及16画面网格、片段CSV、12组1080p/448×256对照样本归档validation/2026-10-29-session_237-person/。缩小图是MP4双线性视觉代理、含OSD，不是真实VPSS子帧/TDL归一化输入。本次未改应用/阈值/SDK、未编译/部署、未跑板端bmodel。


## 2026-10-29 人形框与 AI 时间戳

用户要求参考根目录stream_PD_画框.h264在后续录像画框和时间。已查看参考紫色矩形/白色时间，采用ipcamera_aov同类硬件OSDC：主VPSS两个region，原模式字样保留，432×88文字增加白色AI YYYY-MM-DD HH:MM:SS；整幅主码流压缩画布128KiB×2，4px紫色空心框，最多16个，完整检测人数不截断。实际AI元数据尺寸横纵分别缩放并裁剪，复制自有框/分数后释放SDK元数据/帧，无人/错误/边界提交清框。时间每秒最多一次，空框不重复提交；未改阈值0.60、录像/RTSP/WDT/500ms超时继续STR策略，未新增固定等待或额外采集。

已向用户说明主码流/AI异步、LOW可能滞后之前唤醒结果；时间是成功取帧后推理开始前的系统时间，非严格同帧曝光时间，初始化先显示系统时间。该实现用于观察最近结果，不把旧框视为本帧识别或用于证明阈值问题。SDK自动分配普通/压缩不同VPSS GOP层，canvas成功更新解除映射、失败保留，应用重试复用待提交映射；不声明持久硬件错误的SDK内部资源完全恢复。

真实检测wrapper/文字缩放/边界/FIFO四项detect_result、osd_detection、mode_boundary、stream_queue ASan/UBSan与-Wall/-Wextra/-Werror通过（不含LSan），包含SDK释放后数据、坐标/16框、无人/错误、UTC跨年、瞬态canvas失败重试。日志/tmp/aov_osd_detection_tests_20261029.log，产物/tmp/aov-osd-detection-mjaz5fv4。ARM make -j4 install无警告错误、build/install与PQ一致；4540916字节，MD5 654701caaef3d8f0ee5964b5e2763934，SHA256 f59e04d21c3c2280d9b7fe7d8d7654ad8f911eafe971ee90eb8d1f3c69e82309，构建/tmp/aov_osd_detection_build_20261029.log。持久报告validation/2026-10-29-detection-osd/README.md与黑底样式预览（mock框、不是推理/板输出），AOV_RECORDING/ROADMAP/manifest更新。未重复不变全媒体回归，未部署/提交/修改SDK，OSDC/SBM/STR动态图效果和耗时仍待上板测。


## 2026-10-29 录像时间与AI解绑（最新用户澄清）

用户指出时间不是有AI才需要，和AI无关，只想录像显示时间。已纠正上一版含AI前缀/采样时间的设计：aov_osd_update_time独立读取板端time/localtime，显示YYYY-MM-DD HH:MM:SS；状态线程初始化/模式边界、HIGH100ms现有轮询、LOW每轮醒着开始及重试调用，同秒不重复提交；不加线程/固定等待/采集。检测worker只画框，删除检测result.wall_ms及推理前读时钟导致的AI失败路径。无人/AI失败/画框失败不妨碍时间刷新，原画框/0.60阈值/WDT/录像/RTSP/非致命500ms串口等待保留。时间是最近提交的系统时间，动态VPSS任务生效及LOW首帧先于用户态刷新可能有延迟，未声称精确曝光匹配；上板待核对。

四项detect_result/osd_detection/mode_boundary/stream_queue ASan/UBSan与-Wall/-Wextra/-Werror通过（不含LSan），时间测试新增无AI、框失败仍更新、UTC跨年、模拟STR跳时、校时倒退及时钟失败恢复，mode mock时钟固定避免跨秒偶发。日志/tmp/aov_recording_datetime_tests_20261029.log，产物/tmp/aov-recording-datetime-b3iaq6id。ARM make -j4 install无警告错误，build/install与PQ一致；4540916字节，MD5 535a1925f5d8e75b8e494b48ab6934f3，SHA256 2f13cb93d64aa5717e4f783f0cc28859ddf2e6c5ad4d2f9ce1bdb327bce9c981；构建/tmp/aov_recording_datetime_build_20261029.log。当前AOV_RECORDING/ROADMAP、detection-osd验证说明/预览与manifest已更新。未部署/提交/修改SDK，未重复不变全媒体回归。该澄清替代上一条AI时间语义。


## 2026-10-29 session_355 框透明定位与修复

用户问“框呢”并提供根目录session_355_4072593112760_0.zip，已安全解压/tmp/aov-session355-boxes-6p2yk43l，7段1994帧（LOW44/HIGH1950），index两次person触发HIGH（段3/7）一次button（段5）。110帧每秒抽样颜色线筛查+各段首中末画面核对，典型HIGH明显有人却未见框；LOW紫色候选来自显示器UI。不是逐帧完整筛查，ZIP无日志/置信度/部署hash。

找到确定源码错误：检测框region和canvas用ARGB1555，颜色0xffff00ff却为ARGB8888；实际SDK osd_cmpr.c:get_color只读低16位0x00ff，alpha=0。已将检测框region与命令统一ARGB8888，保留原文字1555、独立时间、阈值0.60/128KiB×2/16框/4px及异步时序。旧mock预览硬画紫色，没有核验alpha，已向用户承认遗漏；现在osd_detection链接实际SDKget_color，证明旧a0、新a255，测试检查region/命令格式，预览依真实颜色/alpha。无SDK修改。

osd_detection/mode_boundary ASan/UBSan通过（不含LSan），app测试-Wall/-Wextra/-Werror，原SDK解析源码-Wall；日志/tmp/aov_osd_argb_tests_20261029.log，产物/tmp/aov-osd-argb-51hyjxwf。ARM make -j4 install无警告错误、build/install/PQ一致；4540916字节，MD5 ba5f1a79c9ec756a386d3ac4ded9509e，SHA256 1dd8d2fabe33081ffb39cb4bf4e19ac25b5c538ca5adc0db217a6001b801facf，构建/tmp/aov_osd_argb_build_20261029.log。持久证据validation/2026-10-29-session_355-boxes/README.md含21画面网格/统计/日志；当前OSD说明/manifest更新。未部署/提交、未重复不变媒体测试；硬件显示修复仍待新录像验收，不能把主机alpha验证当板测通过。


## 2026-10-29 时间右上与模式字样美化

用户要求时间移右上，与AOV MODE/NORMAL MODE平行，字样更好看。已拆出独立时间region handle2，模式0/压缩框1保留。默认1920主码流模式(16,16)256×48、时间(1552,16)352×48，左右16px，同排且验证不重叠。模式28pxGo-Bold平滑粗体白字、深色圆角底，AOV青色标记/NORMAL绿色标记，时间28pxGo-Mono等宽白字。新增scripts/generate_aov_osd_font.py在开发机Pillow+Go字体生成约9KiB覆盖率掩码并内嵌include/aov_osd_font.h；板端无字体/字体引擎依赖，新增BSD许可resources/GO_FONT_LICENSE.txt和make install复制。没有线程/固定等待/额外采集，时间只更新独立时间画布，模式只切换时写，压缩框ARGB8888透明bug修复保留。

osd_detection/mode_boundary ASan/UBSan通过（不含LSan），app -Wall/-Wextra/-Werror，SDK颜色解析-Wall。包含同行/右边距1920/1280、圆角/色标、时间不改mode、3region失败/清理及原检测框/独立时钟/边界测试。日志/tmp/aov_osd_layout_tests_20261029.log，产物/tmp/aov-osd-layout-exrahgy4。ARM make -j4 install无警告错误、build/install/PQ/license一致；4549108字节，MD5 ce636ab573b15fb2b11dcbc6444eafc0，SHA256 8a2c402ef7c5b7c7110d3c9da7d57a650060adfdee9fe4f900adcc772789d1d4，构建/tmp/aov_osd_layout_build_20261029.log。真实C预览已查看，validation/2026-10-29-osd-layout/README.md含两种样式条及全帧软件预览（不是板输出）；AOV_RECORDING/ROADMAP/脚本说明和manifest更新。布局默认需要主宽>=656以留16px间隙，默认1920不受影响。未部署/提交/改SDK，未重跑不变媒体回归，板端新字体/时间位置/STR及画框硬件效果待测。

## 2026-10-29 session_290 实际录像验收

用户提供session_290_2307215975480_0.zip询问是否符合预期。9段1891帧（LOW115/HIGH1776），两次person、两次button；索引检查和9段ffmpeg严格完整解码通过。原图确认左上粗体/圆角模式、右上同行时间、青色AOV/绿色NORMAL已生效，000003/000005紫色人形框实际可见，典型无人末尾及后续段无框残留。逐帧字形匹配模式均正确、日期不回退。LOW每段第二帧（首次STR唤醒）重复首帧日期，000004/6/8比取流完成wall_ms早2.094s，之后通常0.094s；000002为1.095s。两个person HIGH段框从零基f3起出现，约100ms，LOW触发帧无可见框。总体符合排版/框可见性需求，LOW首唤醒日期滞后仍是当前任务与刷新异步限制，不能当精确同帧时间/框通过。未改源码/SDK/阈值/二进制，未重编译；报告validation/2026-10-29-session_290-osd/README.md含真实截图、逐帧/索引/解码结果。临时/tmp/aov-session290-layout-nwbbcwvs。ZIP无运行日志/AI子帧/分数/程序hash，无法验收完整模型识别率、PQ来源、串口、批写耗时、40MiB切段或功耗。

## 2026-10-29 客户 release 交付审查与文档

用户询问当前能否直接给客户release、依赖/目录/README/框图流程图，并明确编译可依赖配套SDK source后的环境和工具链。按这个范围审查，不把SDK库/工具链依赖当缺陷。新增README.md及docs/ARCHITECTURE.md（5个Mermaid实际框图/状态/流程）、DEPENDENCIES.md、RELEASE_REVIEW.md；未改应用/Makefile/deploy/SDK，未提交或发布。README Bash步骤为SDK顶层source build/envsetup_soc.sh、oldconfig后make -C ipcamera CROSS_COMPILE="$CROSS_COMPILE_MUSL_ARM"，本SDK导出该ARM32musl前缀及PATH；避免写死开发机路径。

发现：旧deploy.sh:80 cd aov_demo错误（实际ipcamera），不推PQ、模型缺失仅warn，默认all自动推/重启且将应用和kmsg持续写SD。make install取SDK根PQ，模型在ipcamera_aov/resource/ai_model未安装，客户运行run_aov_demo.sh没进本仓库。实际ELF依赖/lib/ld-musl-armhf.so.1、libstdc++.so.6、libgcc_s.so.1、libc.so，引用GLIBCXX3.4.29/CXXABI1.3.13，配套rootfs已包含，static AI不等于无.so；Makefile RTSP仍列入链接输入，代码关闭仍需编译库。build两项DTS/defconfig修改未归档，Linux三项SD修改已在patch归档，Sophon submodule/TPU库修改需明确交付来源。main pipeline_init失败直接goto err_platform未deinit部分pipeline，板端失败重启清理待核验。目录src/include清晰，混乱在根目录研发历史、MEMORY/research/validation与旧未来状态图，建议客户包选择当前资料，不移除研发历史。

从25de0a78 git archive导出独立/tmp/aov-release-review-8dwu9ogc/aov_demo_source，以SDK_DIR和SDK工具链make -j4 install全量成功，无警告错误，日志clean_source_build.log。新临时binary4549108字节SHA2566b724810c266f7169b60d940c54bc79cdca0fe157e0e265e71b45eecf397379f，不替换已验证原产物（原SHA8a2c...）。README shell语法、链接/围栏/空白通过；Mermaid未用独立renderer导出，未冷启动新板/干净SDK验证。结论：配套SDK/固件上可作参考demo，当前目录尚需部署/资源/初始化/基线整理才适合直接交付；无需先做单文件录像/RTSP/功耗专项。

## 2026-10-29 客户源码保留完整研发上下文

用户明确MEMORY.md、旧研究和大量验证截图可以分目录存放并随客户源码保留，客户可能也用AI开发，研发记忆有价值。此偏好取代前一轮审查中“客户包省去研发记忆/原型/截图”的建议。MEMORY.md留根目录作人工/AI上下文入口，research按课题、validation按日期和主题归档。已新增research/README.md和validation/README.md索引，更新根README的结构与人工/AI阅读顺序、docs/RELEASE_REVIEW.md保留策略；区分当前源码、历史方案和各验证范围，特别说明早期mock透明度遗漏与后续实测。未删除/移动已有历史、代码或截图，未重编译/提交；文档链接/围栏/空白检查通过。

## 2026-10-29 文档归档与当前行为核对

用户同意按用途整理根目录MD，并要求资料与代码相符。根目录保留README/MEMORY；录像、唤醒移入docs，当前路线图移入docs/design，SD调试、旧设计及录像/按键阶段记录移入docs/history，补文档/历史索引。更新全部相对链接，旧资料与截图/研究保留。当前专题核对include/aov_config.h及state/platform/record/osd/pipeline源码：1秒/30fps、300连续无人启动、5秒无人返回、30帧/8MiB缓存、40MiB软切段、PQ导入、RTSP关闭、500ms逐路排空且失败继续STR；同步session_290新排版/可见框及LOW首唤醒日期滞后结论。旧产品PREVIEW状态与待实现按键策略归为历史，不再作为当前路线图。只调整文档，未改应用、SDK、构建或板端部署。

整理后核对30份Markdown、196个仓库内链接及锚点、代码围栏；15项配置默认值/3个编译宏/录像参数表与源码一致，4段README shell示例仅做Bash语法检查。全部变更仅为Markdown，原按键专题和路线讨论已完整保留历史；代码未变化，无需重跑应用构建或媒体验证。

## 2026-10-30 项目身份、图显示与 release 缺口复核

用户指出部分图语法报错，README 错把现工程描述为通常放在 SDK/ipcamera 的独立应用，并询问 aov_demo 命名。实际 Git 分支为 aov，本工程就是 SDK ipcamera；README 已明确项目/分支、父目录 SDK 默认值及产物 install/aov_demo。建议保留 aov_demo，符合参考 demo 定位；本轮未重命名或改应用/Makefile/deploy/SDK。

原 5 张当前 Mermaid 和 1 张历史产品状态图通过 Mermaid 11.16.0 真实解析，未复现用户查看器报错，不能认定确定语法错误或具体查看器原因。此前仅检查围栏/链接，遗漏实际显示。当前图统一简化语法，状态图改为与源码对应的普通流程图，导出 SVG/PNG 并逐图检查文字、箭头、分支；ARCHITECTURE 直接嵌入 PNG，无需 Mermaid 插件。docs/diagrams 保留 5 份 .mmd 与对应 SVG/PNG；历史 PREVIEW 图完整保留为文本源码，避免旧产品方向混入现实现。导出工具仅在 /tmp 离线准备，不增加工程构建或板端依赖。

release 判断保持：匹配 SDK/固件上可以提供参考 demo，独立客户包还缺模型/PQ/初始化入口、旧 deploy 修正、SDK/BSP 基线归档、最新 1s/30 帧长测及 40MiB/卡满/失败重启验证。RTSP、单文件录像与功耗优化不作为当前 demo 交付前提。审查和文档索引同步更新；本轮不编译、不部署、不提交，最终文档链接/围栏/图片完整性检查见本次工具结果。

最终检查：31 份 Markdown、215 个本地链接（其中 12 个锚点）、4 段 README Bash 示例语法通过；5 组 PNG/SVG 可解析，源码箭头与图片箭头数量一致。git diff --check 通过，应用源码/Makefile/deploy 未变化。未复现用户查看器环境，但当前正文无需 Mermaid 插件。

## 2026-10-30 第一项运行资源与启动入口补齐

用户要求按项补齐客户 release，先运行资源/启动入口。用户提供 run_aov_demo.sh：5 条 devmem pinmux、GPIO429 低电平 1 秒再高、固定 date 2020-12-12/hwclock -w、mkdir stream、后台 aov_demo。核对 SDK pinmux：PAD_MIPI_TXP1/TXM1 IIC2 SCL/SDA，SD1_D2 CAM_MCLK0，SD1_D3 PWR_GPIO18，PAD_MIPI_TXM0 CAM_MCLK1；GPIO429 外部 reset 用途按用户当前板型说明保留，不宣称其他 BSP 同编号可用。

新增 scripts/run_aov_demo.sh，保留 5 条寄存器的值/访问宽度/顺序及外部 reset 的 1 秒，已 export 时复用；先检查应用已运行/运行资源，不对运行中的应用重置 sensor。默认保留系统时间，显式时间参数才 date -s/hwclock -w；删除不用的 mkdir stream，改为 sh 执行默认前台输出/Ctrl+C 收尾，后台可由调用者加 &。板级 reset 仅启动时执行，不加入 AOV 周期；WDT 唤醒配置仍由应用负责，时间/RTC/STR 补偿的 BSP 行为不混为固定日历设置需求。

Makefile install 新增 SDK 模型（来源可用 AOV_MODEL_SRC 覆盖）、启动入口及 8 项 SHA256SUMS，模型/PQ 源资源继续来自配套 SDK。安装提示明确系统运行库仍由 BSP 提供并使用完整资源复制/启动入口，旧 deploy.sh 留第二项。新增 docs/BOARD_STARTUP.md，更新 README/依赖/脚本索引/交付审查，标明准备完成与待冷启动确认范围；没有改应用逻辑、SDK、驱动或旧部署脚本。

make install 成功，8 项 SHA256SUMS 全通过，应用与安装副本 SHA256 保持 8a2c402ef7c5b7c7110d3c9da7d57a650060adfdee9fe4f900adcc772789d1d4（未重编译）；sh -n、文档链接/围栏/空白通过。启动脚本未在主机执行寄存器/GPIO/RTC 命令，板端整理后的冷启动还需验证。已询问用户重启后是否还有手动驱动加载或停止默认媒体程序，未将未回答当成没有此步骤；不提交、不部署。

## 2026-10-30 客户没有 ipcamera_aov：工程内资源与补充库

用户明确 ipcamera_aov 不在客户 SDK，要求资源直接放进 ipcamera。此前把本开发工作区存在的参考项目当作客户前提是错误假设，按用户实际范围修正。模型986016字节、PQ135333字节原样复制到 resources/ai_model 与 resources/isp，分别有 SHA256SUMS，hash 保持 aed400... / c81886...。当前 ARM32 hard-float musl 使用的 FFmpeg 4个 .a、TurboJPEG 1个 .a及配套头文件复制到 prebuilt（约14MB），不复制其他架构或工具；附版本/来源/许可文本和校验清单，默认构建/安装全部使用本工程路径。SDK MPI/TDL/Sophon/OpenCV/zlib仍按已授权 SDK 依赖使用。RTSP代码保持关闭，Makefile默认移除其头文件/库依赖，既有PQ主机测试改读APP内PQ文件。

创建 /tmp/aov-local-resources-x2itmox3/sdk 独立验证：只链接 SDK 的 cvi_mpi/tdl_sdk/libsophon，缺少 ipcamera_aov/cvi_rtsp/顶层PQ；导出干净当前源代码/模型/PQ/prebuilt，SDK工具链全量make -j4 install返回0，8项校验通过。验证binary SHA256 6b724810c266f7169b60d940c54bc79cdca0fe157e0e265e71b45eecf397379f，与先前独立源码构建产物一致；工作区已验证8a2c...binary不替换。原预编译源码/构建材料归档、SDK/固件基线与冷启动仍待后续交付项，不把依赖构建成功当板端或正式release验收。

README/启动/依赖/录像/审查和resources/prebuilt说明同步；用户与本次工具结果纠正上条“模型/PQ来自SDK额外目录”的当前建议，旧记录仍保留历史。未改应用行为、不部署、不提交，不重新进行不变的全媒体回归。

最终检查：资源2项、预编译目录125项、安装8项hash通过；7个必需二进制资源未被Git忽略。35份Markdown/240个本地链接（14个锚点）通过，Shell语法和git diff --check通过。全量ARM验证日志无warning/error，也没有ipcamera_aov/cvi_rtsp输入。真实文件PQ测试读取resources/isp/aov_v1.1.bin，ASan/UBSan覆盖完整ISP0导入、SDK拒绝、缺失/空/短文件通过（不含LSan），临时产物/tmp/aov-local-pq-zH4NtB。

## 2026-10-30 第一项状态与分步验收同步

用户询问第一步是否完成及还缺哪些，并要求每一步都与文档描述相符。工程内模型/PQ/补充库、安装清单、启动脚本及主机验证已完成；没有新的完整板端冷启动日志，不能标为验收完成。第一步仅剩新入口从重启启动的基础确认：驱动/挂卡/其他媒体占用前提、PQ/模型/应用启动、无人LOW两次TIMER、正常退出及时间。长测/40MiB/卡满/失败重启属于第四步，不混入本步完成声明。

RELEASE_REVIEW新增统一4步状态表；README、BOARD_STARTUP、文档更新约定与ROADMAP同步实际状态，移除“资源/入口仍待补”的旧当前建议。第一步ARM构建日志从/tmp归档到validation/2026-10-30-release-step1，补完成证据和未验收清单并加入验证索引。第二步部署脚本待修，第三步SDK/BSP/第三方版本材料待补，第四步完整交付复现及长测待验收。仅更新文档/归档已有日志，未重编应用、改代码、部署或提交。

### 2026-10-30 session_316 日志补证

用户询问所贴板端日志是否足够验收。确认旧入口初始化、300连续有效无人进入LOW、TIMER cycle1..22、两次人形触发HIGH、一次无人5006ms回LOW、模式补写11帧/840881字节及13帧/1083494字节；reboot发送SIGTERM后各线程退出、最后30fps文件205帧正常关闭并完成清理。基本功能及应用正常停止已有证据，不再说完全未板测。仍用source旧脚本、mkdir stream和后台运行，末尾reboot之前并非重启后的新入口验证；固定2020时间、新入口前台Ctrl+C及复制hash未验收。

用户确认当前PQ参数加载正常，按正常通过记录，并同步移除相关待核对项及讨论。没有录像，不能由日志验收框/时间戳/解码/精确1fps/功耗；30帧常规触发、40MiB和长测留最终验收。第一步记录归档关键摘录和范围；README、BOARD_STARTUP、RELEASE_REVIEW、ROADMAP和验证索引同步。第一步仅剩新入口冷启动、驱动/挂卡前提、前台停止和时间设置证据。仅更新文档，未部署或改代码。

### 2026-10-30 session_341 新入口运行验收

用户按sh ./run_aov_demo.sh前台运行，未传时间；开头仍为2020-12-12 13:18:52，符合保留系统时间、不重设12:12:12的默认策略，不要求日历正确作为不校时运行的通过前提。重复粘贴开头按同一session_341_3935990336480_0计数。初始化正常、连续有效无人计数重启后达到300、HIGH文件715帧关闭，累计27次STR返回，LOW取图/AI/录像/释放成功。Ctrl+C后当前第28帧完成并不再STR，补写28帧1677458字节、关闭1fps文件28帧、完成清理和AOV Demo Exited返回shell；第二次Ctrl+C未阻止正常收尾。新入口启动、LOW/TIMER、默认保留时间与前台停止验收通过，文档不再标未测，不重复要求基础运行。

仍未展示重启后的驱动/挂卡/停止默认媒体应用准备过程，已异步向用户询问自动/手动方式及命令，待补启动说明。带参数校时/RTC、完整开机复现及录像解码未由此日志覆盖，保持范围准确。第一步工程与入口基本板测已完成，只剩开机准备说明；第二步部署脚本仍未修改。仅同步README/启动/审查/路线图/验证索引与证据，没有改代码、部署或提交。

### 2026-10-30 第一步完成与文档范围确认

用户明确文档面向SDK开发者，常规驱动加载、挂卡属于SDK运行环境，无需展开通用操作教程或作为待补资料。撤回前述补开机准备方式的要求，配套SDK/BSP作为前提；不能将通用环境常识扩大为本demo交付阻碍。第一步工程资源/补充库/安装清单/启动入口及主机和session_341板测已完成，统一标为完成。文档保留AOV相关资源、sensor准备、时间与运行步骤；最终版本复现、SDK/BSP版本材料和长测仍按既有后续步骤处理。README、启动说明、交付状态、路线图及验证记录同步；未修改代码或开始第二步。

### 2026-10-30 第二步移除无关部署工具

用户要求继续后，尝试重写旧deploy.sh为ADB build/push/run/stop工具；用户明确aov_demo无需ADB，要求全部移除无关内容。该改写仅做Shell语法/帮助检查，没有运行编译或板端操作，也未完成验证与文档接入。已删除deploy.sh原文件及未完成改写，README去除自动部署待办与网络推送命令，改为复制install资源到SD并运行已验证入口；Makefile只更新安装提示，依赖文档去掉ADB部署说明。第二步改为清理无关工具并完成，后续不新增自动部署、远程重启或设备管理框架。保留AOV相关启动/诊断脚本与用户要求保留的MEMORY、研究、验证资料。交付审查、路线图和第一步记录同步；没有修改应用逻辑或SDK，没有板端部署或提交。

### 2026-10-30 用户确认 SDK 编译流程

用户明确SDK只需source环境变量、defconfig选择板卡、menuconfig打开suspend，然后clean_all/build_all完成构建。只读核对build/common_functions.sh的defconfig/menuconfig、envsetup_soc.sh的clean_all/build_all，以及build/Kconfig中Suspend to RAM and standby选项（CONFIG_SUSPEND）；当前板卡defconfig名称cv1842cp_wevb_0015a_spinor已存在。README拆分SDK完整构建与应用make/install两段，取消oldconfig作为首次SDK准备步骤；依赖说明与交付状态同步。研发阶段本地DTS/defconfig、SD及Sophon修改保留来源记录，不作为客户必做补丁或额外SDK配置。patch文档标明研发归档并修正模型已随install提供的旧说法，文件内容未改。第三步SDK流程说明完成，第三方构建材料/版本整理仍按现状态保留。仅改文档，没有执行SDK清理/构建、配置修改或板端操作。

### 2026-10-30 SD 补丁仍是编译前必需项

用户补充纠正：SD补丁目前必要，SDK编译前必须说明并应用。撤回上一条将SD补丁仅当历史资料、不列为客户必做的判断；其余SDK配置流程保持source、板卡defconfig、menuconfig启用suspend、clean_all/build_all。README在构建之前加入git -C linux_5.10 apply --check与apply命令，说明SDK已含补丁时无需重复应用；依赖、patch索引/说明、交付状态、路线图与脚本索引同步为必需SD补丁。补丁原文件和校验值保持；本轮只更新资料并做只读检查，没有再次应用补丁或修改/编译SDK。

### 2026-10-30 提交准备与最终本地验证

现有许可、来源和研发历史保留。发现main在pipeline初始化失败后跳过清理，修正为进入pipeline清理；跟踪各资源取得状态，未创建模块不销毁，ISP退出并join线程后释放VI。新主机测试执行实际main/pipeline，注入40个SDK调用故障点及缺失输入，随后每次重新初始化、启动、退出和重复清理；ASan/UBSan及-Wall/-Wextra/-Werror通过。完整录像回归通过：主机40MiB切段、完整解码、ENOSPC批写/高帧率路径、1000文件22session的fd回到基线等。

独立ARM源码构建和工作区make/install通过、无编译链接警告，工作区及install应用更新至4553204字节、SHA256 57d93b5c681de524db51afe1b16066de4f9f6f71f1c39c3909c941ce4e678aba；独立构建hash 7a6facb9ea106eeed830f8a57a4a025b139cf603e948533509fb2a685f922c95分别记录。资源2项/prebuilt125项/补丁1项/安装8项校验通过，所有Shell语法通过。SD补丁在内核HEAD文件副本实际应用通过，与现SDK三个文件一致，CONFIG_SUSPEND=y及板卡已核对；没有clean_all/build_all或改SDK。日志归档validation/2026-10-30-release-final。本轮验证为ARM构建和主机回归，板端运行与录像证据来自session_316、session_341及session_290。

### 2026-10-30 验证结果汇总

session_316/session_341记录启动、LOW/TIMER、人形触发HIGH、无人回LOW、模式补写和正常退出；session_290的9段1891帧录像完整解码。本轮独立ARM编译安装、40MiB切段解码、ENOSPC资源清理及初始化失败回归通过。初始化清理测试注入40个SDK故障点和缺失输入，每次失败后重新初始化、启动采集、退出及重复清理均通过；主机测试使用ASan/UBSan。结果、日志及产物校验值见validation/2026-10-30-release-final。

### 2026-10-30 继续开发：检测阈值失败处理

按用户要求读取README、MEMORY、当前架构、最终验证及git log，确认HEAD为55e5b6dc、初始工作区干净；交付项已完成，RTSP/预览、功耗、SD快速恢复和文件池沿用暂缓决定。本轮先修复现有功能的明确错误：aov_detect_init在TDL_SetModelThreshold失败后仍打印初始化成功并返回0。现复用检测清理入口，先卸载模型、销毁并清空句柄，再返回-1；main沿已有错误路径释放媒体和平台，录像/业务线程不会启动。没有修改0.60默认阈值或LOW/HIGH流程。

扩展既有detect_result测试，注入句柄创建、模型打开、阈值设置三类故障，验证释放顺序、失败后推理被拒绝、重新初始化、重复初始化/清理及真实main提前退出；原检测框快照回归保留。修复前阈值失败断言可复现，修复后detect_result、pipeline_cleanup、mode_boundary的ASan/UBSan通过。新检测测试同时通过-Wall/-Wextra/-Werror；既有pipeline mock的未使用参数以-Wno-unused-parameter处理。关闭LSan，未重新执行不变的全媒体回归。

现有.d引用旧SDK路径，先做增量构建，再clean并用当前配套SDK完整重编11个应用源文件、链接和install；最终构建无编译/链接警告。当前应用与install副本均4610292字节，SHA256 e22f62b98f2ac2e66fd627474b50fc941d4d46efec942ac288f6095599f1c948；八项安装校验通过，ARM32 hard-float/musl ELF已核对。日志及验证范围归档validation/2026-10-30-detect-init；install/AOV_BUILD_INFO.txt更新为本次实际构建信息。没有编译SDK/内核、部署、提交或新增板端验收；此前最终记录的产物校验值保留历史。

### 2026-10-30 新旧 SDK 切换故障定位

用户说明mars3_master_aov_0203能压测，切换cv184x_v6.3.2_branch_aov后启动有WDR范围/内存映射告警，人形LOW→HIGH在rgn_handle1 canvas1 hw_ref timeout后退出。日志证明启动HIGH530帧、300连续有效无人、两次TIMER恢复、LOW3帧补写和收尾成功；致命步骤为StopGrp之后clear_detection失败。检测初始化已成功，本次阈值失败修正不是该退出路径。

只读比较两套SDK：应用state/OSD和PQ完全一致，新osdrv含8729f089画布同步改动。旧RGN只等GOP地址、最多约501ms后仍返回0；新RGN查询硬件/通道配置/在线队列引用，101次4ms后返回ERR_RGN_BUSY。新vpss_is_rgn_addr_in_use不区分停组配置，StopGrp并不清除GOP地址和RGN配置，因此停流后清框可持续等待旧地址而没有后续帧推进。提取实际查询函数配OSAL/MMIO mock，停组GOP/配置/队列引用三类都返回in_use1，无引用0、运行中引用1；ASan/UBSan及-Wall/-Wextra/-Werror通过。现场具体地址和命中分支未采集，不当作硬件根因复现。

旧build base节点含memory-region=&rtos_reserved，新SDK缺失；两份boot.spinor内嵌DTB已确认，memmap仍同为0x800a0000起1MiB。base获取内存失败继续probe，SetAOVMode(0)调用start_c906l以无效区域memremap失败，返回未传给应用；解释Failed to map memory region。旧镜像hash e42e2420...与历史一致，新镜像cd8de29b...，未读取板端hash，不声明板端字节匹配。

PQ135333字节/c81886...完全一致，旧新实际libae的AE_CheckWDRExposureAttrValid反汇编完全相同，范围128..1024而日志max2048。另发现既有CVI_BOOL(unsigned char)错误返回CVI_FAILURE=-1变255，!valid不会拒绝；BIN导入也忽略单项设置返回，因此PQloaded不能证明所有参数合法。本次不改PQ/AE阈值，告警不是新增校验或该次退出点。建议优先处理新SDK停组画布引用生命周期与C906L内存绑定，再核对匹配SDK的PQ参数；不直接撤掉BUSY保护。

归档validation/2026-10-30-sdk-migration的比较/主机证据，更新README与验证索引。SDK/osdrv/build/cvi_mpi保持干净，未修改/编译SDK、重编应用、部署或提交。当前aov_demo仍为e22f62b9...，适配修正尚未实施，旧板测范围保留。

### 2026-10-30 先修画布，C906L 暂缓

用户明确先修画布，C906L内存问题后面再说。直接修改当前osdrv/interdrv/vpss/driver/vpss_rgn_ctrl.c：vpss_is_rgn_addr_in_use持有组锁，仅在is_started时检查GOP寄存器和通道配置；停组完成后这些保存地址不再当作实时占用。在线队列中的任务地址始终检查，停组仍有排队引用时继续BUSY；RGN超时、运行中保护及应用模式边界保留。StopGrp清理使用同一组锁，查询不会在清理事务中途放行。

新增tests/run_sdk_canvas_tests.py和sdk_canvas_test.c，运行时提取实际SDK查询/RGN取画布函数；MMIO/队列/RGN对象mock，锁用真实pthread。修复前停组残留地址断言失败，修复后普通/压缩画布的停组取图、运行/排队BUSY、非法handle/layer、重复GetCanvas及并发停组等待全部ASan/UBSan与-Wall/-Wextra/-Werror通过，LSan关闭。真实ARM工具链、内核头文件和驱动参数的-fsyntax-only检查通过；未生成驱动或固件，SDK编译由用户执行。

补丁按osdrv基线d6cf34ae477f0c48ea9a6337338382155c85fa29归档patch/osdrv/0001-vpss-release-stopped-group-canvas-references.patch，附README/series/SHA256SUMS。基线副本应用与反向检查、逐字节匹配通过；checkpatch0 errors/0 warnings。最终源文件SHA256 1a6e0d07d6c1cc3cb120fae0b35fe7dcc50996cd6116ad43e2d2639d449d3717。验证日志见validation/2026-10-30-canvas-fix，README/依赖/补丁与验证索引同步。

本次只改一个SDK源码文件，build/Linux/cvi_mpi/C906L/PQ未修改。修正进入cv184x_vpss.ko，需要用户重新编译SDK并更新板端驱动后复测LOW→HIGH→LOW和压测；单换应用不会带入驱动修正。aov_demo及install副本仍为e22f62b9...，本次无需为画布修正重编应用；未部署/提交或新增板端通过结论。

### 2026-10-30 上一版本第8轮WDT超周期，画布修正版尚未验证

用户明确尚未验证画布修正版，又跑上一版本，提供session_200_18837398480_0的cycle6/7 TIMER恢复及cycle8退出片段，询问日志量是否使WDT超时。不将该日志当作画布修正版验收，也未提供新驱动/应用hash。第8轮AI ret0/persons0/release0、录像接受/流释放0，RAM累计8帧，随后WDT_STATUS再次到期，应用在STR前保护退出；退出补写8帧120230字节并正常清理。该轮没有30帧批写，不能归因于常规批量同步或画布清空失败。

核对源码：普通TIMER后WDT自动续计、只读EOI，不重载；下一次检查在应用打印和stdout/stderr排空之后。因此恢复、AI/取流、stdio/串口排空都消耗下次到期前的预算，日志过多是可能因素，但片段不足以确认唯一原因。cycle6/7报告的console drain56/55ms对应已成功STR的准备阶段，失败cycle8的排空耗时没有报告；不能假定也是55ms。轮询各路最多500ms，阻塞stdio/ioctl无该时限保证，固件/内核打印同样占串口。suspend/resume elapsed含STR睡眠但不覆盖下一轮业务，不能据其<1秒否定超周期。

建议保持同一旧版应用/固件，使用sh run_aov_demo.sh >/tmp/aov_demo.log 2>&1对照，将应用日志移到RAM，避免在串口tail -f；内核/固件输出仍保留，正常Ctrl+C后检查日志。若问题减轻，支持应用串口输出贡献；若仍发生，再细分恢复/推理/取流及内核固件输出。此轮只解释/记录，不改默认日志、WDT周期/续计/超周期保护，不编译或部署。C906L继续暂缓，画布修正板测仍待用户执行。

### 2026-10-30 模式边界 PTS 时钟改用 CLOCK_MONOTONIC_RAW

用户提供新工程目录启动日志（另一 AI 分析），询问还会报错的原因；日志含启动期 `Grp(0) not yet started`（既有的初始化非阻塞排空提示，不是本次问题）与 C906L 映射错误（继续暂缓）。本轮实际修复的是模式边界时钟：当前 SDK 的 `osal_gettimeofday()`（osdrv osal_timer.c）用 `ktime_get_raw_ts64()`，原 SDK 为 `ktime_get_real_ts64()`，两版内核源码已分别核对；VI/VPSS 采集与 SBM VENC 的 PTS 来源随之从实时时钟变为 RAW 单调时钟。应用旧实现用 `CLOCK_REALTIME` 做边界截断，与 RAW PTS 混比后新帧永远小于截断值，旧 IDR 过滤后新 IDR 也进不了队，模式切换无法完成。用户明确不用兼容旧 SDK，不做 Makefile 时钟选项。

prepare_mode 截断改 `CLOCK_MONOTONIC_RAW`；aov_record_pts_before 参数更名 cutoff_us 并更新注释，32 位模差逻辑不变；录像日期、OSD 时间和 LOW 播放时间轴仍用系统时间/BOOTTIME。边界日志打印 `PTS clock=CLOCK_MONOTONIC_RAW cutoff=<值>`，启动日志标注边界时钟，便于板端核对。mode_boundary 测试 mock 双时钟驱动实际源码：修复前复现截断值取墙钟，修复后覆盖旧 IDR 过滤/重请求、新 IDR 接受、向前/向后校时、模拟 STR、32/64 位与回绕、RAW 时钟失败则准备失败。

完整主机回归通过：9 项 ASan/UBSan 套件、13 组媒体、7 组 LOW RAM 批写、1000 分段 fd 基线与 MP4 尾部编辑（LSan 关闭）。make clean 后当前 SDK ARM musl GCC 11.3.0 全量重编 11 源文件、链接安装无警告，八项安装校验通过，工作区与 install 副本一致。新 install/aov_demo 4610292 字节，MD5 `cd34284cfbf30b185a4477461c5c3c1d`，SHA256 `22b2ddb2492fd21b836c8e29b08147af24a957099e2fbe09efa9f92a4b4ed85e`；manifest 已更新。证据归档 [validation/2026-10-30-raw-pts](validation/2026-10-30-raw-pts/README.md)。

本轮未上板、未提交、未改 SDK。板端模式往返复测需同时使用本应用与画布修正重编的 `cv184x_vpss.ko`；WDT 超周期（日志量疑因）和 C906L `memory-region` 仍为独立遗留项。

### 2026-11-02 FSBL 恢复日志静默（AOV_REDUCE_TIME 默认打开）

用户反馈切换到当前 SDK 后每次唤醒日志过多，原 SDK 没有这么多，要求对齐。定位到日志分两源：应用侧逐轮 `LOW cycle=N` 由 `AOV_VERBOSE_LOW_LOG=1` 控制（用户 10-29 明确要求恢复，未改）；FSBL 侧每次 STR 恢复回放 `SRAM Log` 块（含数十条 `I:EP:0x3050134/0x0.`）并打印 `[BL2] FSBL`、`boot src`、`st_on_reason`、`ddr resume`、`PLLS.`、`Disable C906L CLK`、`CPU :0 ...`、`BMSP: ...` 等。根因是新 SDK 默认 `LOG_LEVEL=3` 且未定义 `CONFIG_AOV_REDUCE_TIME`，`print_sram_log()`（cv_bl2_setup.c:628）生效，恢复路径还调用 `console_init()`。

核对旧 SDK `mars3_master_aov_0203`：全仓库无 `AOV_REDUCE_TIME` 宏，是 `LOG_LEVEL := 1` 硬编码加逐行手工注释（`//print_sram_log()`、`// console_init(...)`、约 20 条 NOTICE/INFO）。新 SDK 把这些收编成开关但默认未启用。另确认 fip.mk 的 `export LOG_LEVEL=$(CONFIG_FSBL_LOG_LEVEL)` 会被 fsbl/Makefile 的 `LOG_LEVEL := ` 无条件覆盖，改 Kconfig 无效。

改动：fsbl/Makefile 增加 `AOV_REDUCE_TIME ?= y`（默认启用，命令行/环境变量可回退为 3）；cv_bl2_setup.c 的 platform_setup 加回 `WARN("T: %u")`、platform_warmentry 加回 `WARN("ET:%u")`，WARN 不受开关影响，保留每次唤醒的 FSBL 进出时间。已按公司模板提交到 fsbl 仓库 v6.3.2 分支；用户 reset 后重新应用，当前提交为 `f0ec763`。

验证：默认 LOG_LEVEL=1，`AOV_REDUCE_TIME=n` 命令行与环境变量均回退 3；bl2 dry-run 确认 `-DCONFIG_AOV_REDUCE_TIME`（46 处）与 `-DLOG_LEVEL=1` 下发；基线 14256ba 副本 apply --check、应用、逐字节比对、反向检查全部通过。补丁归档 patch/fsbl/0001-fsbl-quiet-resume-log-default.patch，附 README/series/SHA256SUMS，索引同步；证据 validation/2026-11-02-fsbl-quiet-log。

未编译 FSBL 镜像、未生成 boot.spinor、未上板。改动进入 FSBL/BL31/BL32，需 `make fsbl-clean` 后重编并按 SDK 流程更新板端 boot；只换 aov_demo 无效。内核 `cv184x-mipi-rx` 的 `start set snsr_mclk[1]` / `Requested clock value` 是 dev_err，两版相同，不在本改动范围。本改动不解决第 8 轮 WDT 超周期退出。

### 2026-11-03 当前 SDK AOV 压测、补丁归档和提交状态

用户按当前 SDK 重新编译、烧录并进行了隔夜 AOV 压测。板端日志已跑到
`LOW cycle=54950+`，LOW/TIMER 主循环稳定：每轮完成 AI frame 获取、推理、
VENC stream 获取、录像接收、AI/stream 释放并进入 STR。FSBL 恢复日志已明显
收敛为 `B.P... WARNING: T: 17` / `WARNING: ET:29`，应用侧统计
`suspend/resume elapsed` 常态约 929~933ms（包含 STR 睡眠），`console drain`
常态约 58~62ms。未见 `hw_ref timeout`、RGN BUSY 卡死、record 失败、
stream/frame release 失败、panic/Oops 或 WDT reset。

同一压测中已覆盖关键状态切换：BUTTON 作为 STR 唤醒源正常识别并触发
LOW->HIGH，LOW RAM batch 先同步落盘，HIGH 30fps 录像打开、写入并在
无目标约 5s 后关闭回 LOW；随后 TIMER LOW 循环继续。人形检测 `persons=1`
也正常触发 LOW->HIGH，LOW batch 保存为 1fps MP4，HIGH 录像保存为 30fps
MP4，再回到 LOW 并继续 STR 循环。当前可以记录为：AOV 核心链路在 54k+
STR cycle 下通过 TIMER wake、BUTTON wake、人形触发 LOW/HIGH 往返、LOW
batch sync、HIGH recording open/close 和返回 LOW 的压力验证。仍不把这句话
扩大成所有产品场景完全验收；长周期继续跑到 100k 轮只是增强证据。切模式时
`Failed to open firmware file /lib/firmware/rtos.bin: -2` / `Failed to load firmware`
仍会夹在应用日志中，但未阻断 `VPSS jobs rebuilt`、fresh IDR、录像开关或回 LOW，
目前按非阻塞 warning 记录，C906L memory-region 问题继续暂缓。

本轮补丁格式已统一为带 git mail header 的 patch。非 ipcamera 仓库提交信息
改为英文、字段分段、正文按可读宽度换行：

- `fsbl`: `ff27bba [fix](fsbl): quiet AOV resume logs`
- `osdrv`: `742aaa48 [fix](vpss): ignore stopped-group canvas leftovers`
- `ipcamera`: `3588aca5 [fix](aov_demo): 适配当前 SDK 时钟并归档 AOV 补丁验证`

`fsbl` 与 `osdrv` 的归档 patch 均由当前真实 HEAD 重新 `format-patch` 生成，并同步
到 `ipcamera/patch/fsbl` 与 `ipcamera/patch/osdrv`。由于提交标题以 `[fix]` 开头，
应用 mail patch 时需使用 `git am --keep-non-patch`，否则普通 `git am` 会把
`[fix]` 当作邮件 subject bracket 标签剥掉。已用各自临时 worktree 从 `HEAD~1`
验证 `git am --keep-non-patch` 可应用且标题保留；当前工作区反向 patch check
和 `SHA256SUMS` 校验均通过。`linux_5.10` 当前工作区干净，SD 归档 patch 仍作为
旧基线资料保留；当前 v6.3.2 上下文变化时需人工适配，不强行套用。

当前 `ipcamera/aov_demo` 与 `ipcamera/install/aov_demo` 已重新编译并安装，大小
4610292 字节，SHA256 为
`bc43fa7c470b007c3c2bbce4b3a01992cba8a58821f616e0bac0f7f38db61c5f`；
`install/SHA256SUMS` 校验通过。此前完整主机验证包括
`python3 -B tests/run_record_mux_tests.py`、当前 SDK canvas tests、ARM 全量构建、
make install、patch SHA 与反向检查。`git diff --check` 的历史警告仅来自归档原始
日志/差异文件中的尾随空白，作为证据保留，不作为源码风格问题处理。

关于 SD 常供电：当前 `linux_5.10` 代码已经支持 DTS 属性 `mmc-always-power-on`，
`drivers/mmc/core/host.c` 会解析后设置 `MMC_CAP2_ALWAYS_POWER_ON`，MMC core 和
`sdhci-cv184x.c` 会据此省掉部分上下电等待。此前 54k+ 压测时，当前板型
`cv1842cp_wevb_0015a_spinor` 的最终 DTS 只 include `cv184x_base_arm.dtsi` 和
`cv184x_asic_qfn.dtsi`，而 `cv184x_asic_qfn.dtsi` 仅给 `&sd` 添加 `no-1-8-v`，
未配置 `mmc-always-power-on` 或 `keep-power-in-suspend`；因此那轮压测不是在
Linux DTS 显式 SD always-power-on 策略下完成的。随后按用户要求仅形成备用补丁：
`ipcamera/patch/build/0001-enable-cv184x-qfn-sd-always-power-on.patch`，内容是在
CV184X QFN `&sd` 节点增加 `mmc-always-power-on`。临时生成补丁的 build 提交
`cf7b0cba` 已撤回，当前 build 工作区未应用该改动。若后续决定启用，需要先应用
该补丁，再重建设备树/boot 镜像并烧录；AOV 应用本身没有运行时打开 SD 常供电
开关。硬件是否物理常供电仍需看原理图或量测 SD VDD。

### 2026-11-03 打开 mmc-always-power-on 后的阶段结论与应用日志节流

按用户要求，已将 `ipcamera/patch/build/0001-enable-cv184x-qfn-sd-always-power-on.patch`
实际应用到相邻 `build` 仓库，当前 build 提交为
`16da16ea [fix](dts): enable SD always-power-on for CV184X QFN boards`，在
CV184X QFN `&sd` 节点打开 `mmc-always-power-on`。该改动需要重建设备树/boot
镜像并烧录才生效，只重编 `aov_demo` 不会改变 SD DTS。

用户基于新 SDK 仅打开 `mmc-always-power-on` 后进行 LOW/TIMER 循环观察，暂未复现
旧 SDK 中的 CMD8/CMD55 timeout、`mmc0: error -110 doing runtime resume` 或后续
CMD17/CMD12 失败。只读核对当前 v6.3.2 `linux_5.10`：`sd.c` 的 SD resume 已经使用
正常 `mmc_power_up()` 与 `mmc_sd_init_card()`，不再走旧补丁针对的
`mmc_power_up_resume()` / `mmc_sd_init_card_resume()` 快速变体；因此旧
`patch/linux_5.10/0001-cv184x-sd-resume-timing-and-error-handling.patch` 的核心时序
修复在新 SDK 里暂不需要直接适配。旧补丁中的错误传播/失败保护（runtime resume
返回真实错误、失败不清 suspended、block 层兜底、STR 前 CMD13 检查）仍可作为后续
健壮性参考，但当前不主动移植。

应用新增运行时日志等级 `AOV_LOG_LEVEL=quiet|error|warn|info|debug|trace`，默认
`info`。逐轮 LOW 详细步骤改为 `debug` 才打印；默认 `info` 下每
`AOV_LOW_SUMMARY_INTERVAL=5` 轮打印一次 LOW 统计、STR wakeup source 和
`active since resume` / `console drain`。`active since resume` 使用 `CLOCK_BOOTTIME`
从上一次 STR 返回用户态统计到下一次写 `/sys/power/state` 前，包含取图、AI、取流、
录像接收、释放和串口排空；普通 LOW 轮用户态活跃约 22~23ms，其中串口排空约
12~13ms，30 帧 LOW batch 落盘轮活跃约 96ms。该统计是应用视角，不表示 sensor 从
曝光开始到编码完成只需该时长；内核 resume 阶段可能已经恢复 MIPI/sensor 并推进帧。

本轮 ARM musl 工具链 clean build 与 `make install` 通过，`install/SHA256SUMS` 全部
OK。当前 `ipcamera/aov_demo` 与 `install/aov_demo` 均为 4606196 字节，SHA256
`7d8d506efcbcf5b00e814c6f9631f17d54dd766d4e4ff6da383b71bd60f0908d`。本轮仅修改并重编
应用与启动脚本，未重编 SDK 镜像。

### 2026-11-05 CV190X（CV1900B）构建层移植：riscv64 静态 aov_demo 产出

用户要求基于 `phobos3_new_branch_cv1900b` SDK（CV1900B，`cv1900b_wevb_0019a_spinor`，
RISC-V64 musl，`CONFIG_TOOLCHAIN_MUSL_RISCV64=y`）编译 aov_demo，用于 190 板端验证。
`a4e86e20` 已有 cv190-sc2331 运行时 sensor profile，本轮补齐构建层。

Makefile 平台化：`AOV_PLATFORM ?= auto` 按 `tdl_sdk/install/CV190X` 存在性探测，可显式
覆盖；cv184x 分支变量与原版一致。cv190x 分支：工具链 `riscv64-unknown-linux-musl-`
（Xuantie V2.6.1 gcc 10.2.0，SDK host-tools 内），编译/链接追加
`-mcpu=c906fd -march=rv64imafdcxthead -mcmodel=medany -mabi=lp64d`（对齐
`ipcamera_cv190x/build/dep.mk`），链接 `-static`（板端 rootfs 只有
`ld-musl-riscv64*xthead.so.1` 变体 loader，动态解释器名对不上；SDK 自家 ipcamera 也是
全静态）加 `-latomic`（RISC-V 1 字节原子内建，cvi_mpi/opencv 引用）。TPU 运行时从
libsophon bmrt/bmlib/bmodel 换成 cviruntime-static/cvikernel-static/cnpy（来自
`install/soc_cv190*/tpu_musl_riscv64/cvitek_tpu_sdk`，`TPU_SDK_DIR` wildcard 探测，nm
验证其提供 TDL 需要的全部 35 个 `CVI_NN_*` 符号）；FFmpeg 四库与头文件同取自该 TPU SDK
（riscv64 静态库）；JPEG 用 CV190X OpenCV 3rdparty 的 `liblibjpeg-turbo.a`（源码不直接用
turbojpeg，仅 imgcodecs 依赖）；3rdparty 去掉 ARM 专用 tegra_hal/ittnotify；MW_LIBS 在
cv190x 去掉 libvo（190 cvi_mpi 无此库，应用零 `CVI_VO_` 调用）；cv190x 禁用
AI_LINK=dynamic（$(error)）。

模型/PQ 随 profile：profile 结构体新增 model_path/pq_path/pq_required；
cv184-cv2003 → bmodel + `/mnt/sd/aov_v1.1.bin` required（行为不变），cv190-sc2331 →
`yolov8n_det_monitor_person_256_448_INT8_cv190x.cvimodel`（1044336 字节，字节不变复制自
`ipcamera_cv190x/resource/ai_model/`，已收录 resources/ai_model 并入 SHA256SUMS）+
`/mnt/sd/aov_cv190_sc2331.bin` optional（SC2331 无调优 bin，isp_tuning/cv190x 仅有
cv2003；缺失/加载失败仅告警，用 ISP 驱动默认参数）。`aov_config.h` model_path 改为 NULL
由 main 从 profile 填充；新增 `aov_sensor_select_profile()` 供 main 早期调用（横幅随
profile 打印，未知 profile 尽早退出）；pipeline PQ 加载改 access+required 语义，
`CVI_BIN_SetBinName` 用 profile 路径。run_aov_demo.sh 资源检查按 profile（190 查
cvimodel，PQ 缺失仅提示）。install 目标按平台装对应模型（190 不装 aov_v1.1.bin），
SHA256SUMS 清单随平台。

**测试矿与回归修复**：主机套件 `run_record_mux_tests.py` 自 `90ac65d3`（日志模块）后
未再跑过——aov_record.c 等调用 `aov_log_write` 但 runner 不编 `aov_log.c`，与本轮无关的
预存断链。修复：runner 的 record_mux 主编译、单元测试基础 sources（gc-sections 裁未用）、
record_fd、record_batch 均补 `src/aov_log.c`；detect_result 补 `-I cvi_mpi/include/isp`
（main.c 现在含 aov_sensor.h）。本轮新接口导致的测试适配：pipeline_cleanup_test 增加
access() hook（镜像 fopen 重定向）与 5 个 profile getter mock（纯查询不参与 step() 注入
计数）；detect_result_test 增加 3 个 getter mock。

验证：clean 全量重编 12 源文件零告警；`aov_demo` 为 ELF 64-bit RISC-V statically
linked stripped，5047280 字节，SHA256
`e0fd78aa9e9a101daa92871bd74d7d36d7b08f62b13e827375a9de03b4009f3b`，MD5
`83ed7d5f988cb111e7e8a5413e159015`；make install 后 7 项 SHA256SUMS 自检 OK（190 无 PQ）；
install/ 清理了 11-04 的 184 残留（aov_v1.1.bin、cv184x bmodel），AOV_BUILD_INFO.txt
重写为本轮真实信息。完整主机回归 PASS：9 项 ASan/UBSan 套件（wakeup/platform_wakeup/
pq_load/pipeline_cleanup/detect_result/osd_detection/mode_boundary/stream_input/
stream_queue）、1000 分段 fd 基线、13 组媒体、7 组 LOW batch、MP4 尾部编辑。

**未上板**。190 板端验证顺序建议：出流 → 检测 → 录像 → LOW/STR 周期唤醒。风险点：
`aov_platform.c` RTC 域寄存器（0x05025000/26000/27000、WDT 0x0502d000）与 pinmux 偏移
0x98（BUTTON1）是 184 逆向值；190 dtsi RTC 基址一致、OpenSBI `cvitek_riscv.c` STR 用同一
RTC_CTRL_BASE、内核 CONFIG_SUSPEND=y 已开，但寄存器位移需上板确认。190 板端 sensor 外部
reset/pinmux 是否需要额外准备未知（cv190 profile 跳过 184 的 GPIO429）。SC2331 PQ 调优
bin 后续产出后放 `/mnt/sd/aov_cv190_sc2331.bin` 即生效。184 侧行为不变但本轮未在 184 SDK
重编验证。

2026-11-05 续：用户确认 190x + SC2331 实际使用 IIC0。已将 cv190-sc2331 profile 的
`s32BusId[0]` 从 1 改为 0；启动脚本的 190 板级准备只配置 IIC0 SCL/SDA，不再额外切
IIC1 pinmux；README/BOARD_STARTUP/aov_sensor.h 同步为 bus0。

2026-11-05 续：190 板端日志确认 SC2331 已用 bus0/i2c0x30 初始化成功，缺
`/mnt/sd/aov_cv190_sc2331.bin` 只是可选 PQ 告警；失败点在 `CVI_SYS_SetAOVMode(1)`。同时
dmesg 有 `reserved mem: failed to allocate memory for node 'rtos'`、`RTOS_CMDQU_SEND_WAIT timeout`、
`SYS_CMD_INFO_LINUX_INIT_DONE fail`，判断为 RTOS/cmdqu/AOV mode 路径未就绪，不是 sensor/PQ 问题。
用户确认 190x 的 AOV 暂不可用，本轮删除了 cv190 profile 专用容忍/降级逻辑，直接打开
`AOV_DEBUG_NO_SUSPEND=1`；该宏下 `aov_pipeline_set_aov_mode()` 不调用 `CVI_SYS_SetAOVMode`，
状态机只跑 HIGH FPS，不进入 LOW/STR/suspend。主机 `tests/run_record_mux_tests.py` 全 PASS；
RISC-V 重新编译安装，`install/aov_demo` SHA256 为
`b654817594c74aa883f65334fdd0ec05dd13ca5ee33e82717d2a35ad47bb150c`。

2026-11-05 续：板端 high-only 版本确认跳过 `SetAOVMode` 后仍只出首个 IDR，随后
`/proc/soph/vpss` 显示 Grp0 RecvCnt/SendOK 停在 1，dmesg 持续
`Grp(0) Chn(1) get chn frame null`，并有 `deferred SBM push timeout`。根因是 debug 分支
仍复用正常 AOV 的 `prepare_mode()`，在未真正 gate VI 输入的情况下做了 mode-boundary 的
VPSS StopGrp/StartGrp，CV190X 在线 VPSS/SBM 路径被卡住。修复：`AOV_DEBUG_NO_SUSPEND=1`
下改用 debug direct start，只设置 NORMAL 录像/OSD、StartGrp、StartRecvFrame、RequestIDR，
不做边界 drain 和 VPSS 重建。主机回归 PASS；RISC-V 重新编译安装，`install/aov_demo`
SHA256 为 `7bc0ff71c57a27ed3be919feadb4886a00d91c2a31a6127b72dda47858fe3628`。

2026-11-05 续：用户补充 CV190 的 VPSS CHN0 `u32WrapBufferSize` 需要 10。已将
`cv190-sc2331` profile 的 SBM slice wrap 从固定 5 改为 10，其他 profile 保持 5，并在启动日志
打印 `VPSS CHN0 wrap enabled: line=64 size=<n>` 便于板端确认。主机回归 PASS；RISC-V 重新编译
安装，`install/aov_demo` SHA256 为
`45842aea227d3bec2075bd08f4bbdec5c165da4a229b1bdca4f6762266ae500d`。

2026-11-05 续：长时间 high-only 录像中偶发
`record queue overflow/sequence gap: queued=8 ... recovering at IDR`。该日志来自应用侧 VENC
复制队列满或序号跳变保护，不是 VPSS/VENC 硬件断流；程序会清队列并等下个 IDR 恢复，录像会有短缺口。
为降低 SD/FAT 写入抖动和串口日志造成的背压，已将 `STREAM_QUEUE_DEPTH` 从 8 提到 60，并把
`VENC 60-frame payload` 统计改为 debug 日志（默认 info 不再每 60 帧打印）。

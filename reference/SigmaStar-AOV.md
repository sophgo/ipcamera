# SigmaStar AOV方案 技术问答汇总

> **日期**: 2026-07-07
> **平台**: SigmaStar SSC375系列 / Comake社区
> **SDK**: Ifado_IMSSV03C12

---

## 目录

1. [4M分辨率IPC芯片选型](#1-4m分辨率ipc芯片选型)
2. [AOV方案整体架构](#2-aov方案整体架构)
3. [AOV硬件架构：RTC vs MCU](#3-aov硬件架构rtc-vs-mcu)
4. [AOV时序与功耗](#4-aov时序与功耗)
5. [DDR在AOV期间的行为](#5-ddr在aov期间的行为)
6. [SD卡在AOV中的处理](#6-sd卡在aov中的处理)
7. [AOV中的Audio与OSD处理](#7-aov中的audio与osd处理)
8. [AOV低帧率与高帧率切换](#8-aov低帧率与高帧率切换)
9. [多唤醒源处理](#9-多唤醒源处理)
10. [AOV APP线程模型](#10-aov-app线程模型)
11. [AOV推理数据流](#11-aov推理数据流)

---

## 1. 4M分辨率IPC芯片选型

### 1.1 核心结论

| 芯片                |   4M支持   | 说明                                     |
| :------------------ | :--------: | ---------------------------------------- |
| **SSC335/SSC335DE** | ❌ 只能插值 | 非真4M，建议升级SSC375                   |
| **SSC337/SSC337DE** |   ✅ 真4M   | 经典方案，但已较老，需通过代理商获取资料 |
| **SSC375系列**      |   ✅ 支持   | SSC335升级替代，带AI能力                 |
| **SSC377DE**        |  ✅ 支持5M  | 带AI能力                                 |
| **SSC385/387系列**  |   ✅ 支持   | 较新平台                                 |
| **SSC306系列**      |   ✅ 支持   | 主打低功耗                               |
| **SSC309QL**        |   ✅ 支持   | Iford系列，D2开发板主控                  |

### 1.2 芯片命名规则

SSC375      → QFN88，内包64MB DDR2L
SSC375D     → QFN88，内包128M DDR3L
SSC375DE    → QFN128，内包128M DDR3L
SSC375QE    → QFN128，内包256M DDR3L

### 1.3 参考文档

- [33x可以做4M分辨率吗](https://dev.comake.online/home/article/3253)
- [IPC系列芯片管脚兼容介绍](https://dev.comake.online/home/article/9046)

---

## 2. AOV方案整体架构

### 2.1 什么是AOV？

AOV（Always On Video）基于 **STR（Suspend to RAM）休眠唤醒** 实现24小时低帧率持续录像。SOC大部分时间处于低功耗休眠状态，仅在需要抓取图像帧时短暂唤醒。

### 2.2 核心工作流程

MCU给SOC上电 → resume → sensor出流 → 取一帧YUV → AI推理
                                                    ↓
                                             有事件 → 切高帧率(15fps)
                                             无事件 → sensor sleep → echo mem → suspend

### 2.3 三种唤醒模式

|  唤醒模式   | 触发方式            | 行为                                          |
| :---------: | ------------------- | --------------------------------------------- |
|  **TIMER**  | RTC定时器（默认1s） | 唤醒→抓1帧→AI检测→无事件→再休眠，alive约100ms |
|   **PIR**   | PIR传感器           | 进入高帧率（15fps）持续录像，直到目标离开     |
| **PREVIEW** | 用户主动预览        | 持续高帧率出流，直到用户手动退出              |

### 2.4 参考文档

- [AOV演示程序说明](https://doc.comake.online/d2_sigdoc_zh/customer/IPC/Development/AOV_demo_zh.html)
- [AOV功能说明](https://doc.comake.online/d2_sigdoc_zh/customer/Common/Development/AOV_Guide_zh.html)

---

## 3. AOV硬件架构：RTC vs MCU

### 3.1 为什么不用内部RTC，而用外部MCU？

来自 [375 AOV为什么不用RTC方案](https://dev.comake.online/home/article/8109)：

|        原因         | 说明                                                       |
| :-----------------: | ---------------------------------------------------------- |
| ① RTC寄存器上电随机 | RTC SW0第一次上电有随机值，可能误判为resume流程            |
| ② RTC掉电保持时间长 | RTC断电后仍保持30s以上，DDR已清但STR Flag还在，导致DDR错误 |
| ③ MCU与DDR断电同步  | MCU和DDR断电几乎同步，用MCU替代RTC SW0更安全可靠           |

### 3.2 SOC与MCU交互流程

IPL阶段: 从MCU读取str_password
  → 0xCBA → resume流程（DDR内容保留）
  → 否则 → cold start（完全上电）

Linux阶段:
  → 高电量 → STR suspend（设置password=0xCBA，通知MCU断CPU电）
  → 低电量 → power off shutdown（CPU+DDR全断电）

### 3.3 RTC在休眠期间是否还电？

**是的，RTC一直保持供电。** RTC（AVDD_RTC）属于SOC的常供电电源域，功耗仅3.3V@3~4uA。

AOV休眠时电源域：
  AVDD_RTC — 常供电（RTC_IO4控制SOC电源，RTC_IO5控制DDR电源）
  SOC主体 — 每周期上下电
  DDR — AOV期间常电（自刷新）

### 3.4 参考文档

- [RTC电源功耗](https://dev.comake.online/home/article/9134)
- [MCU Timer唤醒SOC](https://dev.comake.online/home/article/6495)

---

## 4. AOV时序与功耗

### 4.1 Resume/Suspend各阶段耗时

来自 [375DE AOV suspend/resume耗时优化](https://dev.comake.online/home/article/8034)：

| 阶段                                    |   优化前   |   优化后   |
| :-------------------------------------- | :--------: | :--------: |
| **Resume**（上电→APP第一行代码）        |   ~90ms    |   ~60ms    |
| **Suspend**（echo mem→MCU收到断电通知） |   ~86ms    |   ~60ms    |
| **合计alive**                           | **~176ms** | **~120ms** |

### 4.2 各操作耗时明细

| 操作                        |     典型耗时     |
| :-------------------------- | :--------------: |
| IPL阶段                     |       ~6ms       |
| Kernel驱动resume            |      ~15ms       |
| Sensor曝光+出帧             |  ~33ms（30fps）  |
| VENC取一帧码流              | ~1ms（阻塞等待） |
| AI人形检测推理              |     ~20ms/帧     |
| MD动检                      |     ~2ms/帧      |
| 写SD卡一帧                  |      ~10ms       |
| Audio disable（不初始化时） |       ~0ms       |
| Audio初始化（不应做）       |   **~170ms** ❌   |

### 4.3 AOV 1s1帧下各配置alive时间实测

| 芯片配置                      | Alive时间 |
| :---------------------------- | :-------: |
| SSC308QE + SC4336P, 2M30      |  ~100ms   |
| SSC375DE 双目3M插4M（优化后） |  ~120ms   |
| SSC375DE 双目3M插4M（优化前） |  ~176ms   |
| SSC373 优化目标               |  <=68ms   |

### 4.4 参考文档

- [AOV场景功耗怎么分析](https://dev.comake.online/home/article/6548)
- [SSC373 AOV唤醒处理耗时](https://dev.comake.online/home/article/6392)
- [STR各阶段耗时debug指南](https://doc.comake.online/d2_sigdoc_zh/customer/Common/Development/STR_Time_consuming_Guide_zh.html)

---

## 5. DDR在AOV期间的行为

### 5.1 正常AOV模式：DDR保活（自刷新）

SOC进入STR休眠后，SOC主体下电，但 **DDR保持自刷新（Self-Refresh）状态**。

- RTC_IO5：DDR电源控制EN引脚，AOV期间软件控制IO5一直为高
- SOC部分整机功耗：**约5mW**（仅DDR自刷新 + RTC）

### 5.2 低电量模式：DDR下电

当电量过低时，SOC走power off shutdown（非STR），CPU + DDR同时断电。

### 5.3 参考文档

- [DDR保活电流影响因素](https://dev.comake.online/home/article/7960)

---

## 6. SD卡在AOV中的处理

### 6.1 SD卡电源管控逻辑

SD卡电源与AOV的resume/suspend周期关联：

AOV resume时 → SD卡上电唤醒，可正常读写
AOV suspend时 → SD卡下电休眠

### 6.2 support-runtime-pm配置

|   配置   | 行为                         | 说明                                  |
| :------: | ---------------------------- | ------------------------------------- |
| **=<1>** | SD卡上电后空闲**7s自动下电** | 跨多个AOV周期保持上电，减少初始化次数 |
| **=<0>** | 仅在**AOV suspend时下电**    | 每周期都上下电                        |

### 6.3 为什么开了Runtime-PM resume只要23us，关了就20~50ms？

**当Runtime-PM关闭（=<0）：**
- SD卡电源完全跟随AOV周期：suspend时物理断电，resume时重新上电+完整初始化
- 每次resume都要走完整的SD卡识别流程（CMD0→CMD8→ACMD41→CMD2→CMD3）
- 耗时：**20~50ms**

**当Runtime-PM开启（=<1）：**
- SD卡电源**不跟随AOV周期**：suspend后保持通电，7s内都不断电
- resume时SD卡还通着电，只需恢复寄存器状态
- 耗时：**~23us**

```c
// Runtime-PM关闭时的resume回调
static int sdmmc_resume(struct device *dev) {
    gpio_set_value(pwr_pad, 1);     // 重新上电
    msleep(pwr_on_delay);           // 1ms
    mmc_power_up(host);             // 完整初始化 ← 20~50ms
    mmc_rescan(host);
    return 0;
}

// Runtime-PM开启时的resume回调（7s内）
static int sdmmc_resume(struct device *dev) {
    sdmmc_restore_regs(host);       // 只需恢复寄存器 ← 23us
    return 0;
}
```

### 6.4 7s超时在AOV 1s1帧下是否能达到？

**一般达不到。** 因为STR休眠时内核时间冻结，Runtime-PM的计时器不走：

AOV周期 = [alive 100ms, 时间走] → [STR 900ms, 时间冻结] 每周期实际走动: 100ms 要达到7s超时需要: 7000ms / 100ms = 70个周期 = 70秒墙钟时间

且只要AOV alive期间有写卡操作，计时器就重置归零。

### 6.5 Runtime-PM与SD常电的关系和区别

| 场景                  | Runtime-PM <1>                 | SD常电         |
| :-------------------- | :----------------------------- | :------------- |
| AOV频繁写卡           | 卡一直通电（7s计时器不断重置） | 卡一直通电     |
| AOV长时间无事件不写卡 | 70秒后自动下电省电             | 一直通电耗电   |
| 从AOV退出到高帧率     | 写卡停止后7s自动下电           | 一直通电       |
| 性能                  | 23us（7s内）                   | 23us           |
| 硬件改动              | 无                             | 需要改供电电路 |
| 热插拔支持            | 标准支持                       | 需要额外处理   |

### 6.6 Linux Kernel是否原生支持SD Runtime-PM？

**不支持。** 这是SigmaStar在BSP中的客制化：

| 功能                       | Linux主线 | SigmaStar BSP |
| :------------------------- | :-------- | :------------ |
| support-runtime-pm dts属性 | 无        | 客制化添加    |
| sdmmc_runtime sysfs接口    | 无        | 动态开关      |
| AOV周期联动上下电          | 无        | PM框架集成    |

### 6.7 参考文档

- [SDMMC AOV模式配置](https://dev.comake.online/home/article/9547)
- [关于AOV时SD卡FAQ](https://dev.comake.online/home/article/6264)
- [sdmmc模块suspend时间过长](https://dev.comake.online/home/article/8881)

## 7. AOV中的Audio与OSD处理

### 7.1 Audio：AOV期间必须Disable

来自 [AOV resume阶段耗时优化(Audio模块)](https://dev.comake.online/home/article/7258)：

实际案例：客户发现AOV resume耗时高达430ms，排查后发现Audio模块占用了~170ms。

**原因**：AOV唤醒不足1s，根本不会涉及Audio业务，但Audio驱动在resume时做了完整初始化。

**解决方案**：

```c
// AOV低帧率期间：彻底Disable Audio
MI_AI_DisableChnGroup(AiDevId, chnGrpIdx);
MI_AI_Close(AiDevId);
MI_AO_Close(AoDevId);

// 触发事件切到高帧率后：再Enable
MI_AI_Open(AiDevId, &stAiAttr);
MI_AI_EnableChnGroup(AiDevId, chnGrpIdx);
MI_AO_Open(AoDevId, &stAoAttr);
```

优化后：resume耗时从430ms降至**90ms**。

### 7.2 OSD：每帧独立attach，时间窗口极窄

AOV模式下每次唤醒VENC只编一帧，OSD要在这极短时间内完成attach→编码→detach。

**问题1：OSD内容长时间不更新**

- 参考：[375DE RGN OSD问题](https://dev.comake.online/home/article/7682)
- 原因：VENC申请MMA内存失败导致OSD attach时序错乱
- 解决：给VENC分配private pool

**问题2：OSD时间跳秒**

- 参考：[AOV OSD跳秒问题](https://dev.comake.online/home/article/8582)
- Realtime bind模式下，RGN会提前enqueue，OSD更新来不及
- 解决：suspend前更新时间为当前+alarm；唤醒后drop首帧+强制I帧

### 7.3 参考文档

- [AE稳定前停止后级数据处理](https://dev.comake.online/home/article/7615)

## 8. AOV低帧率与高帧率切换

### 8.1 Pipeline不需要销毁重建

**低→高帧率**（[375 AOV QA](https://dev.comake.online/home/article/6147)）： 只需要不对sensor设置sleep mode即可，让sensor保持继续出流；后级的MI模块可以继续处理。**不需要重新休眠再唤醒。**

**高→低帧率**： 设置sensor为sleep mode，SOC走suspend流程，等下次唤醒就是低帧率。

### 8.2 注意事项

- AOV高低帧率使用**不同iqbin**（AWB收敛时间不同）
- 切换时需清除pipeline中遗留的上一周期数据
- 可通过MI_VENC_SetChnAttr动态调整VENC帧率

### 8.3 参考文档

- [动态设置帧率接口](https://dev.comake.online/home/article/9309)
- [清除pipeline遗留数据](https://dev.comake.online/home/article/6077)

## 9. 多唤醒源处理

### 9.1 SDK唤醒源检测API

```c
ST_WakeupType_e wakeup = ST_Common_AovWakeupCheck(&aov_handle);
// E_ST_WAKEUP_TIMER    — 定时器唤醒
// E_ST_WAKEUP_PIR      — PIR唤醒
// E_ST_WAKEUP_PREVIEW  — 用户预览唤醒
```

### 9.2 优先级

**PREVIEW（最高）> PIR（中）> TIMER（最低）**

### 9.3 MCU缓存方案

SOC休眠期间，MCU缓存PIR/WiFi事件，SOC resume后通过UART查询：

MCU侧：保持事件状态，不立即触发RTC_IO SOC侧：resume后发查询"有无事件？" → MCU回复 → 决策

### 9.4 参考文档

- [SOC上下电方案](https://doc.comake.online/d2_sigdoc_zh/customer/Common/Development/SOC_power_scheme_zh.html)

## 10. AOV APP线程模型

### 10.1 典型四线程架构

社区文档中明确描述了三个线程的协作关系（[375 AOV QA 6.3](https://dev.comake.online/home/article/6147#6.3)）：

```
Thread 1: get_frame_thread
  → select()阻塞等VENC有帧
  → 有帧时取出，通知detect_thread
  → 无帧时阻塞（sensor sleep后自然阻塞）

Thread 2: stream_consume_thread（写卡）
  → wait_for_completion()阻塞
  → 收到信号写一次SD卡
  → 回到阻塞

Thread 3: detect_thread（AI推理）
  → wait_for_completion()阻塞
  → 收到信号推理一次
  → 回到阻塞

Thread 4: state_switch_thread（决策）
  → 等detect完成
  → 确保stream_consume完成
  → 决策：suspend还是继续高帧率
```

### 10.2 线程间同步机制

```c
DECLARE_COMPLETION(frame_ready);            // get_frame → consume
DECLARE_COMPLETION(frame_ready_for_detect); // get_frame → detect
DECLARE_COMPLETION(detect_done);            // detect → state_switch
DECLARE_COMPLETION(frame_consumed);         // consume → state_switch
```

### 10.3 怎样保证每周期只处理一帧？

**核心机制不是"退出loop"，而是"阻塞+冻结"：**

1. **Sensor只出一帧**就进sleep mode → VENC无帧 → get_frame的select()自然阻塞
2. **detect_thread用完成量阻塞** → 没有complete就一直等
3. **STR休眠时kernel冻结所有线程** → resume后从冻结点继续
4. **state_switch确保所有线程处理完才suspend**

社区原文：

> **对于应用程序来说，resume的时候就是suspend程序的下面一行，因为resume的时候会保持之前的代码运行状态继续运行下去。**

### 10.4 一段AOV周期的完整线程时序

```
时间(ms)  0    10    20    30    40    50    60    70    80    90    1000
          │     │     │     │     │     │     │     │     │     │      │
MCU上电    ●
Resume    ═════╗
Sensor出流     ║███
get_frame      ║   ●取帧●→ 回到select()阻塞
detect         ║         ●推理●
consume        ║              ●写卡●
state_switch   ║                    ●决策→suspend
Set sleep      ║                         ●
echo mem       ║                              ●
Freeze线程     ║                               ●←全部冻结在此
SOC下电        ╚════════════════════════════════╝
                                                ↑ 900ms STR
                                                ↓
MCU再次上电   ●
Resume        ═════╗
解冻线程           ║←get_frame从select()处继续
Sensor出流         ║███
get_frame          ║   ●取帧●→ ...
```

### 10.5 关于"只取一帧"的实现方式

**方案一：VENC stop/start**

```c
// suspend前：停掉VENC
MI_VENC_StopRecvPic(venc_chn);
// resume后：reset → start
MI_VENC_ResetChn(venc_chn);
MI_VENC_StartRecvPic(venc_chn);
// get_frame取一帧后就退出循环
frame_count = 0;
while (frame_count < 1) {
    MI_VENC_GetStream(venc_chn, &stream, timeout);
    process_frame(stream);
    frame_count++;
}
```

**方案二：VENC设置编码帧数限制**

```c
MI_VENC_SetFrameCnt(venc_chn, 1);
MI_VENC_StartRecvPic(venc_chn);
// 编完一帧后自动停止
```

**方案三：不stop VENC，resume后先清残留帧**

```c
// resume后先丢弃残留帧
while (MI_VENC_GetStream(venc_chn, &stream, 10) == MI_SUCCESS) {
    MI_VENC_ReleaseStream(venc_chn, &stream); // 丢弃
}
// 再取当前有效帧
MI_VENC_GetStream(venc_chn, &stream, timeout);
process_and_save(stream);
```

### 10.6 参考文档

- [375 AOV QA](https://dev.comake.online/home/article/6147)
- [VENC首帧耗时优化](https://dev.comake.online/home/article/7882)
- [AOV休眠唤醒对线程影响](https://dev.comake.online/home/article/3904)

## 11. AOV推理数据流

### 11.1 喂给AI的是码流还是YUV？

**喂的是YUV原始图像数据，不是H264/H265编码码流。**

社区文档明确说明：

> **每次AOV每一路都会取2张YUV送给人行检测算法，做检测** — [375DE VENC首帧耗时优化](https://dev.comake.online/home/article/7882)

> **数据是512\*288的YUV图像数据** — [AOV人车移动检测耗时优化](https://dev.comake.online/home/article/8388)

### 11.2 数据流架构

```c
Sensor → VIF → ISP → SCL ─┬→ VENC → H264码流 → 存储/推流
                           │
                           └→ 取YUV帧 → AI推理引擎 → 检测结果
```

### 11.3 为什么不用码流做推理？

| 数据格式 | 大小（1080P） | 需要解码？      | 适用AI？      |
| :------- | :------------ | :-------------- | :------------ |
| YUV420   | ~3MB/帧       | 无须解码        | 直接送IPU推理 |
| H264 I帧 | ~50KB/帧      | 需硬件解码回YUV | 多了解码环节  |

### 11.4 "取2帧YUV"到底哪来的两帧？

社区文档中"取2帧YUV"有两种实际含义：

**方式一：一帧当前新帧 + 一帧上一周期缓存的旧帧**

```
AOV周期1: 取YUV_1 → AI推理 → 保存YUV_1到内存 → suspend
AOV周期2: 取YUV_2 → AI推理(YUV_2 + 内存中YUV_1) → diff判断移动
```

**方式二：Sensor持续出流，连续取2帧后suspend**

```
resume → sensor持续15fps出流
→ 第1帧YUV → AI推理1
→ 第2帧YUV → AI推理2（两帧diff）
→ 检测完成 → sensor sleep → suspend
```

### 11.5 AI推理耗时参考

| 模型                   | 输入尺寸    | 单帧推理耗时      |
| :--------------------- | :---------- | :---------------- |
| 人形检测（spdy48.img） | 512x288 YUV | ~20ms             |
| 人车移动检测           | 512x288 YUV | ~35ms（含预处理） |
| MD动检（硬件VDF）      | 硬件加速    | ~2ms              |

### 11.6 参考文档

- [VENC取到首帧耗时优化](https://dev.comake.online/home/article/7882)
- [AOV人车移动检测耗时优化](https://dev.comake.online/home/article/8388)

## 附录：完整参考文档索引

| 主题                     | 链接                                                         |
| :----------------------- | :----------------------------------------------------------- |
| 芯片选型-4M分辨率        | https://dev.comake.online/home/article/3253                  |
| 芯片选型-管脚兼容        | https://dev.comake.online/home/article/9046                  |
| AOV演示程序说明          | https://doc.comake.online/d2_sigdoc_zh/customer/IPC/Development/AOV_demo_zh.html |
| AOV功能说明              | https://doc.comake.online/d2_sigdoc_zh/customer/Common/Development/AOV_Guide_zh.html |
| 375 AOV功耗优化          | https://dev.comake.online/home/article/8134                  |
| 375 AOV问题处理          | https://dev.comake.online/home/article/8096                  |
| 为什么不用RTC方案        | https://dev.comake.online/home/article/8109                  |
| RTC电源功耗              | https://dev.comake.online/home/article/9134                  |
| MCU Timer唤醒SOC         | https://dev.comake.online/home/article/6495                  |
| 375DE耗时优化            | https://dev.comake.online/home/article/8034                  |
| DDR保活电流              | https://dev.comake.online/home/article/7960                  |
| SDMMC AOV模式配置        | https://dev.comake.online/home/article/9547                  |
| 关于AOV时SD卡FAQ         | https://dev.comake.online/home/article/6264                  |
| sdmmc模块suspend时间过长 | https://dev.comake.online/home/article/8881                  |
| Audio耗时优化            | https://dev.comake.online/home/article/7258                  |
| 375DE RGN OSD问题        | https://dev.comake.online/home/article/7682                  |
| AOV OSD跳秒问题          | https://dev.comake.online/home/article/8582                  |
| AE稳定前停止后级处理     | https://dev.comake.online/home/article/7615                  |
| 375 AOV帧率切换QA        | https://dev.comake.online/home/article/6147                  |
| 动态设置帧率接口         | https://dev.comake.online/home/article/9309                  |
| 清除pipeline遗留数据     | https://dev.comake.online/home/article/6077                  |
| AOV卡死问题分析          | https://dev.comake.online/home/article/9532                  |
| SOC上下电方案            | https://doc.comake.online/d2_sigdoc_zh/customer/Common/Development/SOC_power_scheme_zh.html |
| VENC首帧耗时优化         | https://dev.comake.online/home/article/7882                  |
| AOV场景功耗分析          | https://dev.comake.online/home/article/6548                  |
| STR各阶段耗时debug       | https://doc.comake.online/d2_sigdoc_zh/customer/Common/Development/STR_Time_consuming_Guide_zh.html |
| Sensor Sleep Mode        | https://dev.comake.online/home/article/7695                  |

**说明**：本文档基于Comake社区（[https://dev.comake.online](https://dev.comake.online/)）公开文档整理，所有引用均标注了原始文档链接。
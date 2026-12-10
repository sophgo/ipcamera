# 2026-10-27 SD 恢复时序与错误处理

> 本文是2026-10-27的阶段记录。“本次”、旧应用hash和日志字段指当时版本，不能作为当前应用的部署校验值。旧补丁记录见 [patch/history/linux_5.10](../../patch/history/linux_5.10/README.md)，当前 SDK 不需要再应用该历史补丁；当前行为见 [项目README](../../README.md)。

这是撤回旧SD策略后，针对板端日志的源码修改记录。旧策略及独立构建入口已清理；旧脚本和补丁的开发机归档位置为 `conversation_archive/01a16763-2d09-7f73-96da-cffe0768e01e/retired_sd_kernel/`，位于本应用仓库之外，不作为客户使用当前补丁的依赖。
本次直接修改 SDK 的 `linux_5.10`，未编译、打包或更新任何镜像；由用户编译和板端验证。

本次已验证的源码改动归档在 [patch/history/linux_5.10](../../patch/history/linux_5.10/README.md)，供历史追溯或迁移分析。补丁管理入口为 [patch/README.md](../../patch/README.md)，包含当前必需补丁和历史归档。

## 板端证据

- 用户编译的 `install/soc_cv1842cp_wevb_0015a_spinor/boot.spinor` 已解包确认包含撤回结果：内核时间 2026-10-27 15:37:16，FIT 时间 15:38:05。内核和 DTB 与 SDK 构建输出一致，旧 AOV SD 属性/日志已消失，`mmc-always-power-on` 保留。
- 本次板端第 46～48 轮正常，第 49 轮 STR 恢复后先出现 CMD8、CMD55 的 `0x18000` 命令超时，再报告 `error -110 doing runtime resume`。
- 随后出现 CMD17、CMD12 超时和 `card_busy_detect status: 0x700`。`0x700` 是 READY + STBY（state 3），不是 PRG（state 7）。正常读写需要 READY + TRAN，典型状态为 `0x900`。
- 应用仍报告录像同步成功并进入 STR；下一次恢复约 10994ms，随后 VENC 取流失败。能确认 SD 错误发生在先，不能仅据这些日志确定 SD 故障如何影响媒体链路。

## 源码问题与改动

`linux_5.10/drivers/mmc/core/sd.c`：

- SDK 的 `mmc_power_up_resume()` 去掉两次上电/时钟稳定等待，`mmc_go_idle_resume()` 去掉 CMD0 前后的等待，ACMD41 恢复变体也缩短轮询等待。CV184X SD 当前通过这些快速恢复函数重新初始化卡。
- 仅对 `cvitek,cv184x-sd`，挂起改用正常 `mmc_power_off()`，恢复改用正常 `mmc_power_up()` 与 `mmc_sd_init_card()`。这仍是原有重新初始化路线，恢复正常时序，不采用旧方案的跨 STR 保留卡状态。默认 `power_delay_ms=10`，这两次等待会增加约 20ms，另有 CMD0/断电等待；实际开销由板端测量。
- 原 `_mmc_sd_resume()` 无论初始化是否成功，都清除 suspended；原 runtime resume 回调又始终返回 0。现在仅成功才清除 suspended，失败如实返回给 PM 框架。
- CV184X SD 在 STR 前先取得 runtime PM 引用，确认恢复成功，在块队列已暂停、持有 host 的情况下检查 CMD13 的 READY/TRAN/错误位；失败或忙卡拒绝 STR。PM 引用在成功/失败路径均配对释放。

`linux_5.10/drivers/mmc/core/block.c`：

- `mmc_get_card()` 不能把 runtime resume 的错误传给块队列。新增 SD suspended 检查，在分区切换和数据请求前返回块 I/O 错误，避免向初始化失败的卡继续下发请求。已有的普通块错误复位恢复流程不变。

`linux_5.10/drivers/mmc/host/cvitek/sdhci-cv184x.c`：

- 时钟诊断原用 `(reg & 0x4) >> 3`，结果恒为 0；时钟驱动定义 SD0 enable 为 bit 3。改为读取 `BIT(3)`，不改变硬件时钟设置。

没有修改设备树、公共 MMC 结构或 `mmc_sd_hw_reset()`，也没有重新引入旧的 fixed-supply 复位限制。
正常等待被省略是可疑原因，尚未通过板端对照确认为 CMD8/CMD55 超时根因。
失败后阻止 I/O/STR 是明确的保护行为，不代表具备故障后自动恢复能力；复测应从重启后的干净状态开始。

## 用户编译后的验证

初次 SD 恢复应出现一次：

```text
mmc0: SD resume uses standard power/CMD0 timing
```

先确认冷启动读卡/挂载正常，再运行 TIMER 循环，超过此前的 49 轮并观察长期运行。
若恢复仍失败，应返回 I/O 错误或拒绝后续 STR，日志可能出现 `SD resume unavailable before STR` 或 `SD not ready before STR`。

这次板端应用日志没有当前源码的 `console drain=` 字段，需要核对实际应用版本；不能据 `record synced` 字样确认运行的同步代码。
当时本地 `ipcamera/install/aov_demo` MD5 为 `05edb84eb31b4b1b1589bf6525e6d3ae`（此前生成，本次未重新编译）；该旧值不用于当前应用校验。

新版采集脚本另外记录应用 MD5、实际运行文件、SD runtime PM/ios 和 VI/VPSS/VENC/VB 状态。
复制 `scripts/collect_aov_diag.sh` 到板端后，异常时通过 SSH 执行：

```sh
sh /mnt/sd/collect_aov_diag.sh
cat /tmp/aov_diag.txt
```

源码修改阶段完成了 `git diff --check` 和内核 checkpatch 静态检查（0 errors/0 warnings）；助手未执行编译。

## 用户编译和复测进展

用户已编译并上板：内核时间 2026-10-27 17:32:55、FIT 时间 17:33:44。当前 boot.spinor 解包后与 SDK Image 一致，包含本次新增标记，CIMG/FIT 校验通过。用户重启后手动 STR 捕获 `[71.041166] mmc0: SD resume uses standard power/CMD0 timing`，镜像编入及恢复分支实际执行均已确认。该标记在初始化之前打印，不能单独证明初始化或读卡完成。

手动脚本中的旧 `dd iflag=direct` 被板上 BusyBox 拒绝，读操作未执行，这不是 SD 错误证据。`scripts/verify_sd_resume.sh` 已改为恢复后 sync、清除页缓存再用普通 dd 只读 4KiB；助手仅做 shell 语法和 WDT 序列核对，没有在主机执行休眠脚本，也未编译或打包。用户随后在同次开机的第二次 STR 执行新版，dd 返回 `1+0 records in/out` 并报告 `SD read completed successfully`，恢复后读卡验证通过。标记仍为首次 STR 的 71.041166 时间戳，因为 pr_info_once 每次开机只打印一次，第二次没有新的初始化跟踪日志。该结果确认脚本兼容和本次恢复后 I/O 可用，长期录像稳定性仍需 AOV 循环验证。

用户补充：先跑过 1000 轮 AOV 未复现，随后才重启做上述手动验证。新增第 1000～1003 轮日志显示第 1000 轮完成录像/同步，第 1001、1002 轮 AI、VENC、录像/同步均成功并完成 STR 恢复，第 1003 轮完成录像/同步并进入休眠；含睡眠的恢复耗时约 834～871ms。至少 1000 轮的阶段基线验证目标已完成，当前内核可作为后续常供电/保留卡状态优化的对照。该结果仍不能单独确认省略等待为根因，或从这项耗时推断醒着阶段及功耗；跨卡型和更长时间的产品可靠性未验证。

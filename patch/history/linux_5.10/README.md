# linux_5.10 补丁

本页为历史归档。当前 SDK 已包含等效 SD resume 修正，首次编译 SDK 不需要应用本补丁；活跃补丁见 [patch/README](../../README.md)，完整编译流程见 [项目 README](../../../README.md#2-编译)。下文仅保留旧基线、旧应用方法与验证记录。

## 0001：CV184X SD 恢复时序与错误处理

文件：[0001-cv184x-sd-resume-timing-and-error-handling.patch](0001-cv184x-sd-resume-timing-and-error-handling.patch)。归档日期：2026-10-27。

| 项目 | 记录 |
|---|---|
| SDK 仓库目录 | `linux_5.10` |
| 基线提交 | `cd5b7003c5dab3d85a766ccac55842c5624db02b` |
| 基线提交标题 | `[feat](linux):pwr_gpio6 for test time` |
| 内核版本 | Linux 5.10.4，CV184X SDK 分支 |
| 适用板型 | 已验证 `cv1842cp_wevb_0015a_spinor`，ARM，CV2003 sensor |
| 改动范围 | 三个源文件，58 行新增、6 行删除 |
| 补丁依赖 | 本 SDK 基线上无需其他本地补丁；需要既有 PM/MMC 和 CV184X 驱动接口 |
| 当前状态 | SDK 源码已应用，未提交；归档文件与当前三文件 diff 一致 |

### 问题及行为

撤回旧 SD 策略后，板端第 49 轮 STR 恢复出现 CMD8/CMD55 命令超时、`mmc0: error -110 doing runtime resume`，随后 CMD17/CMD12 失败，卡状态为 READY/STBY `0x700`。应用继续 STR 后恢复约 11 秒，随后 VENC 取流失败。SD 错误发生在先，对媒体停帧的完整因果关系尚未确认。

- `drivers/mmc/core/sd.c`：识别 `cvitek,cv184x-sd`，挂起采用正常 `mmc_power_off()`，恢复采用 `mmc_power_up()` 和 `mmc_sd_init_card()`，恢复被 SDK 快速路径省略的上电、CMD0 和 ACMD41 等待。STR 前先确认 runtime resume 成功并通过 CMD13 检查 READY/TRAN/错误位；失败拒绝 STR。
- SD 通用错误处理：仅初始化成功才清除 suspended，runtime resume 返回实际错误。
- `drivers/mmc/core/block.c`：向仍 suspended 的 SD 卡启动请求时返回 `MMC_REQ_FAILED_TO_START`，补上 `mmc_get_card()` 无法传递 runtime resume 错误的缺口。
- `drivers/mmc/host/cvitek/sdhci-cv184x.c`：时钟诊断读取 SD0 enable 的 bit 3，修正原来恒为零的打印，不改变时钟配置。

此补丁保存经过联合验证的时序和失败保护改动，没有拆开隔离验证。它仍沿用重新初始化卡的恢复路线，会增加醒着阶段的等待；用户期望的常供电、跨 STR 保留卡状态优化尚未实现。没有 DTS 改动，也没有修改公共 MMC 结构或普通 `mmc_sd_hw_reset()` 恢复流程。

基础 DTS 中的 `mmc-always-power-on` 保留，当前内核未找到解析该属性的实现；物理常供电与软件保留卡状态应分别确认。旧 `kernel/aov-sd-runtime-pm.patch` 等已撤回补丁不是本补丁的前置依赖。

### 历史应用方法

以下命令只用于旧 SDK 基线复现或迁移分析，不要在当前 SDK 首次编译时执行。将 `ipcamera/patch/` 放在新 SDK 对应位置，从新 SDK 顶层执行校验，再进入该 SDK 的 `linux_5.10` 仓库检查并应用：

```sh
(cd ipcamera/patch/history/linux_5.10 && sha256sum -c SHA256SUMS)
cd linux_5.10
git status --short
git rev-parse HEAD
git apply --check ../ipcamera/patch/history/linux_5.10/0001-cv184x-sd-resume-timing-and-error-handling.patch
git apply ../ipcamera/patch/history/linux_5.10/0001-cv184x-sd-resume-timing-and-error-handling.patch
git diff --check
git diff --stat
```

以上是新 SDK 中尚未应用补丁的流程。当前 SDK 已有改动，重复应用会失败。可以在 `linux_5.10` 中只读核对：

```sh
git apply --reverse --check ../ipcamera/patch/history/linux_5.10/0001-cv184x-sd-resume-timing-and-error-handling.patch
```

新版 SDK 基线不同时，即便 `--check` 通过，也需核对 MMC PM 调用顺序、`pm_runtime_resume_and_get()`、SD 初始化接口、设备树 compatible 和 SD0 时钟位定义；应用成功不能替代功能验证。发生冲突时先按新 SDK 人工适配，再保存适配后的补丁及新基线。

需要回退本补丁时，从对应 SDK 的 `linux_5.10` 仓库执行：

```sh
git apply --reverse --check ../ipcamera/patch/history/linux_5.10/0001-cv184x-sd-resume-timing-and-error-handling.patch
git apply --reverse ../ipcamera/patch/history/linux_5.10/0001-cv184x-sd-resume-timing-and-error-handling.patch
```

后续存在依赖补丁时先逆序回退依赖项；检查失败时核对当地改动，避免覆盖其他工作。

### 验证记录

- 源码静态检查：`git diff --check`、内核 checkpatch，0 errors、0 warnings。
- 归档检查：在临时目录还原上述基线的三个文件，检查/应用补丁后与当前 SDK 三文件逐字节一致；检查/回退后与基线一致。当前 SDK 反向应用检查通过，补丁 SHA256 校验通过。
- 用户编译并烧录：内核时间 `2026-10-27 17:32:55`，FIT 时间 `17:33:44`；实际 `boot.spinor` 包含新增标记，解出的 Image 与 SDK 构建输出一致，CIMG/FIT 校验通过。
- 已验证镜像：`install/soc_cv1842cp_wevb_0015a_spinor/boot.spinor`，SHA256 `e42e24204325d882457e015398686031c62d3c766821b968e923cfaeaf294fc4`。这是本次用户构建产物的标识，迁移后重编译的镜像无需保持相同 hash。
- 板端：用户先运行超过 1000 轮 TIMER AOV，未复现。所贴第 1000～1003 轮录像、同步及循环继续正常，第 1003 轮日志截止于进入休眠；所贴恢复耗时含 STR 睡眠约 834～871ms。
- 随后重启手动验证：出现 `mmc0: SD resume uses standard power/CMD0 timing`，确认恢复分支执行。标记每次开机仅打印一次，且位于初始化之前。
- 再次手动 STR 后，`sync`、清除页缓存、普通 `dd` 读取 SD 4KiB 成功，验证脚本报告 `SD read completed successfully`。板上 BusyBox 不支持 `iflag=direct`，脚本已适配。

这版已通过此次 1000 轮阶段基线验证。尚未单独证实省略等待是唯一根因；跨卡型、产品长期可靠性及醒着阶段/功耗测量仍未完成。归档过程中没有编译、打包、烧录或修改 SDK 源码。

后续复测与诊断参考 [SD_RESUME_DEBUG.md](../../../docs/history/SD_RESUME_DEBUG.md) 和 [scripts/README.md](../../../scripts/README.md)。当前脚本位于 `ipcamera/scripts/`；迁移时携带整个 `ipcamera`，可保留这些验证工具和应用记录。

# FSBL AOV 补丁

适用当前 v6.3.2 SDK，fsbl 基线 `14256ba59c95000bcbf245b53d63a1dd9974f8a0`（`v6.3.2` 分支，提交说明为 `[fix](fsbl):caculate time for fsbl`）。

## 补丁列表

- 默认补丁：
  - `0001-fsbl-quiet-resume-log-default.patch`：减少 FSBL resume 串口日志与 `console_init` 开销。
  - `0002-fsbl-add-rtc-low-power-suspend-sequence.patch`：在 STR suspend 路径加入 RTC owner Jira/wiki 记录的 CV1842CP RTC 域低功耗序列，目标是对齐 `wakealarm + echo mem` 场景下约 `0.34mA` 的休眠电流口径；默认应用，需上板复测 WDT/RTC 唤醒路径与休眠电流。

## 0001 作用

FSBL 默认打开 `AOV_REDUCE_TIME`：`LOG_LEVEL` 降为 1，并定义 `CONFIG_AOV_REDUCE_TIME`。每次 STR 恢复的串口输出因此去掉以下内容：

- `print_sram_log()` 回放的整段 BL2 SRAM 日志（`SRAM Log:` 块，含 `I:EP:0x3050134/0x0.` 等数十行）
- 恢复路径 `plat_primary_suspend()` 里的 `console_init()`
- 全部 `NOTICE`/`INFO`/`VERBOSE`：`[BL2] FSBL`、`fip_param1`、`boot src`、`st_on_reason`、`ddr resume`、`PLLS.`、`sys_switch_all_to_pll`、`Disable C906L CLK`、`WE=0x...`、`CPU :0 ... suspended/resumed`、`BMSP: cpu ... resumed`、PSCI 电源域表、`ddr_data_rate`

保留 `ERROR` 与 `WARN`。同时补回旧 SDK 的两条时间戳：`platform_setup()` 的 `WARN("T: %u")` 和 `platform_warmentry()` 的 `WARN("ET:%u")`，`WARN` 不受该开关影响，每次唤醒仍有 FSBL 进出时间可在串口对照，用于分析唤醒耗时。

`Makefile` 用 `?=` 赋值，需要完整启动日志时回退：

```sh
make AOV_REDUCE_TIME=n ...        # 命令行
AOV_REDUCE_TIME=n make ...        # 环境变量
```

## 与旧 SDK 的关系

旧 SDK `mars3_master_aov_0203` 没有 `AOV_REDUCE_TIME` 宏，靠 `LOG_LEVEL := 1` 硬编码加逐行手工注释（`//print_sram_log()`、`// console_init(...)`、约 20 条 NOTICE/INFO）达到同样效果。新 SDK 把这些手工注释收编成开关但默认未启用。本补丁启用该开关，效果覆盖旧 SDK 的全部手工注释，并保留旧 SDK 的 T/ET 时间戳。

内核侧 `cv184x-mipi-rx` 的 `start set snsr_mclk[1]` / `Requested clock value` 为 `dev_err`，两版 SDK 相同，不在本补丁范围。

## 0002：RTC 休眠功耗优化

`rtc_power_saving_settings_for_suspend()` 本身已在每次 STR suspend 前执行 RTC 域省功耗设置。`0002` 在保留现有 LDO 降压、power-off sequence 扩展等公共设置的基础上，追加 RTC owner 记录的更激进寄存器序列：

- `0x05025084/0x05025080`：关闭 MCU domain 电源相关配置。
- `0x05025098`：SRAM sleep。
- `0x05025028`：使能 suspend 期间关闭 25M clock 并进入 sleep。
- `0x05026490/0x0502648c`：触发内部 macro 进入更低功耗模式。
- `0x050250ac`：保持 RTC reset 状态。

该序列来自徐建鑫 Jira/wiki 备注，原始板端流程为设置 RTC 时间、配置 `wakealarm`、执行 `echo mem > /sys/power/state`，备注电流为 `0.34mA 1842cp`。这笔补丁已进入默认 `series`，应用后必须重编 boot 镜像并重新确认 WDT/RTC 唤醒路径与休眠电流。

## 应用与检查

在 SDK 顶层按 `series` 顺序执行默认补丁；`--keep-non-patch` 用于保留提交标题里的 `[fix]` 前缀：

```sh
while read patch; do
  git -C fsbl am --keep-non-patch "../ipcamera/patch/fsbl/${patch}"
done < ipcamera/patch/fsbl/series
```

本工作区已包含修正，可逐笔做只读反向检查：

```sh
git -C fsbl apply --reverse --check ../ipcamera/patch/fsbl/0001-fsbl-quiet-resume-log-default.patch
git -C fsbl apply --reverse --check ../ipcamera/patch/fsbl/0002-fsbl-add-rtc-low-power-suspend-sequence.patch
```

从本目录执行 `sha256sum -c SHA256SUMS` 校验补丁。

## 验证

- 默认 `AOV_REDUCE_TIME=y` 时 FSBL `LOG_LEVEL=1`；`make AOV_REDUCE_TIME=n` 与环境变量导出两种方式均回退到 `LOG_LEVEL=3`。
- `bl2` dry-run 确认编译行包含 `-DLOG_LEVEL=1` 与 `-DCONFIG_AOV_REDUCE_TIME`（46 处）。
- `LOG_LEVEL_WARNING` 为 1，`WARN()` 在 `LOG_LEVEL=1` 下仍编译进来，T/ET 时间戳保留。
- 基线副本 `14256ba` 上 `git apply --check`、应用后两个文件与工作区逐字节一致、反向检查通过；工作区反向检查亦通过。
- `0002` 已通过 `git diff --check`；作为默认 RTC 休眠功耗补丁保存，未编译 FSBL 镜像、未生成 `boot.spinor`、未上板测电流。

## 更新板端

该补丁进入 **FSBL / BL31 / BL32，即 boot 镜像**，需重新编译 FSBL 并更新板端 `boot.spinor`；仅替换 `aov_demo` 不生效。修改了 `CFLAGS`，重编前需清理 FSBL 输出：

```sh
make fsbl-clean
make build_all
```

`0001` 不解决第 8 轮 WDT 超周期退出问题，只是减少唤醒窗口内的串口输出与 `console_init` 开销。`0002` 是 RTC 域省功耗配置，合入后必须重新确认 WDT/RTC 唤醒路径。

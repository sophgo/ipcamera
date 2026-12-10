# FSBL 恢复日志静默

2026-11-02，当前 v6.3.2 SDK，fsbl 仓库 `v6.3.2` 分支。基线 `14256ba`，改动当前提交为 `ff27bba`；用户 reset 前的同内容提交为 `8fd5493`，部分历史检查日志保留该旧提交号。

## 问题

切换到当前 SDK 后，每次 STR 唤醒的串口输出比原 SDK `mars3_master_aov_0203` 多出数十行：

```
[BL2] FSBL cv184x:g14256ba-dirty:...
INFO:    fip_param1: param_cksum=... param2_loadaddr=...
SRAM Log: ========================================
 I:EP:0x3050134/0x0.      ← 数十条
 ...
SRAM Log end: ====================================
boot src: 0xce02
st_on_reason=40090009
ddr resume... / Data rate=2133. / ddr resume end
PLLS. / PLLE. / sys_switch_all_to_pll... / Disable C906L CLK.
CPU :0 bm_pwr_domain_suspend_finish
BMSP: cpu 0x80000000: N smcs, N erets N cpu resume requests
```

这些日志在 1000 ms 的唤醒周期内占用串口和 `console_init` 时间。应用侧一次 `console drain` 实测 55 ms，而整轮醒着预算约 933 ms。

## 根因

新 SDK 默认 `LOG_LEVEL=3` 且未定义 `CONFIG_AOV_REDUCE_TIME`，`print_sram_log()` 在 `cv_bl2_setup.c:628` 生效，恢复路径 `plat_primary_suspend()` 也调用 `console_init()`。

旧 SDK 没有 `AOV_REDUCE_TIME` 宏，是 `LOG_LEVEL := 1` 硬编码加逐行手工注释（`//print_sram_log()`、`// console_init(...)` 及约 20 条 NOTICE/INFO）实现同样效果。

## 修改

| 文件 | 改动 |
|---|---|
| `fsbl/Makefile` | 新增 `AOV_REDUCE_TIME ?= y`，默认启用；命令行或环境变量可回退 |
| `plat/cvitek/cv184x/common/cv_bl2_setup.c` | `platform_setup()` 加回 `WARN("T: %u")`；`platform_warmentry()` 加回 `WARN("ET:%u")` |

`CONFIG_AOV_REDUCE_TIME` 已存在于 `fsbl/Makefile:475` 与 8 处 `#ifdef`（`debug.h`、`cv_bl2_setup.c`、`cv_pm.c`、`psci_common.c`、`ddr/phy_pll_init.c`），本补丁只负责启用。

## 验证

| 检查 | 结果 |
|---|---|
| 默认开关 | `LOG_LEVEL=1` |
| 命令行回退 | `make AOV_REDUCE_TIME=n` → `LOG_LEVEL=3` |
| 环境变量回退 | `AOV_REDUCE_TIME=n make` → `LOG_LEVEL=3` |
| 编译宏下发 | `bl2` dry-run 中 `-DCONFIG_AOV_REDUCE_TIME` 出现 46 次，`-DLOG_LEVEL=1` |
| WARN 保留 | `LOG_LEVEL_WARNING` 为 1，`WARN()` 在 `LOG_LEVEL=1` 下仍编译 |
| 补丁应用 | 基线 `14256ba` 副本 `git apply --check` 通过，应用后两文件与工作区逐字节一致 |
| 补丁反向 | 基线副本与工作区 `git apply --reverse --check` 均通过 |

见 [fsbl_checks.log](fsbl_checks.log)、[commit_message.txt](commit_message.txt)。

## 范围

未编译 FSBL 镜像、未生成 `boot.spinor`、未上板。改动进入 FSBL/BL31/BL32，需要 `make fsbl-clean` 后重新编译并按 SDK 流程更新板端 boot 镜像；只替换 `aov_demo` 不生效。

内核侧 `cv184x-mipi-rx` 的 `start set snsr_mclk[1]` / `Requested clock value` 是 `dev_err`，两版 SDK 相同，不在本改动范围。

本改动减少唤醒窗口内的串口与 `console_init` 开销，但不解决第 8 轮 WDT 超周期退出（`WDT expired again before STR`），该问题仍需独立定位。

归档补丁见 [patch/fsbl](../../patch/fsbl/README.md)。

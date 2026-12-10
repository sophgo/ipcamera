# 模式边界 PTS 时钟修正回归

2026-10-30，基于 `55e5b6dc` 加检测初始化失败清理的后续工作区修改。SDK 迁移整体定位见 [新旧 SDK 切换故障定位](../2026-10-30-sdk-migration/README.md)，画布修正见 [停组画布占用修正](../2026-10-30-canvas-fix/README.md)。

## 问题与修正

应用在模式边界用 `CLOCK_REALTIME` 取截断时间过滤边界前的旧编码帧。当前 v6.3.2 SDK 的 `osal_gettimeofday()`（`osdrv/interdrv/osal/src/linux/kernel/osal_timer.c`）改用 `ktime_get_raw_ts64()`，VI/VPSS 采集与 SBM VENC 的 PTS 随之变为 `CLOCK_MONOTONIC_RAW` 微秒；原 SDK 同函数为 `ktime_get_real_ts64()`（实时时钟），两版实现已分别核对。旧实现把 RAW PTS 与系统时间边界混比：RAW 计数远小于 epoch 微秒，边界后的新帧也会一直小于截断值，新 IDR 无法接受，模式切换不能完成。

按用户确认只适配当前 SDK、不兼容旧版：`prepare_mode()` 的截断时间改为 `CLOCK_MONOTONIC_RAW`，`aov_record_pts_before()` 的参数与注释改为与 VENC 同时钟的通用 `cutoff_us`；32 位模差比较逻辑保持。录像日期、OSD 时间与 LOW 播放时间轴继续使用系统时间/BOOTTIME，不受影响。模式边界日志新增 `PTS clock=CLOCK_MONOTONIC_RAW cutoff=<值>`，启动日志标注边界时钟，便于板端核对。

## 验证

| 检查 | 结果与证据 |
| --- | --- |
| 修复前复现 | mock RAW/REALTIME 双时钟后，旧实现的截断值为系统时间，断言 `min_venc_pts == RAW` 失败；见 [before_test.log](before_test.log) |
| 专项边界回归 | RAW 截断、旧 IDR 过滤并重请求、新 IDR 接受进队；向前/向后校时不影响过滤；模拟 STR（RAW 仅醒着推进、墙钟大幅前进）；32 位截断与 64 位 PTS、计数回绕；RAW 时钟失败则模式准备失败。原 startup/8 轮 OSD 边界/BUTTON/HIGH 重触发/重启失败用例保留。见 [after_test.log](after_test.log) |
| 完整主机回归 | 9 项 ASan/UBSan 套件（wakeup、platform_wakeup、pq_load、pipeline_cleanup、detect_result、osd_detection、mode_boundary、stream_input、stream_queue）、13 组媒体用例、7 组 LOW RAM 批写、1000 分段 20 session fd 基线、MP4 尾部编辑全部通过。见 [host_regression.log](host_regression.log) |
| 全量 ARM 应用构建 | `make clean` 后以当前配套 SDK 的 ARM musl GCC 11.3.0 完整重编 11 个应用源文件、链接及安装，无编译/链接警告。见 [workspace_build.log](workspace_build.log)、[workspace_install.log](workspace_install.log) |
| 安装与 ELF | 八项安装 SHA256 通过；工作区与安装副本逐字节一致，ARM ELF32 hard-float，musl loader；二进制含新边界时钟日志标记。见 [install_checks.log](install_checks.log)、[elf.log](elf.log)、[install.SHA256SUMS](install.SHA256SUMS) |

环境为 `ASAN_OPTIONS=detect_leaks=0`、`UBSAN_OPTIONS=halt_on_error=1`，没有独立 LSan 结论。新增用例在既有 `tests/mode_boundary_test.c`，由 `python3 -B tests/run_record_mux_tests.py` 全量入口调用；测试以 mock `clock_gettime`/`time` 驱动实际 `aov_state.c`/`aov_record.c`/`aov_osd.c` 源码。

当前工作区和安装应用均为 4610292 字节，MD5 `cd34284cfbf30b185a4477461c5c3c1d`，SHA256 `22b2ddb2492fd21b836c8e29b08147af24a957099e2fbe09efa9f92a4b4ed85e`。临时产物 `/tmp/aov-raw-pts-hublf4ia`（修复前后对照）与 `/tmp/aov-raw-pts-final`（最终构建），关键日志已归档。

本轮为主机 mock 回归与 ARM 应用构建，未上板。当时板端 LOW→HIGH 切换还依赖 [画布修正](../../patch/history/osdrv/README.md) 的 `cv184x_vpss.ko` 重编；当前 SDK 主线已包含该修正，不需要再应用历史 osdrv patch。C906L `memory-region` 缺失与 WDT 超周期为独立遗留项。既有板端证据保留原版本和范围。

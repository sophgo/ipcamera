# 板端启动与诊断脚本

应用安装产物位于 `ipcamera/install/`，包含aov_demo、PQ、字体许可及诊断脚本；默认业务库静态链接，系统运行库仍由配套rootfs提供，见[依赖说明](../docs/DEPENDENCIES.md)。工程内模型/PQ、启动脚本和 SHA256SUMS 已由 `make install` 一并提供，完整复制步骤见[项目README](../README.md)。SDK 内核产物由 SDK 流程输出到顶层 `install/soc_cv1842cp_wevb_0015a_spinor/`；应用目录里的旧 `kernel/`、`install/kernel/` 和 `install/kernel-sd-baseline/` 已清理。必需 SDK 补丁与历史记录见 [../patch/README.md](../patch/README.md)。

## 日常启动

`run_aov_demo.sh` 对应 CV1842CP WEvB 0015a SPI NOR / CV2003：保留用户的 5 条 sensor pinmux 命令和 GPIO429 reset 低电平 1 秒时序，默认前台启动 `aov_demo`。板端执行：

```sh
cd /mnt/sd
chmod +x ./aov_demo
sh ./run_aov_demo.sh
```

默认保留系统时间；需要校时时给脚本传入正确本地时间参数，执行 `date -s` 和 `hwclock -w`。该入口不创建旧 `stream/` 目录，不给每轮 AOV 增加 shell 操作。运行资源、可选校时和停止方式见 [板端启动](../docs/BOARD_STARTUP.md)。

## 停止输出诊断

历史板日志曾在约第62轮失去应用输出，固件仍持续完成STR到第69轮，未见当时的SD超时。UART 发送队列堵塞是待验证的假设，不能据此认定整机已经停止。

准备程序、模型和PQ，并将 `install/run_aov_debug.sh`、`install/collect_aov_diag.sh` 复制到板端 `/mnt/sd`。保持现有多媒体模块初始化，先停止已有应用，再启动诊断版本：

```sh
killall aov_demo
cd /mnt/sd
sh ./run_aov_debug.sh
```

启动脚本拒绝与已有 aov_demo 同时运行。它只改变应用 stdout/stderr 的去向，AI、录像和 STR 路径仍运行。日志写 `/tmp/aov_demo.log`；板端应确认 `/tmp` 为 RAM 文件系统。不要把这份日志改写到 SD，也不要从串口 `tail -f` 全量回放它。

通过 SSH 检查进度：

```sh
tail -n 20 /tmp/aov_demo.log
```

观察超过原来的 69 轮，之后再超过 226 轮。应用日志仍增长，说明串口上没输出时应用仍在运行。如果日志也停止，立即通过 SSH 执行：

```sh
sh /mnt/sd/collect_aov_diag.sh
cat /tmp/aov_diag.txt
```

收集报告后保留该文件，以及 `/tmp/aov_demo.log`；重启会丢失 RAM 中的报告。如果串口与 SSH 均无响应，需要进一步定位系统/固件阶段，不能将没有用户态日志当作 tty 阻塞的确证。

报告中重点检查 `aov_state` 线程：停在 tty/n_tty 写入路径支持输出阻塞假设；停在媒体 ioctl/wait queue 则结合日志最后的取图/取流阶段定位；停在 suspend 或设备恢复路径则继续查 PM。其他业务线程在 LOW 的条件变量等待是正常行为。

当前应用默认逐轮LOW/全部唤醒源打印，STR前尽量排空串口：依次尝试stdout/stderr的flush及队列/硬件排空，每路轮询上限500ms，已空即继续；stdout失败则跳过stderr，失败仍继续STR，恢复后打印提示。旧50ms轮询预算及每30轮限频均已撤回，上限不限制阻塞stdio写入/驱动ioctl。其他内核/固件输出仍可能造成交错。`run_aov_debug.sh`可将应用stdout/stderr写到RAM文件，通过SSH查看，文件输出不轮询UART。默认逐步骤日志已开启，错误日志继续无条件输出。该脚本用于短时诊断，日志未轮转，长测前需另行安排容量。

## 手动确认 SD 恢复分支

重启后保持正常板级模块初始化，先不运行 AOV 应用。复制 `scripts/verify_sd_resume.sh` 到 `/mnt/sd`，执行：

```sh
sh /mnt/sd/verify_sd_resume.sh
```

脚本使用与应用和正常 ipcamera_aov 相同的十条 WDT 命令，sync 后进入一次 STR，恢复后再次 sync 并通过 `drop_caches=1` 清除页缓存，再对 `/dev/mmcblk0` 作 4KiB 只读，触发延后的 SD runtime resume。使用普通 `dd`，兼容板上的 BusyBox。完整 dmesg 保存在 `/tmp/aov_sd_resume_dmesg.txt`，终端只显示 SD 相关条目。sync 会同步已有缓存；后续读卡步骤只读取数据，不修改 SD 内容。无需重新编译内核或应用。

出现 `mmc0: SD resume uses standard power/CMD0 timing` 才证明执行到了新增恢复分支。脚本只作路径确认，不替代带录像的长期 AOV 测试。它不会清空 dmesg；该标记每次开机只打印一次。

旧脚本的 `iflag=direct` 已在板上报告不支持，该命令没有执行读卡。这是工具选项问题，不能据此判断 SD 故障。新版已改用清除页缓存后普通读取；也可在已恢复的终端中手动执行：

```sh
sync
echo 1 >/proc/sys/vm/drop_caches
dd if=/dev/mmcblk0 of=/dev/null bs=4096 count=1
dmesg | grep -F 'SD resume uses standard power/CMD0 timing'
```
## OSD 字体生成

`python3 scripts/generate_aov_osd_font.py` 用开发机的Pillow和Go-Bold/Go-Mono 28px生成 `include/aov_osd_font.h`。仅修改字体时需要运行；普通编译和板端运行使用已内嵌的掩码，不依赖字体文件或字体引擎。字体许可在 `resources/GO_FONT_LICENSE.txt`，`make install` 会同时提供许可文本。

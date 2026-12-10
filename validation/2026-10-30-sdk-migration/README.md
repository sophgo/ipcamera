# 新旧 SDK 切换故障定位

2026-10-30。用户提供当前 SDK 的 `session_200_29678055600_0` 启动、两次 TIMER 恢复及人形触发后的退出日志。对照 SDK 为 `/data/jigang.wang/mars3_master_aov_0203`，当前 SDK 为 `/data/jigang.wang/cv184x_v6.3.2_branch_aov`。本记录为源码、静态库和本地打包镜像核对及主机逻辑验证，尚未修改 SDK 或完成修复板测。

下文保留修正前的定位记录。后续用户授权先修画布，当前 VPSS 源码和主机回归已完成，见 [画布修正](../2026-10-30-canvas-fix/README.md)；驱动编译/板测待用户执行，C906L 内存问题暂缓。

## 日志支持的结论

启动 HIGH 录制 530 帧，300 个连续有效无人检测后切 LOW；前两次 TIMER 成功恢复，AI/录像帧接受及资源释放均返回 0。第三轮检测 `persons=1`，补写 3 个 LOW 帧、正常关闭 1fps 文件；LOW→HIGH 在更新 `NORMAL MODE` 后发生检测框 region 1 的 `hw_ref timeout`，随后状态机报 HIGH 切换失败并主动收尾退出。

本次致命位置为模式边界的检测框清空，不是检测阈值初始化失败或前两次 STR 失败。`Grp(0) not yet started` 出现在初始排空时，后续 VPSS 启动、出流成功。系统时间为 1970 年符合启动脚本不传参数时保留系统时间的行为。

| 日志 | 定位与版本差异 |
| --- | --- |
| `wait canvas[1] hw_ref timeout` | 新 SDK 增加画布地址占用查询，超时返回 BUSY；旧 SDK 检查 GOP 地址，等待后仍返回成功。应用在 StopGrp 后清框，停组保留的地址可被新查询持续视为占用 |
| `Failed to map memory region` | 新 SDK 的 `base` 设备树节点缺少旧版的 `memory-region = <&rtos_reserved>`，C906L 启动路径无法获得有效保留内存。两个本地 `boot.spinor` 内嵌 DTB 已核对此差异 |
| `Invalid WDR Exp Ratio Range(256 - 2048)` | 两边 PQ 文件一致，实际 AE 校验函数反汇编一致，允许范围为 128..1024；2048 越界。属于 PQ 参数告警，不是新 SDK 新增的限制，也不是这次退出点 |

`RGN_SDK_IOC_G_CTRL ... No such file or directory` 是 RGN ioctl 失败后打印的 `strerror(errno)` 文案；应结合前一条画布超时定位，不能由此判断模型或录像文件缺失。

## 画布失败路径

应用 [prepare_mode](../../../ipcamera/src/aov_state.c) 的顺序为暂停工人、门控/排空、StopGrp、更新录像模式/时间/模式字样、清空检测框，最后 StartGrp。

新驱动 [rgn_get_canvas_info](../../../osdrv/interdrv/rgn/driver/rgn.c) 调用 [vpss_is_rgn_addr_in_use](../../../osdrv/interdrv/vpss/driver/vpss_rgn_ctrl.c)，同时检查硬件 GOP 地址、通道保存的 RGN 配置地址和在线队列任务中的地址；没有根据组的启动状态区分停组残留配置。等待 101 次、每次 4ms 后返回 `ERR_RGN_BUSY`。该变化来自当前 osdrv 提交 `8729f089`（RGN canvas buffer sync design）。旧版最多等待约 501ms，但仍设置 `canvas_get=1`、返回 0，因此相同占用情形不会触发应用停止。

[vpss_stop_grp](../../../osdrv/interdrv/vpss/driver/vpss_sdk_layer.c) 停止并移除任务、释放缓冲，但不在此处清除 GOP 地址或 RGN 通道配置。停组后等待这些地址被新帧更新，存在无法自行前进的路径。现场尚未采集两个画布物理地址及命中的占用分支，不能声称已测得具体哪一个寄存器或队列项导致本次等待。

主机提取当前 SDK 的实际占用查询函数，配 OSAL/MMIO/队列 mock：停组后保留 GOP 地址、通道配置或队列快照的三个案例都返回 `in_use=1`；清除全部引用返回 0；运行中硬件引用仍返回 1。ASan/UBSan 与 `-Wall -Wextra -Werror` 通过，见 [canvas_reference_test.c](canvas_reference_test.c)、[构建命令](canvas_reference_build.log) 和 [结果](canvas_reference_test.log)。该测试复现查询逻辑，不是硬件 STR 复现。

修正应处理停组完成后的画布引用生命周期：结束实际任务并移除队列引用后，查询应区分保留配置/寄存器值和真正运行中的引用。不能直接取消所有 BUSY 保护。应用侧受控 detach/reattach 检测框也是可研究的适配路径，但必须同时验证资源、清框及首帧 OSD 边界，本轮未实施。

## C906L 内存差异

[cvitek_get_memory_region](../../../osdrv/interdrv/base/platform/linux/str_remoteproc.c) 从 `base.memory-region` 查询保留内存；当前 [base 节点](../../../build/boards/default/dts/cv184x/cv184x_base.dtsi) 没有该属性。获取失败后，base probe 只打印错误继续运行；切模式时 `start_c906l()` 以未取得的地址/长度执行 `memremap()`，打印映射失败，而 `base_set_aov_mode()` 没有向应用传递这个失败。因此应用的 AOV 设置成功日志不代表 C906L 成功启动。

从两个本地 `install/.../boot.spinor` 中提取 DTB 核对：旧版 `/base` 有 `memory-region`，新版没有；两边 memmap 都保留 C906L 从 `0x800a0000` 开始的 1MiB 区域。应恢复当前 AOV 运行所需的保留内存绑定，并重建对应设备树/固件验证。镜像 SHA256 见 [comparison.json](comparison.json)，此核对没有读取板端固件 hash，不把本地镜像与板端字节一致性当作已验收。

## PQ 告警

两边 `resources/isp/aov_v1.1.bin` 均为 135333 字节，SHA256 `c81886a15165fd5ed75a7185f63aca91516e71dbddb131f693f1d236d84b4265`。实际静态库的 [旧版 AE 校验](old_AE_CheckWDRExposureAttrValid.txt) 和 [新版 AE 校验](new_AE_CheckWDRExposureAttrValid.txt) 完全一致；代码中最大值比较为 1024，日志给出 2048。

SDK 还存在既有返回值问题：`AE_CheckWDRExposureAttrValid()` 返回 `CVI_BOOL`（unsigned char），错误时却返回 `CVI_FAILURE=-1`，转成 255；调用者用 `!valid` 检查，不能拒绝这条失败。BIN 导入代码调用 `CVI_ISP_SetWDRExposureAttr()` 时也没有检查其结果。因此 `ISP PQ loaded` 不能证明每个参数都通过校验。当前使用 LINEAR sensor，但不能据此将告警记成已修复；后续应以匹配 SDK 的 PQ 工具核对/导出参数，本轮没有改 PQ 或放宽 AE 校验。

## 对照证据与范围

- 两边 `aov_state.c`、`aov_osd.c` 和 PQ 字节一致；新旧仓库 HEAD、镜像/驱动/静态库校验见 [comparison.json](comparison.json)。本次阈值初始化修正没有触发该日志的失败路径。
- 源码差异：[RGN](rgn.c.diff)、[VPSS 占用查询](vpss_rgn_ctrl.c.diff)、[设备树](cv184x_base.dtsi.diff)。RGN diff 保留旧工作区已有的压缩长度修改，不把它混同于新超时行为。
- 新旧 SDK、应用、库和固件没有完全相同的基线。旧 SDK 的板测结果保留其原范围，不能自动作为新 SDK 的验收结果。
- 本轮只读比较 SDK，新增本记录、主机分析证据及研发记忆；没有修改/编译 SDK、重新编译应用、部署或提交。

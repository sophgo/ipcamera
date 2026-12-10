# VPSS 停组画布占用修正

本页为历史归档。当前 SDK 主线已包含等效 VPSS 停组画布修正，首次编译 SDK 不需要应用本补丁。旧补丁适用 v6.3.2 SDK 的 osdrv 基线 `d6cf34ae477f0c48ea9a6337338382155c85fa29`，只修改 `interdrv/vpss/driver/vpss_rgn_ctrl.c`；当时工作区通过 `git am` 应用并提交为 `742aaa48`。

## 作用

AOV 模式切换在 StopGrp 后清空检测框。组已停止，但 GOP 寄存器和 RGN 通道配置保留旧画布地址，原占用查询继续将这些地址判为使用中，导致 GetCanvasInfo 超时、LOW→HIGH 失败。

现在只在组运行时检查硬件寄存器和通道配置地址；停组完成后忽略这两类残留值。查询继续持有组锁，等待 StopGrp 的清理事务完成；在线队列中的任务引用始终检查，组停止时也不跳过。运行中的 BUSY/超时保护保留，RGN 驱动、应用状态机和画布内容没有修改。

C906L 保留内存问题按用户要求暂缓，本补丁不修改 DTS、C906L 或 PQ。

## 历史应用与检查

以下命令只用于旧 SDK 基线复现或迁移分析，不要在当前 SDK 首次编译时执行。在 SDK 顶层执行；`--keep-non-patch` 用于保留提交标题里的 `[fix]` 前缀：

```sh
git -C osdrv am --keep-non-patch ../ipcamera/patch/history/osdrv/0001-vpss-release-stopped-group-canvas-references.patch
```

已修改的工作区可只读检查反向应用，确认补丁已存在：

```sh
git -C osdrv apply --reverse --check ../ipcamera/patch/history/osdrv/0001-vpss-release-stopped-group-canvas-references.patch
```

从本目录执行 `sha256sum -c SHA256SUMS` 校验补丁。迁移到其他 SDK 时先核对函数、锁和停组清理流程，不直接放宽全部画布占用保护。

## 验证与更新板端

源码、补丁和主机验证完成，见 [修正记录](../../../validation/2026-10-30-canvas-fix/README.md)：

- 实际 SDK 的 VPSS 查询与 RGN GetCanvasInfo 函数配主机 mock，普通/压缩画布的停组残留引用、运行中和排队 BUSY、非法输入及并发停组等待通过 ASan/UBSan。
- 使用当前 ARM 工具链、真实内核头文件及原驱动编译参数完成 `-fsyntax-only` 检查；checkpatch 为 0 errors / 0 warnings。
- 基线副本的应用检查、应用、反向检查及结果逐字节匹配通过。

在 `ipcamera/` 执行 `python3 -B tests/run_sdk_canvas_tests.py` 可重跑专项测试；需要主机 Python 3、GCC 和配套新 SDK 源码，不需要 FFmpeg。

SDK 编译及更新板端由用户执行。修正进入 **`cv184x_vpss.ko`**，需要重新编译 SDK 并更新板端对应驱动；应用 `aov_demo` 无需为此改动重编。此轮没有生成新 `.ko` 或固件，也没有上板验收。

板端复测先观察数次 TIMER 恢复，再触发人形或 BUTTON1 的 LOW→HIGH→LOW，确认不再在清框时出现 `hw_ref timeout`，且模式字样、人形框和录像收尾正常；随后按原计划压测。C906L 映射告警仍可能出现，本轮没有宣称整套 SDK 的其他问题已修复。

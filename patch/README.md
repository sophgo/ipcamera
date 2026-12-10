# SDK 补丁与验证记录

当前首次编译 SDK 前只需应用 `build` 与 `fsbl` 两类补丁；`linux_5.10` 与 `osdrv` 的旧补丁已经移入 `history/`，仅作历史追溯，不再提示应用。完整构建步骤见 [README](../README.md#2-编译)。这里同时保留补丁的基线、作用和验证记录。活跃补丁目录与 SDK 中的仓库目录同名，补丁路径相对于对应仓库根目录。

## 必需补丁

| 仓库 | 补丁 | 状态 |
|---|---|---|
| [build](build/README.md) | `0001-enable-cv184x-qfn-sd-always-power-on.patch`、`0002-trim-aov-usb-eth-saradc-from-cv184x-spinor.patch` | CV184X QFN SD 节点打开 `mmc-always-power-on`；AOV 测试板裁剪 USB/ETH/SARADC；首次编译 SDK 前应用，重建 boot/kernel 后生效 |
| [fsbl](fsbl/README.md) | `0001-fsbl-quiet-resume-log-default.patch`、`0002-fsbl-add-rtc-low-power-suspend-sequence.patch` | 当前 v6.3.2 SDK 默认打开 `AOV_REDUCE_TIME` 并保留 T/ET 时间戳；同时加入 RTC owner 记录的 CV1842CP RTC 域低功耗序列；待用户编译 boot 镜像并上板复测 |

build 补丁覆盖 CV184X QFN SD 常供电设备树属性和 AOV 专用 defconfig 裁剪，fsbl 补丁覆盖 FSBL 恢复路径的日志开关和 RTC 域休眠功耗配置。C906L 内存问题按用户要求暂缓。此前 `ipcamera/kernel/` 内的 SD 保留状态策略已撤回，原目录已清理，旧脚本和补丁保存于`conversation_archive/01a16763-2d09-7f73-96da-cffe0768e01e/retired_sd_kernel/`（开发机历史归档，位于应用仓库之外）。按补丁各自记录的 SDK 基线应用，随后按对应板卡启用 suspend 并构建 SDK。

## 历史补丁

| 仓库 | 补丁 | 当前处理 |
|---|---|---|
| [history/linux_5.10](history/linux_5.10/README.md) | `0001-cv184x-sd-resume-timing-and-error-handling.patch` | 当前 SDK 已包含等效 SD resume 修正，不再应用；保留旧基线、验证和迁移记录 |
| [history/osdrv](history/osdrv/README.md) | `0001-vpss-release-stopped-group-canvas-references.patch` | 当前 SDK 主线已包含 VPSS 停组画布修正，不再应用；保留旧基线和验证记录 |

SDK 内核由 SDK 流程构建，产物位于 SDK 顶层 `install/soc_cv1842cp_wevb_0015a_spinor/`；`ipcamera/install/` 提供应用、模型、PQ、启动入口、字体许可和诊断脚本；系统运行库由配套 rootfs 提供，见 [当前依赖](../docs/DEPENDENCIES.md)。旧 `ipcamera/install/kernel/` 和 `ipcamera/install/kernel-sd-baseline/` 已删除。

## 管理约定

- 每个仓库单独编号：`0001-<description>.patch`、`0002-<description>.patch`。一个补丁保存一个可独立评审、验证的改动；同一验证组合可保存在一个补丁中。
- 每个仓库的 `README.md` 记录基线提交、改动目的、依赖、应用/回退方法及验证结果；`series` 按应用顺序列出补丁名；`SHA256SUMS` 保存补丁文件校验值。
- 使用相对于仓库根目录的 Git mail patch，保留完整 blob ID。正式应用补丁时默认使用 `git am --keep-non-patch` 在目标仓库形成 commit，避免只把 diff 留在他人工作区；`git apply --check` / `git apply --reverse --check` 只用于只读检查或临时验证。
- 已验证补丁保留原内容。后续优化或新版 SDK 适配另建补丁，记录依赖关系、适用基线以及取代的版本，并更新清单和校验值。
- 应用或适配补丁时，按照对应仓库说明先做应用检查。遇到 SDK 文件或接口变化，人工适配并重新验证，记录新的 SDK 基线。

编译、打包、烧录和板端验证由用户执行。

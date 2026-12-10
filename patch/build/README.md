# CV184X build 仓库补丁

适用当前 v6.3.2 SDK。首次编译 SDK 前按 `series` 顺序应用。当前包含两类改动：

- `0001-enable-cv184x-qfn-sd-always-power-on.patch`：build 基线 `3d8fc2552a61de5de8a63d209970cf6484cf7069`，修改 `boards/default/dts/cv184x/cv184x_asic_qfn.dtsi`，由临时提交 `cf7b0cba` 生成归档。
- `0002-trim-aov-usb-eth-saradc-from-cv184x-spinor.patch`：由 build 提交 `ebcb286` 生成归档并重写说明，修改 `boards/default/linux/cv184x_wevb_spinor_spinand_arm_defconfig`，用于 AOV 测试板裁剪 USB/ETH/SARADC。

## 作用

`0001`：当前 Linux MMC core 已支持 `mmc-always-power-on`，解析后会设置 `MMC_CAP2_ALWAYS_POWER_ON`；CV184X SDHCI 驱动也会据此减少上下电等待。当前 `cv1842cp_wevb_0015a_spinor` 通过 `cv184x_asic_qfn.dtsi` 覆盖 `&sd`，原来只设置 `no-1-8-v`，没有打开该属性。

本补丁在 CV184X QFN SD 节点增加：

```dts
mmc-always-power-on;
```

这只声明板级 SD 供电策略，实际常供电仍取决于硬件电路。

`0002`：AOV 1s STR 周期不需要 Linux USB、USB gadget/UVC/HID、USB WiFi、Ethernet 和 SARADC。实测关闭 USB/ETH/SARADC 后，USB/ETH PM callback 从普通周期中消失，`resume of devices` 从约 80ms 降到约 7ms。注意 CV184XSDK-1056 说明 USB 与 SARADC 共用上层时钟，关闭 USB 时必须同时关闭 `CONFIG_CVI_SARADC`，否则 SARADC 访问寄存器可能卡死。

## 应用与检查

在 SDK 顶层执行；`--keep-non-patch` 用于保留提交标题里的 `[fix]` 前缀：

```sh
git -C build am --keep-non-patch ../ipcamera/patch/build/0001-enable-cv184x-qfn-sd-always-power-on.patch
git -C build am --keep-non-patch ../ipcamera/patch/build/0002-trim-aov-usb-eth-saradc-from-cv184x-spinor.patch
```

若已经应用过，可只读检查反向应用确认：

```sh
git -C build apply --reverse --check ../ipcamera/patch/build/0001-enable-cv184x-qfn-sd-always-power-on.patch
git -C build apply --reverse --check ../ipcamera/patch/build/0002-trim-aov-usb-eth-saradc-from-cv184x-spinor.patch
```

从本目录执行 `sha256sum -c SHA256SUMS` 校验补丁。应用后需重新构建设备树/boot 镜像并烧录后生效；仅替换 `aov_demo` 不会改变 DTS。

## 验证

- `git diff --check` 通过。
- 源码核对：`drivers/mmc/core/host.c` 解析 `mmc-always-power-on`，`drivers/mmc/host/cvitek/sdhci-cv184x.c` 使用 `MMC_CAP2_ALWAYS_POWER_ON` 调整 SD 上下电等待。
- 当前 build 工作区从基线使用 `git am --keep-non-patch` 应用检查通过，提交标题保留 `[fix]`。
- `0002` 板端验证：USB/ETH callback 消失，`resume of devices` 降至约 7ms，`KREM` 降至约 8ms；`CONFIG_CVI_SARADC` 按 CV184XSDK-1056 同步关闭。
- 归档 SHA256 校验通过。

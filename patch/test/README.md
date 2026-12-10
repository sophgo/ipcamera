# 内部测试补丁

本目录只保存研发/测量用补丁，**不属于客户首次编译 SDK 必打补丁**。客户可见的必需补丁只看 `patch/README.md`、`patch/build/` 和 `patch/fsbl/`。

## AOV STR 分段 GPIO 测量

本目录的 GPIO marker patch 用于示波器测量 AOV STR 周期内各阶段耗时：

- `0001-fsbl-aov-awake-window-gpio-marker.patch`：应用到 `fsbl` 仓库，标记 FSBL/BLDS 阶段；
- `0002-ipcamera-aov-app-gpio-segment-marker.patch`：应用到 `ipcamera` 仓库，标记应用层 resume/STR 阶段；
- GPIOC16 对应 `PAD_MIPI_TXM2`，pinmux 寄存器 `0x030011A8`，功能值 `0x3`。

示波器预期波形：

- FSBL resume 段：ROM 跳入 FSBL 后尽早拉高，FSBL 跳回 warmboot/kernel 前拉低；
- 应用 active 段：应用从 `/sys/power/state` 返回后拉高，再次写入 `mem` 前拉低；
- BLDS suspend 末段：最终 RTC suspend request 前拉出一个短高脉冲，再拉低进入休眠，避免和下一轮 resume 高沿合并。

注意事项：

- 这是内部测量补丁，不默认应用，不进入 `patch/fsbl/series`。
- `PAD_MIPI_TXM2` 也可复用为 `SD1_D2` 等功能，应用前必须确认当前板级没有冲突。
- suspend 侧代码位于 `blds_main.c`；`0001` 已把 `blds-update` 挂到 `SUSPEND=y` 的 `all` 依赖中，避免 FIP 继续嵌入旧 `blds.bin`。
- 正式打测试补丁时也使用 `git am --keep-non-patch` 形成临时测试 commit；`git apply` 只用于检查或短时验证，验证结束应立即反向撤回。

手动应用示例：

```sh
git -C fsbl am --keep-non-patch ../ipcamera/patch/test/0001-fsbl-aov-awake-window-gpio-marker.patch
git -C ipcamera am --keep-non-patch patch/test/0002-ipcamera-aov-app-gpio-segment-marker.patch

clean_uboot
build_uboot

make -C ipcamera
make -C ipcamera install
```

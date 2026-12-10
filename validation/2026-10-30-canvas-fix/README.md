# 停组画布占用修正验证

2026-10-30，基于 osdrv `d6cf34ae477f0c48ea9a6337338382155c85fa29`。用户要求先修画布问题，C906L 内存问题暂缓。前因见 [SDK 切换定位](../2026-10-30-sdk-migration/README.md)。

## 修改

实际修改 SDK `osdrv/interdrv/vpss/driver/vpss_rgn_ctrl.c`。`vpss_is_rgn_addr_in_use()` 持有组锁：组运行时沿用 GOP 地址和通道配置检查；组停止后忽略这两类残留引用；在线队列中对应组的任务地址始终检查。StopGrp 的清理事务使用同一组锁，并发查询会等待其清理结束。

这使停组后清框能够取得画布，同时保留运行中和仍有排队引用的 BUSY 保护。RGN 的超时处理及应用模式边界保持原流程。补丁、基线和应用说明已归档到 [patch/history/osdrv](../../patch/history/osdrv/README.md)；当前 SDK 主线已包含该修正，不需要再应用历史补丁。

## 验证

| 检查 | 结果与证据 |
| --- | --- |
| 修复前复现 | 新增专项测试提取原 SDK 的实际查询/GetCanvasInfo 函数，停组残留地址仍判 busy，断言失败；见 [before_test.log](before_test.log) |
| 修复后主机回归 | 普通/压缩画布：停组残留 GOP 或配置地址可获取画布；运行中 GOP/配置、运行或停组时的在线排队引用仍返回 BUSY；等待仍为 101 次/404ms 模拟预算。非法 handle/layer 和重复 GetCanvasInfo 保护通过；见 [host_test.log](host_test.log) |
| 并发停组 | 真实 pthread 组锁模拟 StopGrp 清理事务；查询等待组锁，移除排队引用并解锁后才成功。该项为锁协议 mock，不是板端线程时序实测 |
| ARM 语法 | 当前 ARM musl GCC 11.3.0、真实内核头文件和已有驱动编译参数，`-fsyntax-only` 返回 0、无警告；见 [arm_syntax.log](arm_syntax.log) |
| 补丁 | checkpatch 0 errors / 0 warnings；从基线文件副本应用与反向检查通过，应用结果与当前源码逐字节一致。见 [checkpatch.log](checkpatch.log)、[patch_check.log](patch_check.log) |

专项测试为 [run_sdk_canvas_tests.py](../../tests/run_sdk_canvas_tests.py) 和 [sdk_canvas_test.c](../../tests/sdk_canvas_test.c)。前者运行时从 SDK 提取实际函数，避免只测试复制后未更新的实现。OSAL/MMIO/队列及 RGN 对象为主机 mock；锁使用真实 pthread。ASan/UBSan、`-Wall -Wextra -Werror` 通过，LSan 关闭。

当前修正文件 SHA256：`1a6e0d07d6c1cc3cb120fae0b35fe7dcc50996cd6116ad43e2d2639d449d3717`。最终主机产物 `/tmp/aov-sdk-canvas-o4dhioz5`；ARM 检查 `/tmp/aov-canvas-fix-ya85l0g8`，关键日志已归档。

## 板端状态

源码修正已完成，SDK 编译、驱动更新和板测由用户执行。修改进入 `cv184x_vpss.ko`，本轮没有生成新驱动/固件。`aov_demo` 与安装副本保持此前 SHA256 `e22f62b98f2ac2e66fd627474b50fc941d4d46efec942ac288f6095599f1c948`，此修正不要求重编应用。

需要在更新驱动后复测 LOW→HIGH→LOW 清框、模式/时间/人形框与录像，并继续压测，不能将主机结果当作硬件验收。C906L 内存、PQ 告警及其他 SDK 适配不在本轮修改范围；旧 SDK 的验收保留原记录。

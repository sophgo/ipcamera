# 检测初始化失败清理回归

2026-10-30，基于 `55e5b6dc` 的后续工作区修改。原交付验证和板端证据见 [最终记录](../2026-10-30-release-final/README.md)。

## 问题与修正

`aov_detect_init()` 在 `TDL_SetModelThreshold()` 返回错误后仍打印初始化成功并返回 0，应用可能使用未按配置设置的检测阈值。现在先调用检测清理入口，卸载模型、销毁并清空句柄，再返回 -1；主程序随后清理媒体和平台，在录像及业务线程初始化前退出。默认阈值仍为 0.60。

## 验证

| 检查 | 结果与证据 |
| --- | --- |
| 修复前复现 | 注入 SDK 阈值设置失败，旧实现返回成功，测试断言失败、进程 SIGABRT；见 [before_test.log](before_test.log) |
| 检测与主程序 | 句柄创建/模型加载/阈值设置故障，资源释放顺序、失败后拒绝推理、重新初始化、重复初始化/清理及真实 main 提前退出通过；保留原检测框/坐标/分数快照检查。见 [detect_result.log](detect_result.log) |
| 相关回归 | detect_result、pipeline_cleanup、mode_boundary 的 ASan/UBSan 通过；pipeline 覆盖既有 40 个 SDK 故障点和缺失 PQ，模式边界覆盖 LOW/HIGH/BUTTON 和退出。见 [host_regression.log](host_regression.log) |
| 全量 ARM 应用构建 | 清理旧 SDK 路径的对象文件，以当前配套 SDK 的 ARM musl GCC 11.3.0 完整重编 11 个应用源文件、链接及安装，无编译/链接警告。见 [workspace_build.log](workspace_build.log)、[workspace_install.log](workspace_install.log) |
| 安装与 ELF | 八项安装 SHA256 通过；应用与安装副本一致，ARM ELF32 hard-float，musl loader，动态依赖 libc/libstdc++/libgcc。见 [install_checks.log](install_checks.log)、[elf.log](elf.log)、[install.SHA256SUMS](install.SHA256SUMS) |

本轮执行三个相关主机测试，未重新执行不变的全媒体回归。检测测试编译使用 `-Wall -Wextra -Werror`；既有 pipeline mock 的未使用参数使用 `-Wno-unused-parameter`，完整构建命令保存在回归日志。环境为 `ASAN_OPTIONS=detect_leaks=0`、`UBSAN_OPTIONS=halt_on_error=1`；没有独立 LSan 结论。新增用例已在既有 `tests/detect_result_test.c` 中，由 `python3 -B tests/run_record_mux_tests.py` 的全量入口调用。

当前工作区和安装应用均为 4610292 字节，SHA256 `e22f62b98f2ac2e66fd627474b50fc941d4d46efec942ac288f6095599f1c948`。记录当前 SDK 路径下的全量构建结果，不与旧工作目录的二进制作逐字节复现承诺。临时测试产物为 `/tmp/aov-detect-init-r5of6q8g`，关键日志已归档。

TDL 推理及故障为主机 mock；main 使用实际源码，检测测试中的媒体/平台为生命周期 mock，pipeline_cleanup 则执行实际 pipeline 源码配 SDK mock。本轮没有部署或新增板端结果，也没有编译 SDK/内核。既有板端证据保留原版本和范围。

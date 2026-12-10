# 最终提交与本地验证

2026-10-30。原应用基线 `25de0a78`；本记录随资源、启动入口、文档整理和初始化失败清理修正一起提交，具体提交可用 `git log -1 -- validation/2026-10-30-release-final/README.md` 查询。已有版本、来源和许可资料保留。

## 改动

- 工程内提供模型、PQ、ARM32 musl FFmpeg/JPEG 补充库，默认构建不再依赖原参考应用或 RTSP 库。
- 安装提供运行资源、前台启动脚本与八项校验清单；删除自动部署脚本。
- 当前说明、历史资料、框图和验证记录统一索引；SDK 编译前应用当前必需 SDK 补丁，再选择板卡并启用 suspend。
- 修正 pipeline 初始化失败后跳过清理的问题；按成功取得的资源清理，结束 ISP 线程，避免调用未创建模块的销毁接口。

## 已完成的本地验证

| 检查 | 结果与证据 |
| --- | --- |
| 独立 ARM 构建/安装 | 干净源码目录仅链接配套 SDK 的 MPI、TDL、Sophon，不含原参考应用/RTSP/SDK 顶层 PQ；`make -j4 AI_LINK=static` 和 `make install` 通过，无编译或链接警告。见 [arm_build.log](arm_build.log) |
| 工作区构建/安装 | 当前应用及 `install/` 已更新，无编译或链接警告。见 [workspace_build.log](workspace_build.log) |
| 资源/补充库/SD 补丁校验 | 分别 2/125/1 项通过；所有 `scripts/*.sh` 语法通过。见 [checks.log](checks.log) |
| SD 补丁应用 | 在内核 HEAD 的三个文件副本执行 apply check、应用和反向 check，通过；结果逐字节匹配当前 SDK，当前板型与 `CONFIG_SUSPEND=y` 已核对。见 [sd_patch_check.log](sd_patch_check.log) |
| 初始化失败与重新初始化 | 实际 main/pipeline，40 个 SDK 故障点及缺失输入；每次退出后资源清零，再初始化、启动采集、结束 ISP 线程与重复清理通过。SDK 接口为主机 mock。见 [pipeline_cleanup.log](pipeline_cleanup.log) |
| 录像与状态回归 | ASan/UBSan 通过，包括唤醒、模式边界、检测/OSD、流队列、时间处理、LOW 批写、切段及完整解码。见 [host_regression.log](host_regression.log) |
| 40MiB 切段 | 主机实际 recorder 生成 41946500 字节首段、8389940 字节次段；两段均从 IDR 开始且完整解码 |
| 写满错误与 fd | 注入 ENOSPC，验证错误返回、释放缓存与 fd、重新初始化；1000 个 MP4、22 个 session 的 fd 回到初始 3 个。属于主机错误注入 |
| 安装产物 | 八项 SHA256 校验通过；本次清单见 [install.SHA256SUMS](install.SHA256SUMS) |

测试命令为 `python3 -B tests/run_record_mux_tests.py`；额外将 cleanup 测试按 `-Wall -Wextra -Werror` 编译运行。使用主机 GCC、FFmpeg 和 ASan/UBSan；当前环境关闭 LSan，不能据此宣称独立泄漏检测通过。

ARM 构建使用配套 GCC 11.3.0 的 `arm-none-linux-musleabihf-`，相当于 README 的 `CROSS_COMPILE_MUSL_ARM`。隔离目录 `/tmp/aov-final-build-bbmgylna/sdk/ipcamera`；回归素材 `/tmp/aov-record-regression-3ug77z86`，关键日志已归档，临时素材未纳入 Git。

当前工作区和安装副本均为 4553204 字节，SHA256 `57d93b5c681de524db51afe1b16066de4f9f6f71f1c39c3909c941ce4e678aba`。独立全量构建同为 4553204 字节，SHA256 `7a6facb9ea106eeed830f8a57a4a025b139cf603e948533509fb2a685f922c95`；分别记录，不宣称二进制逐字节复现。

## 板端运行与录像结果

| 记录 | 输入与结果 |
| --- | --- |
| [session_290](../2026-10-29-session_290-osd/README.md) | 9 段录像、1891 帧完整解码；模式字样、人形框与时间排版可见 |
| [session_316](../2026-10-30-release-step1/README.md#用户补充的-session_316-板端日志) | 300 个连续有效无人检测帧后进入 LOW，22 次 TIMER 恢复；人形触发 HIGH、无人回 LOW、模式切换补写与 SIGTERM 正常退出 |
| [session_341](../2026-10-30-release-step1/README.md#session_341-新入口运行验收) | 新脚本前台启动，保留系统时间；27 次 STR 返回，Ctrl+C 后补写 28 帧/1677458 字节并正常退出 |

本轮新增结果为 ARM 构建与主机回归；板端证据对应表中各 session。初始化清理的故障注入使用主机 SDK mock，具体故障点及重新初始化结果见 [pipeline_cleanup.log](pipeline_cleanup.log)。

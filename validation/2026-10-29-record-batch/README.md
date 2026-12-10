# Demo分段录像与LOW RAM批量落卡验证

> 阶段记录：本文的配置、旧产物hash及待验项反映对应开发时点。当前行为见[文档导航](../../docs/README.md)，最新OSD实际录像见[session_290](../2026-10-29-session_290-osd/README.md)；旧结果不自动覆盖后续版本。

2026-10-29。撤回单文件后端，基于30f525e6保留分段MP4与v1索引。默认目标1000ms/1fps、HIGH30fps；40MiB软上限、时长切段禁用、LOW30帧批量、8MiB节点/编码数据上限。

实际C源码配桌面FFmpeg，ASan/UBSan（不含LSan）通过：

- 原13组媒体时序、IDR、逐样本duration、索引及完整解码回归。
- LOW120帧只生成一个文件；首次29帧未创建LOW视频文件，索引大小/mtime不变；后续批次之间视频和索引大小/mtime也不变，30帧批次提交可完整解码。
- LOW7帧→HIGH1帧→LOW3帧，切换及退出补写；输出1fps/30fps/1fps，帧数与采集时间完整保留。
- 参数集变化前补写10帧，后续10帧单独开段并完整解码；此测试刻意变分辨率，旧session尺寸检查器不适用于变化后的第二段，未修改检查器范围。
- 异常退出：35帧仅30帧落卡，未收尾part含完整可解码30帧，RAM剩余5帧未出现在文件/索引。
- 合法H.264 filler使单帧达到2MiB；缓存最多3帧即提前落卡，24帧分为两文件，首文件达到40MiB后下个IDR切段，全部解码正常。
- 可配置5秒/0.2fps、HIGH25fps、4帧批次，模式/退出补写正常。
- 模拟批量写入ENOSPC：错误停止，RAM/fd释放、重复关闭与重新初始化通过；原1000真实MP4分段/20sessions计数仍稳定：基线3、录像最多6、退出3。
- wake/platform/state/OSD/FIFO/input与MP4字段隔离、畸形长度回归通过。

主回归日志：/tmp/aov_segment_batch_tests_20261029.log；产物：/tmp/aov-record-regression-1exaauq5。
ARM构建：/tmp/aov_segment_batch_build_20261029.log，无编译/链接警告错误。
install/aov_demo：4674932字节，MD5 `a867600ed8ba74f0fb0e829e2463f649`，SHA256 `fa491b2c79375ba441814525ffdebf088f785289c6ba1de72b39e8124d667cdf`。

以上是主机功能验证及ARM构建，未部署板端，不证明功耗下降、SD同步时延或真实掉电恢复。新版需上板至少90轮LOW和模式往返，观察每30帧batch synced以及不足30帧时切换/退出补写；然后夜间观察RAM/fd/卡余量。现有WDT超期诊断保持，批次写卡若超过1秒需结合实际日志分析。突然掉电/崩溃会丢失尚在RAM中的一批，默认约30秒；40MiB为等下个IDR的软上限。

## 后续RTSP禁用产物

用户随后要求暂时注释RTSP，后续参考ipcamera_aov接入。AOV_ENABLE_RTSP=0关闭RTSP初始化、启停、发流和实现编译，启动显示RTSP: disabled。状态/OSD/录像FIFO相关focused ASan/UBSan通过，应用对象无RTSP调用；未重跑未变化的媒体回归。当前安装二进制替代上面的RTSP启用产物：4401204字节，MD5 `e35b7e0e822f2a22c36579dcfa56ca66`，SHA256 `14965e11fa2708e9906071a3a2646034ee00ddf4a32cb790f8b90593d06b8c74`。构建日志/tmp/aov_disable_rtsp_build_20261029.log，无警告错误；focused记录/tmp/aov_disable_rtsp_tests_20261029.log。未部署板端。

## 串口排空策略修订产物

RTSP禁用版后续板测LOW90帧/三批同步成功，随后500ms串口排空保护主动退出；UART根因及与写卡的关系未确认。现改为共享50ms轮询、超时继续STR并在恢复后限频警告，普通LOW/TIMER首轮及每30轮汇总，批次/模式/按键/错误保留。WDT周期与真实业务/STR失败保护保持。

平台/控制台、模式边界及录像FIFO focused ASan/UBSan通过（不含LSan）；验证队列/HW繁忙、重复EINTR、两流共享预算、调度延迟但UART已空，及超时仍STR/有效TIMER证据。未修改媒体实现或重跑全套媒体回归。日志/tmp/aov_console_best_effort_tests_20261029.log；产物/tmp/aov-console-best-effort-hfoadcsq。ARM构建日志/tmp/aov_console_best_effort_build_20261029.log，无警告错误，RTSP仍禁用。

最新install/aov_demo：4401204字节，MD5 `ea1f1eeb88252e5a76a4c0c51a4c5b88`，SHA256 `82cab5574eb5390c8ba32ab1c3fa81fa55f512cbed9a87bf49be63d076cb69bb`。尚未上板；需超过120轮、观察批次同步并验证模式/正常退出补写。50ms只限制轮询，不限制已阻塞的stdio写入或驱动ioctl，不证明UART底层问题或功耗已改善。

## 完全移除串口检查的最新产物

用户明确取消50ms排空尝试，避免增加唤醒活跃时间。现在STR前没有串口检查、排空轮询、等待或控制台强制flush；普通LOW日志仍限频，必要业务/按键/WDT/真实STR检查保留。

现有platform_wakeup、mode_boundary、stream_queue ASan/UBSan通过（不含LSan）；日志/tmp/aov_no_console_tests_20261029.log，产物/tmp/aov-no-console-r03aqfi5。ARM构建/tmp/aov_no_console_build_20261029.log无警告错误；platform对象无ioctl/isatty/fileno/fflush引用，RTSP保持关闭。未重复未变化的全套媒体回归。

最新install/aov_demo：4401204字节，MD5 `e058f21a04baf42fd40938c2606dc9a7`，SHA256 `1dae85ac29e9079aea236d5975691804de2ca2b3c358c1d7f5dec5f1a515cba0`。尚未上板验证活跃时间或功耗；重新跑超过120轮及模式往返，确认批次同步和退出补写。

## 用户要求恢复STR前串口等待的当前产物

恢复两路stdout/stderr flush及共用50ms上限的TTY队列/硬件排空轮询，已空即STR，超时继续STR并在恢复后限频警告；旧500ms致命策略未恢复。50ms只限制轮询，其他输出源或超时仍可能交错。LOW日志限频、WDT/按键/录像行为保持。

platform_wakeup/mode_boundary/stream_queue ASan/UBSan通过（不含LSan），日志/tmp/aov_restore_console_tests_20261029.log；产物/tmp/aov-restore-console-5kemaccn。ARM构建/tmp/aov_restore_console_build_20261029.log无警告错误。最新install/aov_demo：4401204字节，MD5 `ea1f1eeb88252e5a76a4c0c51a4c5b88`，SHA256 `82cab5574eb5390c8ba32ab1c3fa81fa55f512cbed9a87bf49be63d076cb69bb`。与之前50ms版本字节一致，尚未部署；待板端确认日志可读性、30帧批次、120轮及模式往返。

## 唤醒源颜色标记的最新产物

来源显示为`>>> wakeup source: ... <<<`，终端加粗颜色：TIMER青、BUTTON绿、混合/其他黄、UNKNOWN红；来源后reset，重定向文件无颜色码。打印频率及50ms STR前排空不变。

现有platform_wakeup ASan/UBSan通过（不含LSan），/tmp/aov_wakeup_color_tests_20261029.log；ARM构建/tmp/aov_wakeup_color_build_20261029.log无警告错误。最新install/aov_demo 4401204字节，MD5 `fd8fcd95a018c0994534405ad4b9e0bc`，SHA256 `010abef9695735b5a41a27b68dc8f03bdec04ced60bbd67ab1ce297c9f162503`。未上板查看颜色效果，未重跑不变的媒体回归。

## 接入ISP PQ的最新产物

在ISP初始化后、运行线程前从/mnt/sd/aov_v1.1.bin读取完整文件并通过CVI_BIN_LoadParamFromBinEx导入ISP0，替代原来只有SetBinName登记路径的行为。仅启动加载一次；文件/读取/SDK失败报错并停止pipeline初始化。后续sensor30fps设置及既有录像/WDT/串口等待/颜色保持。install包含原135333字节PQ文件，MD5 `41e87963ea0a2c7b7785ba8db049a321`。

新增真实文件IO/ISP mock的pq_load测试，完整文件/ISP0/SDK拒绝/缺失/空/短文件通过；mode_boundary/platform_wakeup回归同样ASan/UBSan通过（不含LSan），日志/tmp/aov_pq_tests_20261029.log，产物/tmp/aov-pq-8lqyibm6。ARM构建/tmp/aov_pq_build_20261029.log无警告错误；应用4520404字节，MD5 `abd46460f8ac48633008c56f7bec468d`，SHA256 `5c42ca7c4f35ba251a638b63c093bbc2d9f22dc3f9bcb46479fc514203c89c56`。未实际执行板端SDK导入，PQ画质/跨STR保持待测；未重跑不变的全媒体回归。


## 2026-10-29 完整恢复最初逐轮日志与500ms串口保护

用户指出要求改回后仍看不到cycle439～449应用日志。此前恢复不完整：只恢复共享50ms尽力排空，仍保留AOV_VERBOSE_LOW_LOG=0的首轮/每30轮普通LOW/TIMER汇总。这些轮数不在打印点，因此应用成功步骤和TIMER来源被主动省略；不能将此片段认定为UART丢字。已向用户明确说明，恢复完整原策略，不再沿用50ms超时仍STR。

默认AOV_VERBOSE_LOW_LOG=1，每轮打印LOW取图/AI/取流/录像结果/释放及每次唤醒来源。STR前flush stdout/stderr，各终端独立500ms队列/硬件排空轮询预算，已空立即返回；超时/检查失败停止WDT、返回-2、拒绝STR并退出应用，原cycle90退出行为可能再次发生。保留先检查已空再判断超时及反复EINTR耗预算修正；500ms仅限制轮询，阻塞fflush/ioctl无整调用时限保证，独立内核/固件输出仍可能交错。保持颜色/PQ加载、1s目标周期、30帧/8MiB RAM录像和RTSP禁用，不恢复逐帧写卡。

platform_wakeup、mode_boundary、pq_load真实源码ASan/UBSan通过（不含LSan），平台含-Wextra/-Werror；断言成功fake wake cycle1～8全部打印，普通TIMER不再省略，排空失败不写STR，已空无固定等待。日志/tmp/aov_full_console_tests_20261029.log，产物/tmp/aov-full-console-iyudm_07。ARM make -j4 install成功，无编译链接警告；build/install字节一致，PQ资产保持一致，应用包含逐轮步骤/500ms guard/彩色来源/PQ加载日志。install/aov_demo 4520404字节，MD5 707a1b4f4af77cec672436256c285e2b，SHA256 2f8364a96de0bab60a58f0a6f19ad90fc6f01f153bcafcdda1a9d4b3326c222c；构建/tmp/aov_full_console_build_20261029.log。以上产物替代此前50ms及日志限频版；未部署/提交/修改SDK，板端完整打印及超过120轮/模式往返待测，未重复不变的全媒体回归。


## 2026-10-29 串口排空失败不再拒绝STR

用户明确要求“超时就拒绝str拿掉”。保留逐轮LOW/唤醒源打印、500ms每路排空轮询、已空立即返回；串口超时或检查失败只保存错误，仍继续原STR流程并在成功恢复后提示，不停止WDT、不因串口失败退出应用。删除专用-2返回码及状态机退出分支；真实STR错误、按键复查和WDT超周期逻辑保持，颜色/PQ/RAM批量录像不变。

platform_wakeup、mode_boundary ASan/UBSan通过（不含LSan），平台同时-Wextra/-Werror。覆盖stdout/stderr各自队列繁忙、硬件繁忙、反复EINTR和EIO，共8次失败仍执行STR、TIMER续计且返回新鲜唤醒来源；16次成功唤醒逐轮打印，已空无固定等待。日志/tmp/aov_console_nonfatal_500ms_tests_20261029.log；产物/tmp/aov-console-nonfatal500-ctd9gvpt。ARM make -j4 install无警告错误，build/install字节一致，PQ资产相同，二进制不含旧拒绝/退出日志。新版4520404字节，MD5 70555d2f826f755db6d5e52b23ba7453，SHA256 75e929ba6b26843dd870fa406fd4e98d5efbe6566fc92fd1721370cc4be22af5；构建/tmp/aov_console_nonfatal_500ms_build_20261029.log。未部署/提交/修改SDK；仅更新本次相关测试，不重复不变的媒体回归，板端待测。以上策略替代上一条超时拒绝STR的策略。

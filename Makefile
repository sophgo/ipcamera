# 平台选择: auto（默认，按 SDK 的 TDL 产物探测）/ cv184x / cv190x
AOV_PLATFORM ?= auto

# 应用位于 ipcamera/，SDK 顶层在上一级
SDK_DIR ?= $(shell cd .. && pwd)

ifeq ($(AOV_PLATFORM), auto)
  ifneq ($(wildcard $(SDK_DIR)/tdl_sdk/install/CV190X),)
    AOV_PLATFORM := cv190x
  else
    AOV_PLATFORM := cv184x
  endif
endif

ifeq ($(AOV_PLATFORM), cv190x)
# CV1900B: RISC-V64 musl，大核 C906FD；编译参数对齐 ipcamera_cv190x/build/dep.mk。
# 板端 rootfs 只有 ld-musl-riscv64*xthead.so.1 变体 loader，全静态链接避免解释器名不匹配。
CROSS_COMPILE ?= riscv64-unknown-linux-musl-
PLATFORM_CFLAGS  = -mcpu=c906fd -march=rv64imafdcxthead -mcmodel=medany -mabi=lp64d
PLATFORM_LDFLAGS = $(PLATFORM_CFLAGS) -static
# RISC-V 1/2 字节原子内建依赖 libatomic（cvi_mpi/opencv 均有引用）
PLATFORM_LIBS    = -latomic
TDL_PLATFORM = CV190X
# CV190X TPU 运行时为 cviruntime（cvimodel 体系）；FFmpeg riscv64 静态库同在 TPU SDK 内
TPU_SDK_DIR ?= $(firstword $(wildcard $(SDK_DIR)/install/soc_cv190*/tpu_musl_riscv64/cvitek_tpu_sdk))
AOV_MODEL_FILE = yolov8n_det_monitor_person_256_448_INT8_cv190x.cvimodel
# SC2331 暂无 AOV 调优 PQ，不随 install 发布；运行时按 profile 可选加载
INSTALL_PQ_FILES =
else
CROSS_COMPILE ?= arm-none-linux-musleabihf-
PLATFORM_CFLAGS  =
PLATFORM_LDFLAGS =
PLATFORM_LIBS    =
TDL_PLATFORM = CV184X
AOV_MODEL_FILE = yolov8n_det_monitor_person_256_448_INT8_cv184x.bmodel
INSTALL_PQ_FILES = aov_v1.1.bin
endif

CC  = $(CROSS_COMPILE)gcc
CXX = $(CROSS_COMPILE)g++

MW_DIR       = $(SDK_DIR)/cvi_mpi
TDL_DIR      = $(SDK_DIR)/tdl_sdk/install/$(TDL_PLATFORM)
TDL_BUILD    = $(SDK_DIR)/tdl_sdk/build/$(TDL_PLATFORM)
SOPHON_DIR   = $(SDK_DIR)/libsophon/install/libsophon-0.4.9
OPENCV_DIR   = $(TDL_DIR)/sample/3rd/opencv
ZLIB_DIR     = $(TDL_BUILD)/_deps/zlib-src/lib
ifeq ($(AOV_PLATFORM), cv190x)
FFMPEG_INC_DIR = $(TPU_SDK_DIR)/include
FFMPEG_LIB_DIR ?= $(TPU_SDK_DIR)/lib
# 源码不直接用 turbojpeg，JPEG 仅为 OpenCV imgcodecs 依赖；用 CV190X OpenCV 自带 jpeg-turbo
JPEG_LIB     = $(TDL_BUILD)/_deps/opencv-src/lib/opencv4/3rdparty/liblibjpeg-turbo.a
else
FFMPEG_DIR   = $(CURDIR)/prebuilt/ffmpeg
FFMPEG_INC_DIR = $(FFMPEG_DIR)/include
FFMPEG_LIB_DIR ?= $(FFMPEG_DIR)/musl_arm32_lib
JPEG_LIB     = $(CURDIR)/prebuilt/jpegturbo/musl_arm32_lib/libturbojpeg.a
endif
AOV_MODEL_SRC ?= $(CURDIR)/resources/ai_model/$(AOV_MODEL_FILE)
AOV_PQ_SRC ?= $(CURDIR)/resources/isp/aov_v1.1.bin

CFLAGS  = -Wall -O2 -g -D_GNU_SOURCE $(PLATFORM_CFLAGS)
CFLAGS += -I./include
CFLAGS += -I$(MW_DIR)/include
CFLAGS += -I$(MW_DIR)/include/isp
CFLAGS += -I$(TDL_DIR)/include
CFLAGS += -I$(TDL_DIR)/include/c_apis
CFLAGS += -I$(FFMPEG_INC_DIR)

# Middleware 静态库
MW_LIBS  = $(MW_DIR)/lib/libvi.a
MW_LIBS += $(MW_DIR)/lib/libvpss.a
MW_LIBS += $(MW_DIR)/lib/libvenc.a
MW_LIBS += $(MW_DIR)/lib/libsys.a
ifeq ($(AOV_PLATFORM), cv184x)
# cv190x 的 cvi_mpi 不提供 libvo，且本应用无 CVI_VO_ 调用
MW_LIBS += $(MW_DIR)/lib/libvo.a
endif
MW_LIBS += $(MW_DIR)/lib/libisp.a
MW_LIBS += $(MW_DIR)/lib/libisp_algo.a
MW_LIBS += $(MW_DIR)/lib/libawb.a
MW_LIBS += $(MW_DIR)/lib/libae.a
MW_LIBS += $(MW_DIR)/lib/libaf.a
MW_LIBS += $(MW_DIR)/lib/libsns_full.a
MW_LIBS += $(MW_DIR)/lib/libsensor.a
MW_LIBS += $(MW_DIR)/lib/libcvi_bin.a
MW_LIBS += $(MW_DIR)/lib/librgn.a
MW_LIBS += $(MW_DIR)/lib/libmipi.a
MW_LIBS += $(MW_DIR)/lib/3rd/libini.a

# RTSP 当前编译关闭，默认构建不要求 RTSP/live555 头文件和库。

# AI 链接模式: static（默认，同 ipcamera 全静态思路）/ dynamic
AI_LINK ?= static

ifeq ($(AI_LINK), static)
# TDL + TPU 运行时 + OpenCV 静态链接；JPEG 库按平台选择。
AI_LIB_DIRS  = -L$(TDL_DIR)/lib
AI_LIB_DIRS += -L$(TDL_BUILD)/_deps/opencv-src/lib
AI_LIB_DIRS += -L$(TDL_BUILD)/_deps/opencv-src/lib/opencv4/3rdparty
AI_LIB_DIRS += -L$(TDL_BUILD)/_deps/zlib-src/lib
AI_LIB_DIRS += -L$(TDL_BUILD)/_deps/kaldi-native-fbank-build
AI_LIB_DIRS += -L$(TDL_BUILD)/_deps/kissfft-build

# 显式 .a 路径（同目录下 .so 并存，避免 ld 误选动态库）
AI_LIBS  = $(TDL_DIR)/lib/libtdl_core-static.a
ifeq ($(AOV_PLATFORM), cv190x)
# CV190X TDL 底层为 CVI_NN_*（cviruntime），非 libsophon bmrt
AI_LIBS += $(TPU_SDK_DIR)/lib/libcviruntime-static.a
AI_LIBS += $(TPU_SDK_DIR)/lib/libcvikernel-static.a
AI_LIBS += $(TPU_SDK_DIR)/lib/libcnpy.a
else
AI_LIBS += $(SOPHON_DIR)/lib/libbmrt.a
AI_LIBS += $(SOPHON_DIR)/lib/libbmlib.a
AI_LIBS += $(SOPHON_DIR)/lib/libbmodel.a
endif
AI_LIBS += $(TDL_BUILD)/_deps/kaldi-native-fbank-build/libkaldi-native-fbank-core.a
AI_LIBS += $(TDL_BUILD)/_deps/kissfft-build/libkissfft-float.a
AI_LIBS += $(TDL_BUILD)/_deps/zlib-src/lib/libz.a
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/libopencv_core.a
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/libopencv_imgcodecs.a
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/libopencv_imgproc.a
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/opencv4/3rdparty/liblibopenjp2.a
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/opencv4/3rdparty/liblibpng.a
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/opencv4/3rdparty/liblibtiff.a
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/opencv4/3rdparty/liblibwebp.a
ifeq ($(AOV_PLATFORM), cv184x)
# ARM 专用 HAL/ittnotify；CV190X 的 OpenCV 构建没有这两个库
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/opencv4/3rdparty/libtegra_hal.a
AI_LIBS += $(TDL_BUILD)/_deps/opencv-src/lib/opencv4/3rdparty/libittnotify.a
endif
AI_LIBS += $(JPEG_LIB)

# --gc-sections: 库均为 -ffunction-sections 编译，裁剪未用函数（8.3MB -> 2.7MB，同 phobos3 策略）
AI_LDFLAGS = -Wl,--gc-sections -Wl,--start-group $(AI_LIBS) -Wl,--end-group
else
ifeq ($(AOV_PLATFORM), cv190x)
$(error AI_LINK=dynamic 未在 cv190x 适配（板端 loader 为 xthead 变体，部署走全静态），请使用 AI_LINK=static)
endif
# 动态链接（旧方案，需要把 tdl/opencv/bmrt 等 .so 部署到板端）
AI_LDFLAGS  = -L$(TDL_DIR)/lib -L$(SOPHON_DIR)/lib -L$(OPENCV_DIR)/lib -L$(ZLIB_DIR)
AI_LDFLAGS += -ltdl_core -lbmrt -lbmlib
AI_LDFLAGS += -lopencv_core -lopencv_imgproc -lopencv_imgcodecs
AI_LDFLAGS += -lz
AI_LDFLAGS += -Wl,-rpath,/usr/lib:/lib
endif

# 系统库
SYS_LIBS = -lpthread -lm -ldl -lstdc++ $(PLATFORM_LIBS)
RECORD_LIBS = -Wl,--start-group $(FFMPEG_LIB_DIR)/libavformat.a \
              $(FFMPEG_LIB_DIR)/libavcodec.a $(FFMPEG_LIB_DIR)/libavutil.a \
              $(FFMPEG_LIB_DIR)/libswresample.a $(ZLIB_DIR)/libz.a -Wl,--end-group

SRCDIR = src
SRCS   = $(wildcard $(SRCDIR)/*.c)
OBJS   = $(SRCS:.c=.o)
TARGET = aov_demo

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(PLATFORM_LDFLAGS) -o $@ $^ \
		-Wl,--start-group \
		$(MW_LIBS) \
		-Wl,--end-group \
		$(AI_LDFLAGS) $(RECORD_LIBS) $(SYS_LIBS)
	$(CROSS_COMPILE)strip $@

$(SRCDIR)/%.o: $(SRCDIR)/%.c
	$(CC) $(CFLAGS) -MMD -MP -c -o $@ $<

# 头文件依赖跟踪（改 .h 自动触发重编）
-include $(OBJS:.o=.d)

clean:
	rm -f $(OBJS) $(OBJS:.o=.d) $(TARGET)

install: $(TARGET)
	@mkdir -p install/lib
	cp $(TARGET) install/
ifneq ($(INSTALL_PQ_FILES),)
	cp $(AOV_PQ_SRC) install/aov_v1.1.bin
endif
	cp $(AOV_MODEL_SRC) install/$(AOV_MODEL_FILE)
	cp resources/GO_FONT_LICENSE.txt install/
	cp scripts/run_aov_demo.sh install/
	cp scripts/run_aov_debug.sh scripts/collect_aov_diag.sh scripts/verify_button_wakeup.sh install/
ifeq ($(AI_LINK), static)
	@rm -rf install/lib && mkdir -p install/lib

	@echo "=== Install done (static AI link; platform=$(AOV_PLATFORM)) ==="
	@echo "  Binary: install/aov_demo"
	@echo "  Model:  install/$(AOV_MODEL_FILE)"
	@echo ""
	@echo "  Deploy to board:"
	@echo "    Copy install/aov_demo, model, *.bin (if any) and run_aov_demo.sh to SD card /mnt/sd/"
	@echo "    On board: cd /mnt/sd && sh ./run_aov_demo.sh"
else
	cp $(TDL_DIR)/lib/libtdl_core.so install/lib/
	cp $(SOPHON_DIR)/lib/libbmrt.so install/lib/
	cp $(SOPHON_DIR)/lib/libbmlib.so install/lib/
	cp $(OPENCV_DIR)/lib/libopencv_core.so install/lib/
	cp $(OPENCV_DIR)/lib/libopencv_imgproc.so install/lib/
	cp $(OPENCV_DIR)/lib/libopencv_imgcodecs.so install/lib/
	cp $(ZLIB_DIR)/../lib/libz.so install/lib/ 2>/dev/null || \
		cp $(TDL_DIR)/sample/3rd/zlib/lib/libz.so install/lib/
	@echo "=== Install done ==="
	@echo "  Binary: install/aov_demo"
	@echo "  Libs:   install/lib/*.so"
	@echo ""
	@echo "  Deploy to board:"
	@echo "    Copy install/ files, including lib/, to SD card /mnt/sd/"
	@echo "    On board: export LD_LIBRARY_PATH=/mnt/sd/lib"
	@echo "              cd /mnt/sd && sh ./run_aov_demo.sh"
endif
	cd install && sha256sum aov_demo $(INSTALL_PQ_FILES) \
		$(AOV_MODEL_FILE) \
		GO_FONT_LICENSE.txt run_aov_demo.sh run_aov_debug.sh \
		collect_aov_diag.sh verify_button_wakeup.sh > SHA256SUMS

.PHONY: all clean install

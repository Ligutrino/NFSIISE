LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE := main

# Test builds show "-android.N" in the log, releases (NFS_RELEASE=yes) only the wrapper version
ifneq ($(NFS_RELEASE),yes)
ANDROID_BUILD_NUMBER := $(shell tr -dc '0-9' < $(LOCAL_PATH)/../../../android-version)
LOCAL_CFLAGS   := -DANDROID_BUILD_NUMBER=$(ANDROID_BUILD_NUMBER)
endif

LOCAL_CFLAGS   += -DNDEBUG -O3 -std=gnu89 -DGLES2 -DNFS_CPP -Wno-int-conversion -Wno-incompatible-function-pointer-types -flto
LOCAL_CPPFLAGS := -std=c++14 -fno-rtti -fno-exceptions -Wno-c++11-narrowing
LOCAL_LDFLAGS  := -fuse-ld=lld

LOCAL_C_INCLUDES := $(LOCAL_PATH)/..

LOCAL_SRC_FILES := \
    ../../../../Cpp/NFS2SE.cpp \
    ../../../../DInput.c \
    ../../../../EAcsnd.c \
    ../../../../FetchTrackRecords.c \
    ../../../../Glide2x.c \
    ../../../../GuestMemory.c \
    ../../../../Kernel32.c \
    ../../../../Timer.c \
    ../../../../TouchControls.c \
    ../../../../User32.c \
    ../../../../WinMM.c \
    ../../../../Wrapper.c \
    ../../../../Wsock32.c

LOCAL_SHARED_LIBRARIES := SDL2

LOCAL_LDLIBS := -lGLESv2 -lOpenSLES -llog -landroid

include $(BUILD_SHARED_LIBRARY)

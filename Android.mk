LOCAL_PATH := $(call my-dir)

# Prebuilt armeabi-v7a Dobby static library: put libdobby.a in ./dobby
include $(CLEAR_VARS)
LOCAL_MODULE := dobby
LOCAL_SRC_FILES := dobby/libdobby.a
include $(PREBUILT_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := wipe
LOCAL_SRC_FILES := wipe.cpp
LOCAL_STATIC_LIBRARIES := dobby
LOCAL_LDLIBS := -llog -ldl
include $(BUILD_SHARED_LIBRARY)

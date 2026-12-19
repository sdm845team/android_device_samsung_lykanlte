/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <media/NdkImageReader.h>

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>

#include "IrisTz.h"

namespace iris {

// The IR camera with its LED, which is lit while the camera streams
class Camera {
  public:
    // In secure mode the CPU can't read the frame, and only the buffer is given
    struct Frame {
        const uint8_t* pixels = nullptr;
        int stride = 0;
        int fd = -1;
    };
    using FrameCallback = std::function<void(const Frame& frame)>;

    ~Camera();

    // A secure session makes TZ assign the camera session that the TA checks
    bool start(const IrSettings& settings, bool secure);
    void stop();

    // Applies the settings that the TA asks for. Negative values are kept.
    bool apply(const IrSettings& settings);

    // Waits for a new frame and passes it to the callback. Returns false on a
    // timeout or a camera error.
    bool nextFrame(std::chrono::milliseconds timeout, const FrameCallback& callback);

  private:
    struct Tags {
        uint32_t gain = 0;
        uint32_t ledCurrent = 0;
        uint32_t pulseDelay = 0;
        uint32_t pulseWidth = 0;
        uint32_t shootingMode = 0;
    };

    static void onImageAvailable(void* context, AImageReader* reader);
    static void onDisconnected(void* context, ACameraDevice* device);
    static void onError(void* context, ACameraDevice* device, int error);

    void setSettings(const IrSettings& settings);
    void fail();

    ACameraDevice_StateCallbacks mDeviceCallbacks = {};
    ACameraManager* mManager = nullptr;
    ACameraDevice* mDevice = nullptr;
    AImageReader* mReader = nullptr;
    ACaptureSessionOutputContainer* mOutputs = nullptr;
    ACaptureSessionOutput* mOutput = nullptr;
    ACameraOutputTarget* mTarget = nullptr;
    ACaptureRequest* mRequest = nullptr;
    ACameraCaptureSession* mSession = nullptr;
    Tags mTags;

    std::mutex mLock;
    std::condition_variable mCond;
    int mPendingImages = 0;
    // For the log: frames from the camera, and frames passed on
    int mImages = 0;
    int mUsedImages = 0;
    std::chrono::steady_clock::time_point mStart;
    bool mFailed = false;
    bool mSecure = false;
};

}  // namespace iris

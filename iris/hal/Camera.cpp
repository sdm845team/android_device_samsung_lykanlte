/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "IrisCamera"

#include "Camera.h"

#include <android/hardware_buffer.h>
#include <vndk/hardware_buffer.h>

#include <android-base/logging.h>
#include <android-base/properties.h>

#include "LykanDefaults.h"

namespace iris {

namespace {

// The iris camera of the camera wrapper
constexpr char kCameraId[] = "4";
constexpr int kMaxImages = 2;
// Samsung's iris use case
constexpr int32_t kShootingModeIris = 18;
// The fastest the sensor runs at 1920x1920. The preview template asks for 400 ms.
constexpr int64_t kFrameDurationNs = 33333333;
constexpr int32_t kFpsRange[] = {30, 30};

void onSessionState(void*, ACameraCaptureSession*) {}

}  // namespace

Camera::~Camera() {
    stop();
}

void Camera::onImageAvailable(void* context, AImageReader*) {
    auto* self = static_cast<Camera*>(context);
    std::lock_guard<std::mutex> lock(self->mLock);
    self->mPendingImages++;
    self->mImages++;
    self->mCond.notify_all();
}

void Camera::onDisconnected(void* context, ACameraDevice*) {
    LOG(ERROR) << "Camera disconnected";
    static_cast<Camera*>(context)->fail();
}

void Camera::onError(void* context, ACameraDevice*, int error) {
    LOG(ERROR) << "Camera error " << error;
    static_cast<Camera*>(context)->fail();
}

void Camera::fail() {
    std::lock_guard<std::mutex> lock(mLock);
    mFailed = true;
    mCond.notify_all();
}

bool Camera::start(const IrSettings& settings, bool secure) {
    stop();
    mSecure = secure;
    mFailed = false;
    mPendingImages = 0;
    mImages = 0;
    mUsedImages = 0;
    mStart = std::chrono::steady_clock::now();

    mManager = ACameraManager_create();
    const std::pair<const char*, uint32_t*> tags[] = {
            {"samsung.android.sensor.gain", &mTags.gain},
            {"samsung.android.led.current", &mTags.ledCurrent},
            {"samsung.android.led.pulseDelay", &mTags.pulseDelay},
            {"samsung.android.led.pulseWidth", &mTags.pulseWidth},
            {"samsung.android.control.shootingMode", &mTags.shootingMode},
    };
    for (const auto& [name, tag] : tags) {
        if (ACameraManager_getTagFromName(mManager, kCameraId, name, tag) != ACAMERA_OK) {
            LOG(ERROR) << "No vendor tag " << name;
            return false;
        }
    }

    mDeviceCallbacks = {this, onDisconnected, onError};
    if (ACameraManager_openCamera(mManager, kCameraId, &mDeviceCallbacks, &mDevice) !=
        ACAMERA_OK) {
        LOG(ERROR) << "Failed to open camera " << kCameraId;
        return false;
    }

    const uint64_t usage = secure ? AHARDWAREBUFFER_USAGE_PROTECTED_CONTENT
                                  : AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN;
    if (AImageReader_newWithUsage(kIrWidth, kIrHeight, AIMAGE_FORMAT_Y8, usage, kMaxImages,
                                  &mReader) != AMEDIA_OK) {
        LOG(ERROR) << "Failed to create the image reader";
        return false;
    }
    AImageReader_ImageListener listener = {this, onImageAvailable};
    AImageReader_setImageListener(mReader, &listener);
    ANativeWindow* window = nullptr;
    AImageReader_getWindow(mReader, &window);

    ACaptureSessionOutputContainer_create(&mOutputs);
    ACaptureSessionOutput_create(window, &mOutput);
    ACaptureSessionOutputContainer_add(mOutputs, mOutput);
    ACameraOutputTarget_create(window, &mTarget);
    if (ACameraDevice_createCaptureRequest(mDevice, TEMPLATE_PREVIEW, &mRequest) != ACAMERA_OK) {
        LOG(ERROR) << "Failed to create the capture request";
        return false;
    }
    ACaptureRequest_addTarget(mRequest, mTarget);
    const uint8_t aeOff = ACAMERA_CONTROL_AE_MODE_OFF;
    ACaptureRequest_setEntry_u8(mRequest, ACAMERA_CONTROL_AE_MODE, 1, &aeOff);
    // Bring-up aid: other frame durations
    const int64_t frameDuration =
            android::base::GetIntProperty<int64_t>("vendor.iris.frame_ns", kFrameDurationNs);
    ACaptureRequest_setEntry_i64(mRequest, ACAMERA_SENSOR_FRAME_DURATION, 1, &frameDuration);
    ACaptureRequest_setEntry_i32(mRequest, ACAMERA_CONTROL_AE_TARGET_FPS_RANGE, 2, kFpsRange);
    ACaptureRequest_setEntry_i32(mRequest, mTags.shootingMode, 1, &kShootingModeIris);
    setSettings(settings);

    static ACameraCaptureSession_stateCallbacks sessionCallbacks = {
            nullptr, onSessionState, onSessionState, onSessionState};
    if (ACameraDevice_createCaptureSession(mDevice, mOutputs, &sessionCallbacks, &mSession) !=
                ACAMERA_OK ||
        ACameraCaptureSession_setRepeatingRequest(mSession, nullptr, 1, &mRequest, nullptr) !=
                ACAMERA_OK) {
        LOG(ERROR) << "Failed to start streaming";
        return false;
    }
    return true;
}

void Camera::stop() {
    if (mSession) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                std::chrono::steady_clock::now() - mStart)
                                .count();
        LOG(INFO) << "Streamed " << ms << " ms: " << mImages << " frames, " << mUsedImages
                  << " used";
        ACameraCaptureSession_stopRepeating(mSession);
        ACameraCaptureSession_close(mSession);
        mSession = nullptr;
    }
    // Closing the device turns the LED off
    if (mDevice) {
        ACameraDevice_close(mDevice);
        mDevice = nullptr;
    }
    if (mRequest) {
        ACaptureRequest_free(mRequest);
        mRequest = nullptr;
    }
    if (mTarget) {
        ACameraOutputTarget_free(mTarget);
        mTarget = nullptr;
    }
    if (mOutput) {
        ACaptureSessionOutput_free(mOutput);
        mOutput = nullptr;
    }
    if (mOutputs) {
        ACaptureSessionOutputContainer_free(mOutputs);
        mOutputs = nullptr;
    }
    if (mReader) {
        AImageReader_delete(mReader);
        mReader = nullptr;
    }
    if (mManager) {
        ACameraManager_delete(mManager);
        mManager = nullptr;
    }
}

void Camera::setSettings(const IrSettings& s) {
    if (s.exposureNs >= 0) {
        const int64_t exposure = s.exposureNs;
        ACaptureRequest_setEntry_i64(mRequest, ACAMERA_SENSOR_EXPOSURE_TIME, 1, &exposure);
    }
    if (s.gain >= 0) ACaptureRequest_setEntry_i32(mRequest, mTags.gain, 1, &s.gain);
    if (s.ledCurrent >= 0) {
        ACaptureRequest_setEntry_i32(mRequest, mTags.ledCurrent, 1, &s.ledCurrent);
    }
    if (s.pulseDelayNs >= 0) {
        const int64_t delay = s.pulseDelayNs;
        ACaptureRequest_setEntry_i64(mRequest, mTags.pulseDelay, 1, &delay);
    }
    if (s.pulseWidthNs >= 0) {
        const int64_t width = s.pulseWidthNs;
        ACaptureRequest_setEntry_i64(mRequest, mTags.pulseWidth, 1, &width);
    }
}

bool Camera::apply(const IrSettings& settings) {
    if (!mSession) return false;
    setSettings(settings);
    return ACameraCaptureSession_setRepeatingRequest(mSession, nullptr, 1, &mRequest, nullptr) ==
           ACAMERA_OK;
}

bool Camera::nextFrame(std::chrono::milliseconds timeout, const FrameCallback& callback) {
    {
        std::unique_lock<std::mutex> lock(mLock);
        if (!mCond.wait_for(lock, timeout, [this] { return mPendingImages > 0 || mFailed; }) ||
            mFailed) {
            return false;
        }
        mPendingImages = 0;
    }

    AImage* image = nullptr;
    if (AImageReader_acquireLatestImage(mReader, &image) != AMEDIA_OK || !image) return false;
    Frame frame;
    bool ok = false;
    if (mSecure) {
        AHardwareBuffer* buffer = nullptr;
        const native_handle_t* handle = nullptr;
        if (AImage_getHardwareBuffer(image, &buffer) == AMEDIA_OK && buffer &&
            (handle = AHardwareBuffer_getNativeHandle(buffer)) && handle->numFds > 0) {
            AHardwareBuffer_Desc desc = {};
            AHardwareBuffer_describe(buffer, &desc);
            frame.fd = handle->data[0];
            frame.stride = desc.stride;
            ok = true;
        }
    } else {
        uint8_t* pixels = nullptr;
        int len = 0;
        ok = AImage_getPlaneData(image, 0, &pixels, &len) == AMEDIA_OK &&
             AImage_getPlaneRowStride(image, 0, &frame.stride) == AMEDIA_OK &&
             len >= frame.stride * (kIrHeight - 1) + kIrWidth;
        frame.pixels = pixels;
    }
    if (ok) {
        mUsedImages++;
        callback(frame);
    }
    AImage_delete(image);
    return ok;
}

}  // namespace iris

/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/biometrics/common/BnCancellationSignal.h>
#include <aidl/android/hardware/biometrics/face/BnSession.h>
#include <aidl/android/hardware/biometrics/face/ISessionCallback.h>
#include <android/native_window_aidl.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "Lockout.h"
#include "PreviewService.h"

namespace aidl::android::hardware::biometrics::face {

using ::aidl::android::hardware::common::NativeHandle;
using common::ICancellationSignal;
using common::OperationContext;
using keymaster::HardwareAuthToken;

class Session : public BnSession {
  public:
    Session(int32_t userId, std::shared_ptr<ISessionCallback> cb,
            std::shared_ptr<iris::Lockout> lockout,
            std::shared_ptr<iris::PreviewService> preview);
    ~Session() override;

    ndk::ScopedAStatus generateChallenge() override;
    ndk::ScopedAStatus revokeChallenge(int64_t challenge) override;
    ndk::ScopedAStatus getEnrollmentConfig(EnrollmentType enrollmentType,
                                           std::vector<EnrollmentStageConfig>* out) override;
    ndk::ScopedAStatus enroll(const HardwareAuthToken& hat, EnrollmentType enrollmentType,
                              const std::vector<Feature>& features,
                              const std::optional<NativeHandle>& previewSurface,
                              std::shared_ptr<ICancellationSignal>* out) override;
    ndk::ScopedAStatus authenticate(int64_t operationId,
                                    std::shared_ptr<ICancellationSignal>* out) override;
    ndk::ScopedAStatus detectInteraction(std::shared_ptr<ICancellationSignal>* out) override;
    ndk::ScopedAStatus enumerateEnrollments() override;
    ndk::ScopedAStatus removeEnrollments(const std::vector<int32_t>& enrollmentIds) override;
    ndk::ScopedAStatus getFeatures() override;
    ndk::ScopedAStatus setFeature(const HardwareAuthToken& hat, Feature feature,
                                  bool enabled) override;
    ndk::ScopedAStatus getAuthenticatorId() override;
    ndk::ScopedAStatus invalidateAuthenticatorId() override;
    ndk::ScopedAStatus resetLockout(const HardwareAuthToken& hat) override;
    ndk::ScopedAStatus close() override;
    ndk::ScopedAStatus authenticateWithContext(int64_t operationId,
                                               const OperationContext& context,
                                               std::shared_ptr<ICancellationSignal>* out) override;
    ndk::ScopedAStatus enrollWithContext(const HardwareAuthToken& hat,
                                         EnrollmentType enrollmentType,
                                         const std::vector<Feature>& features,
                                         const std::optional<NativeHandle>& previewSurface,
                                         const OperationContext& context,
                                         std::shared_ptr<ICancellationSignal>* out) override;
    ndk::ScopedAStatus detectInteractionWithContext(
            const OperationContext& context, std::shared_ptr<ICancellationSignal>* out) override;
    ndk::ScopedAStatus onContextChanged(const OperationContext& context) override;
    ndk::ScopedAStatus enrollWithOptions(const FaceEnrollOptions& options,
                                         std::shared_ptr<ICancellationSignal>* out) override;

  private:
    class Cancellation : public common::BnCancellationSignal {
      public:
        explicit Cancellation(std::atomic<bool>* cancelled) : mCancelled(cancelled) {}
        ndk::ScopedAStatus cancel() override;

      private:
        std::atomic<bool>* mCancelled;
    };

    void post(std::function<void()> task);
    void run();
    std::shared_ptr<ICancellationSignal> startOperation(std::function<void()> task);

    void doGenerateChallenge();
    void doEnroll(const HardwareAuthToken& hat,
                  const std::shared_ptr<view::Surface>& previewSurface);
    void doAuthenticate(int64_t operationId);
    void doRemove();

    const int32_t mUserId;
    const std::string mDir;
    std::shared_ptr<ISessionCallback> mCb;
    std::shared_ptr<iris::Lockout> mLockout;
    std::shared_ptr<iris::PreviewService> mPreview;

    // Challenge sealed by the TA, from generateChallenge
    std::vector<uint8_t> mChallengeBlob;

    std::atomic<bool> mCancelled = false;
    std::mutex mLock;
    std::condition_variable mCond;
    std::deque<std::function<void()>> mTasks;
    bool mExit = false;
    std::thread mThread;
};

}  // namespace aidl::android::hardware::biometrics::face

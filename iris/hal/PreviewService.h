/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/vendor/lineage/biometrics/iris/BnIrisPreview.h>
#include <android/native_window_aidl.h>

#include <memory>
#include <mutex>

namespace iris {

using ::aidl::vendor::lineage::biometrics::iris::BnIrisPreview;
using ::aidl::vendor::lineage::biometrics::iris::IIrisPreviewCallback;
using ::aidl::vendor::lineage::biometrics::iris::PreviewHint;

// Hands the preview window of an authentication to the session
class PreviewService : public BnIrisPreview {
  public:
    using Surface = ::aidl::android::view::Surface;

    PreviewService();

    ndk::ScopedAStatus setCallback(const std::shared_ptr<IIrisPreviewCallback>& callback) override;
    ndk::ScopedAStatus setSurface(const std::optional<Surface>& surface) override;

    void authenticationStarted();
    void authenticationStopped();
    void hint(PreviewHint hint);
    // The surface set for the current authentication, or null
    std::shared_ptr<Surface> surface();

  private:
    static void onCallbackDied(void* cookie);

    std::mutex mLock;
    std::shared_ptr<IIrisPreviewCallback> mCallback;
    std::shared_ptr<Surface> mSurface;
    ndk::ScopedAIBinder_DeathRecipient mDeathRecipient;
};

}  // namespace iris

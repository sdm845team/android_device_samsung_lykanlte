/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <aidl/android/hardware/biometrics/face/BnFace.h>

#include <memory>

#include "Lockout.h"
#include "PreviewService.h"

namespace aidl::android::hardware::biometrics::face {

class Face : public BnFace {
  public:
    explicit Face(std::shared_ptr<iris::PreviewService> preview) : mPreview(std::move(preview)) {}

    ndk::ScopedAStatus getSensorProps(std::vector<SensorProps>* out) override;
    ndk::ScopedAStatus createSession(int32_t sensorId, int32_t userId,
                                     const std::shared_ptr<ISessionCallback>& cb,
                                     std::shared_ptr<ISession>* out) override;

  private:
    const std::shared_ptr<iris::PreviewService> mPreview;
    std::shared_ptr<iris::Lockout> mLockout = std::make_shared<iris::Lockout>();
};

}  // namespace aidl::android::hardware::biometrics::face

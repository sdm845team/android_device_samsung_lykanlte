/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Face.h"

#include "Session.h"

namespace aidl::android::hardware::biometrics::face {

namespace {

// The fingerprint sensor has ID 0
constexpr int32_t kSensorId = 1;
constexpr int32_t kMaxEnrollmentsPerUser = 1;
constexpr char kHwComponentId[] = "irisSensor";
constexpr char kHwVersion[] = "sec_iris";

}  // namespace

ndk::ScopedAStatus Face::getSensorProps(std::vector<SensorProps>* out) {
    common::ComponentInfo info;
    info.componentId = kHwComponentId;
    info.hardwareVersion = kHwVersion;

    SensorProps props;
    props.commonProps.sensorId = kSensorId;
    props.commonProps.sensorStrength = common::SensorStrength::STRONG;
    props.commonProps.maxEnrollmentsPerUser = kMaxEnrollmentsPerUser;
    props.commonProps.componentInfo = {info};
    props.sensorType = FaceSensorType::IR;
    props.halControlsPreview = false;
    props.supportsDetectInteraction = false;
    *out = {props};
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Face::createSession(int32_t, int32_t userId,
                                       const std::shared_ptr<ISessionCallback>& cb,
                                       std::shared_ptr<ISession>* out) {
    *out = ndk::SharedRefBase::make<Session>(userId, cb, mLockout, mPreview);
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::biometrics::face

/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include "IrisTz.h"

namespace iris {

// Stock libIrisTlc defaults for lykan, used when the camera reports no ranges.
constexpr CameraParams kLykanCameraParams = {
        .cur = {.exposureNs = 33200000, .gain = 20, .pulseWidthNs = 24000000, .pulseDelayNs = 0,
                .ledCurrent = 5},
        .min = {.exposureNs = 100000, .gain = 1, .pulseWidthNs = 0, .pulseDelayNs = 0,
                .ledCurrent = 1},
        .max = {.exposureNs = 33200000, .gain = 160, .pulseWidthNs = 33300000,
                .pulseDelayNs = 100000000, .ledCurrent = 10},
};

constexpr int kIrWidth = 1920;
constexpr int kIrHeight = 1920;

}  // namespace iris

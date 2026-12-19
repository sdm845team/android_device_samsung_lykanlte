/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <android-base/unique_fd.h>

#include <chrono>

namespace iris {

// The proximity sensor next to the iris camera, the eye safety interlock of
// the IR LED. It runs while open, and fails closed: near, a read error or no
// report in time all count as unsafe.
class Proximity {
  public:
    bool open();
    void close();

    // Waits for a fresh report, and returns whether nothing is close
    bool isSafe();

  private:
    android::base::unique_fd mFd;
    bool mFar = false;
    bool mReported = false;
    std::chrono::steady_clock::time_point mLastReport;
};

}  // namespace iris

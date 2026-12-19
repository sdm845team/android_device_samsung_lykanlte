/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <android-base/unique_fd.h>

namespace iris {

// The flip lid, which covers the iris camera when closed
class Lid {
  public:
    bool open();

    // Without a lid switch, the lid counts as open
    bool isClosed() const;

  private:
    android::base::unique_fd mFd;
};

}  // namespace iris

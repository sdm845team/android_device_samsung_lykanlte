/*
 * Copyright (C) 2026 The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <linux/input.h>

#include "recovery_ui/device.h"
#include "recovery_ui/screen_ui.h"

namespace {

// The keypad's end call key, wired to the PMIC power key input
constexpr int KEY_END_CALL = 551;

class LykanlteDevice : public Device {
  public:
    explicit LykanlteDevice(RecoveryUI* ui) : Device(ui) {}

    int HandleMenuKey(int key, bool visible) override {
        if (visible && (key == KEY_SELECT || key == KEY_END_CALL)) {
            return kInvokeItem;
        }
        return Device::HandleMenuKey(key, visible);
    }
};

}  // namespace

Device* make_device() {
    return new LykanlteDevice(new ScreenRecoveryUI);
}

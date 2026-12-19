/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "IrisLid"

#include "Lid.h"

#include <android-base/logging.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>

#include <cstring>
#include <memory>
#include <string>

namespace iris {

namespace {

constexpr char kInputDir[] = "/dev/input";

bool testBit(const uint8_t* bits, int bit) {
    return bits[bit / 8] & (1 << (bit % 8));
}

}  // namespace

bool Lid::open() {
    mFd.reset();
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(kInputDir), closedir);
    if (!dir) {
        PLOG(ERROR) << "opendir " << kInputDir;
        return false;
    }
    while (dirent* e = readdir(dir.get())) {
        if (strncmp(e->d_name, "event", 5) != 0) continue;
        const std::string path = std::string(kInputDir) + "/" + e->d_name;
        android::base::unique_fd fd(::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
        uint8_t switches[SW_MAX / 8 + 1] = {};
        if (fd >= 0 && ioctl(fd.get(), EVIOCGBIT(EV_SW, sizeof(switches)), switches) >= 0 &&
            testBit(switches, SW_LID)) {
            mFd = std::move(fd);
            return true;
        }
    }
    LOG(WARNING) << "No lid switch";
    return false;
}

bool Lid::isClosed() const {
    if (mFd < 0) return false;
    uint8_t state[SW_MAX / 8 + 1] = {};
    if (ioctl(mFd.get(), EVIOCGSW(sizeof(state)), state) < 0) {
        PLOG(ERROR) << "EVIOCGSW";
        return false;
    }
    return testBit(state, SW_LID);
}

}  // namespace iris

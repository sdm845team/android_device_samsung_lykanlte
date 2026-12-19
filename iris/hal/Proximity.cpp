/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "IrisProximity"

#include "Proximity.h"

#include <android-base/logging.h>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cstring>
#include <string>

using std::chrono::steady_clock;

namespace iris {

namespace {

constexpr char kInputDir[] = "/dev/input";
constexpr char kName[] = "iris_proximity";
// The sensor reports every 100 ms
constexpr auto kReportTimeout = std::chrono::milliseconds(500);
constexpr auto kFreshReport = std::chrono::milliseconds(150);

}  // namespace

bool Proximity::open() {
    close();
    std::unique_ptr<DIR, decltype(&closedir)> dir(opendir(kInputDir), closedir);
    if (!dir) {
        PLOG(ERROR) << "opendir " << kInputDir;
        return false;
    }
    while (dirent* e = readdir(dir.get())) {
        if (strncmp(e->d_name, "event", 5) != 0) continue;
        const std::string path = std::string(kInputDir) + "/" + e->d_name;
        android::base::unique_fd fd(::open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC));
        char name[64] = {};
        if (fd >= 0 && ioctl(fd.get(), EVIOCGNAME(sizeof(name) - 1), name) >= 0 &&
            strcmp(name, kName) == 0) {
            mFd = std::move(fd);
            mLastReport = steady_clock::now();
            return true;
        }
    }
    LOG(ERROR) << "No " << kName << " input device";
    return false;
}

void Proximity::close() {
    mFd.reset();
    mFar = false;
    mReported = false;
}

bool Proximity::isSafe() {
    if (mFd < 0) return false;
    pollfd pfd = {.fd = mFd.get(), .events = POLLIN};
    while (true) {
        input_event ev;
        while (read(mFd.get(), &ev, sizeof(ev)) == sizeof(ev)) {
            // An unchanged distance comes without an event, so read the
            // current one with every report
            if (ev.type != EV_REL || ev.code != REL_MISC) continue;
            input_absinfo abs = {};
            if (ioctl(mFd.get(), EVIOCGABS(ABS_DISTANCE), &abs) != 0) {
                PLOG(ERROR) << "EVIOCGABS";
                return false;
            }
            if (mReported && mFar && abs.value == 0) LOG(INFO) << "Near";
            mFar = abs.value != 0;
            mLastReport = steady_clock::now();
            mReported = true;
        }

        const auto now = steady_clock::now();
        if (mReported && now < mLastReport + kFreshReport) return mFar;
        const auto left = mLastReport + kReportTimeout - now;
        if (left <= left.zero()) {
            LOG(ERROR) << "No report";
            return false;
        }
        poll(&pfd, 1, std::chrono::duration_cast<std::chrono::milliseconds>(left).count() + 1);
    }
}

}  // namespace iris

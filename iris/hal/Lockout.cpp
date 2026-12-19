/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include "Lockout.h"

using std::chrono::steady_clock;

namespace iris {

Lockout::State Lockout::stateLocked(User& user, int64_t* remainingMs) {
    if (user.failures >= kPermanentFailures) return State::PERMANENT;
    const auto now = steady_clock::now();
    if (now < user.timedUntil) {
        if (remainingMs) {
            *remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(
                                   user.timedUntil - now)
                                   .count();
        }
        return State::TIMED;
    }
    return State::NONE;
}

Lockout::State Lockout::state(int32_t userId, int64_t* remainingMs) {
    std::lock_guard<std::mutex> lock(mLock);
    return stateLocked(mUsers[userId], remainingMs);
}

Lockout::State Lockout::addFailure(int32_t userId, int64_t* remainingMs) {
    std::lock_guard<std::mutex> lock(mLock);
    User& user = mUsers[userId];
    user.failures++;
    if (user.failures < kPermanentFailures && user.failures % kTimedFailures == 0) {
        user.timedUntil = steady_clock::now() + kTimedDuration;
    }
    return stateLocked(user, remainingMs);
}

void Lockout::reset(int32_t userId) {
    std::lock_guard<std::mutex> lock(mLock);
    mUsers.erase(userId);
}

}  // namespace iris

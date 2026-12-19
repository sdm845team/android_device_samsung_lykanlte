/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>

namespace iris {

// Failed attempts per user: a timed lockout after a few, a permanent one
// (until a credential resets it) after many.
class Lockout {
  public:
    enum class State { NONE, TIMED, PERMANENT };

    static constexpr int kTimedFailures = 5;
    static constexpr int kPermanentFailures = 20;
    static constexpr auto kTimedDuration = std::chrono::seconds(30);

    State state(int32_t userId, int64_t* remainingMs);
    // Returns the state after the failure
    State addFailure(int32_t userId, int64_t* remainingMs);
    void reset(int32_t userId);

  private:
    struct User {
        int failures = 0;
        std::chrono::steady_clock::time_point timedUntil;
    };

    State stateLocked(User& user, int64_t* remainingMs);

    std::mutex mLock;
    std::map<int32_t, User> mUsers;
};

}  // namespace iris

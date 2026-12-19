/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "IrisFaceSession"

#include "Session.h"

#include <android-base/file.h>
#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/stringprintf.h>
#include <endian.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <thread>

#include "Camera.h"
#include "Preview.h"
#include "IrisTz.h"
#include "Lid.h"
#include "LykanDefaults.h"
#include "Proximity.h"

using std::chrono::steady_clock;

namespace aidl::android::hardware::biometrics::face {

namespace {

constexpr char kDataDir[] = "/data/vendor/biometrics/iris";
constexpr char kTemplateFile[] = "tmpl.dat";
constexpr char kSidFile[] = "sid.dat";
constexpr char kAuthIdFile[] = "authid";

// A single iris enrollment per user
constexpr int32_t kEnrollmentId = 1;

constexpr auto kEnrollTimeout = std::chrono::seconds(90);
constexpr auto kAuthTimeout = std::chrono::seconds(5);
constexpr auto kFrameTimeout = std::chrono::milliseconds(500);
constexpr auto kLidPoll = std::chrono::milliseconds(100);

// Sealed-data types of the TA
constexpr int kMetaSid = 1;
constexpr int kMetaChallenge = 2;

// Like Samsung's iris service
constexpr uint32_t kTaAuthenticatorType = 4;

bool readFile(const std::string& path, std::vector<uint8_t>* out) {
    std::string data;
    if (!::android::base::ReadFileToString(path, &data)) return false;
    out->assign(data.begin(), data.end());
    return !out->empty();
}

bool writeFile(const std::string& path, const void* data, size_t len) {
    const std::string tmp = path + ".tmp";
    if (!::android::base::WriteStringToFile(
                std::string(static_cast<const char*>(data), len), tmp, 0600, getuid(), getgid()) ||
        rename(tmp.c_str(), path.c_str()) != 0) {
        PLOG(ERROR) << "Failed to write " << path;
        unlink(tmp.c_str());
        return false;
    }
    return true;
}

hw_auth_token_t toLegacy(const HardwareAuthToken& hat) {
    hw_auth_token_t token = {};
    token.version = HW_AUTH_TOKEN_VERSION;
    token.challenge = hat.challenge;
    token.user_id = hat.userId;
    token.authenticator_id = hat.authenticatorId;
    token.authenticator_type = htobe32(static_cast<uint32_t>(hat.authenticatorType));
    token.timestamp = htobe64(hat.timestamp.milliSeconds);
    memcpy(token.hmac, hat.mac.data(), std::min(hat.mac.size(), sizeof(token.hmac)));
    return token;
}

HardwareAuthToken fromLegacy(const hw_auth_token_t& token) {
    HardwareAuthToken hat;
    hat.challenge = token.challenge;
    hat.userId = token.user_id;
    hat.authenticatorId = token.authenticator_id;
    hat.authenticatorType =
            static_cast<keymaster::HardwareAuthenticatorType>(be32toh(token.authenticator_type));
    hat.timestamp.milliSeconds = be64toh(token.timestamp);
    hat.mac.assign(token.hmac, token.hmac + sizeof(token.hmac));
    return hat;
}

// The TA, prepared for an operation
bool openTz(iris::IrisTz* tz) {
    if (tz->open(iris::IrisTz::kBioTypeIris) != 0 ||
        tz->initLib(false, iris::kLykanCameraParams, iris::kIrWidth, iris::kIrHeight) != 0 ||
        tz->provisionHatKey() != 0) {
        LOG(ERROR) << "Failed to prepare the TA";
        tz->close();
        return false;
    }
    return true;
}

enum class FrameLoop { DONE, TIMEOUT, CANCELLED, FAILED };

bool inRange(int32_t value, int32_t min, int32_t max) {
    return value >= min && value <= max;
}

// The TA asks for new settings with each frame, and for zeros when it found nothing in it
bool isValid(const iris::IrSettings& s) {
    const auto& min = iris::kLykanCameraParams.min;
    const auto& max = iris::kLykanCameraParams.max;
    return inRange(s.exposureNs, min.exposureNs, max.exposureNs) &&
           inRange(s.gain, min.gain, max.gain) &&
           inRange(s.pulseWidthNs, std::max(min.pulseWidthNs, 1), max.pulseWidthNs) &&
           inRange(s.pulseDelayNs, min.pulseDelayNs, max.pulseDelayNs) &&
           inRange(s.ledCurrent, min.ledCurrent, max.ledCurrent);
}

bool operator==(const iris::IrSettings& a, const iris::IrSettings& b) {
    return a.exposureNs == b.exposureNs && a.gain == b.gain && a.pulseWidthNs == b.pulseWidthNs &&
           a.pulseDelayNs == b.pulseDelayNs && a.ledCurrent == b.ledCurrent;
}

// The size stock asks the TA for, for a portrait display
constexpr int kTaPreviewWidth = 960;
constexpr int kTaPreviewHeight = 544;

// Samsung's iris acquired codes, as the TA reports them per frame
enum TaHint : int32_t {
    TA_GOOD = 0,
    TA_INSUFFICIENT = 2,
    TA_MOVE_CLOSER = 3,
    TA_MOVE_FARTHER = 4,
    TA_MOVE_LEFT = 5,
    TA_MOVE_RIGHT = 6,
    TA_MOVE_UP = 7,
    TA_MOVE_DOWN = 8,
    TA_OPEN_EYES_WIDER = 9,
    TA_EYE_NOT_PRESENT = 10,
    TA_MOVE_SOMEWHERE_DARKER = 11,
    TA_CHANGE_YOUR_POSITION = 12,
};

// Indexes into the face_acquired_vendor string array of the framework overlay
enum VendorHint : int32_t {
    VENDOR_EYES_NOT_FOUND = 0,
    VENDOR_OPEN_EYES_WIDER = 1,
    VENDOR_CHANGE_POSITION = 2,
    VENDOR_MOVE_LEFT = 3,
    VENDOR_MOVE_RIGHT = 4,
    VENDOR_MOVE_UP = 5,
    VENDOR_MOVE_DOWN = 6,
};

struct Hint {
    AcquiredInfo info;
    int32_t vendorCode = 0;

    bool operator==(const Hint& other) const {
        return info == other.info && vendorCode == other.vendorCode;
    }
};

// An eye the TA found, in sensor pixels
struct Eye {
    int x;
    int y;
    int radius;
};

// Where the eyes were in a good enrollment frame, in sensor pixels
constexpr int kTargetLeftX = 460;
constexpr int kTargetRightX = 1460;
constexpr int kTargetY = 990;
constexpr int kTargetRadius = 100;
// Eye radii outside this range mean the phone is too far or too close
constexpr int kMinRadius = 80;
constexpr int kMaxRadius = 125;
// How far the eyes may be off the targets
constexpr int kTolerance = 180;

// The eyes the TA found: a count, then x[2], y[2] and radius[2]
std::vector<Eye> foundEyes(const iris::EyeInfo& info) {
    int32_t v[7];
    memcpy(v, info.raw, sizeof(v));
    std::vector<Eye> eyes;
    for (int i = 0; i < 2; i++) {
        const int x = v[1 + i], y = v[3 + i], r = v[5 + i];
        if (x > 0 && x < iris::kIrWidth && y > 0 && y < iris::kIrHeight && r > 0) {
            eyes.push_back({x, y, r});
        }
    }
    return eyes;
}

// A ring in the TA's preview, which is the sensor's middle rows at half scale
iris::Preview::Marker toPreview(int x, int y, int radius, uint32_t color) {
    constexpr int kScale = iris::kIrWidth / kTaPreviewWidth;
    constexpr int kTop = (iris::kIrHeight - kTaPreviewHeight * kScale) / 2;
    return {x / kScale, (y - kTop) / kScale, radius / kScale, color};
}

std::vector<iris::Preview::Marker> guideMarkers() {
    return {toPreview(kTargetLeftX, kTargetY, kTargetRadius, iris::Preview::kWhite),
            toPreview(kTargetRightX, kTargetY, kTargetRadius, iris::Preview::kWhite)};
}

std::vector<iris::Preview::Marker> eyeMarkers(const std::vector<Eye>& eyes) {
    std::vector<iris::Preview::Marker> markers;
    for (const auto& eye : eyes) {
        markers.push_back(toPreview(eye.x, eye.y, eye.radius, iris::Preview::kGreen));
    }
    return markers;
}

// Rings around the eyes of a frame. Eyes are found on few frames: keeps them on the
// preview for about half a second.
class EyeMarkers {
  public:
    void update(iris::Preview& preview, const std::vector<Eye>& eyes) {
        if (!eyes.empty()) {
            preview.setMarkers(eyeMarkers(eyes));
            mFrames = kFrames;
        } else if (mFrames > 0 && --mFrames == 0) {
            preview.setMarkers({});
        }
    }

  private:
    static constexpr int kFrames = 8;
    int mFrames = 0;
};

// The help for a frame: from where the eyes are when the TA found some, else
// from the TA's own code
std::optional<Hint> toHint(int32_t status, const std::vector<Eye>& eyes) {
    if (!eyes.empty()) {
        int radius = 0, x = 0, y = 0;
        for (const auto& eye : eyes) {
            radius += eye.radius;
            y += eye.y;
            // An eye's offset from its nearer target
            const int target = std::abs(eye.x - kTargetLeftX) < std::abs(eye.x - kTargetRightX)
                                       ? kTargetLeftX
                                       : kTargetRightX;
            x += eye.x - target;
        }
        const int n = eyes.size();
        radius /= n;
        x /= n;
        y = y / n - kTargetY;
        if (radius < kMinRadius) return Hint{AcquiredInfo::TOO_FAR};
        if (radius > kMaxRadius) return Hint{AcquiredInfo::TOO_CLOSE};
        // The sensor image is not mirrored: a face on its left is on the user's right
        if (y < -kTolerance) return Hint{AcquiredInfo::FACE_TOO_HIGH};
        if (y > kTolerance) return Hint{AcquiredInfo::FACE_TOO_LOW};
        if (x < -kTolerance) return Hint{AcquiredInfo::FACE_TOO_LEFT};
        if (x > kTolerance) return Hint{AcquiredInfo::FACE_TOO_RIGHT};
    }
    switch (status) {
        case TA_GOOD:
            return Hint{AcquiredInfo::GOOD};
        case TA_INSUFFICIENT:
            return Hint{AcquiredInfo::INSUFFICIENT};
        case TA_MOVE_CLOSER:
            return Hint{AcquiredInfo::TOO_FAR};
        case TA_MOVE_FARTHER:
            return Hint{AcquiredInfo::TOO_CLOSE};
        case TA_OPEN_EYES_WIDER:
            return Hint{AcquiredInfo::VENDOR, VENDOR_OPEN_EYES_WIDER};
        case TA_MOVE_SOMEWHERE_DARKER:
            return Hint{AcquiredInfo::TOO_BRIGHT};
        case TA_CHANGE_YOUR_POSITION:
            return Hint{AcquiredInfo::VENDOR, VENDOR_CHANGE_POSITION};
        default:
            // With the eyes on the targets, the TA's other codes need nothing from the user
            if (!eyes.empty()) return Hint{AcquiredInfo::GOOD};
            return Hint{AcquiredInfo::NOT_DETECTED};
    }
}

using ::aidl::vendor::lineage::biometrics::iris::PreviewHint;

PreviewHint toPreviewHint(const Hint& hint) {
    switch (hint.info) {
        case AcquiredInfo::TOO_FAR:
            return PreviewHint::MOVE_CLOSER;
        case AcquiredInfo::TOO_CLOSE:
            return PreviewHint::MOVE_FARTHER;
        case AcquiredInfo::FACE_TOO_HIGH:
            return PreviewHint::MOVE_PHONE_UP;
        case AcquiredInfo::FACE_TOO_LOW:
            return PreviewHint::MOVE_PHONE_DOWN;
        case AcquiredInfo::FACE_TOO_RIGHT:
            return PreviewHint::MOVE_PHONE_LEFT;
        case AcquiredInfo::FACE_TOO_LEFT:
            return PreviewHint::MOVE_PHONE_RIGHT;
        case AcquiredInfo::INSUFFICIENT:
            return PreviewHint::HOLD_STILL;
        case AcquiredInfo::TOO_BRIGHT:
            return PreviewHint::TOO_BRIGHT;
        case AcquiredInfo::NOT_DETECTED:
            return PreviewHint::NO_EYES;
        case AcquiredInfo::VENDOR:
            switch (hint.vendorCode) {
                case VENDOR_OPEN_EYES_WIDER:
                    return PreviewHint::OPEN_EYES_WIDER;
                case VENDOR_CHANGE_POSITION:
                    return PreviewHint::CHANGE_POSITION;
                default:
                    return PreviewHint::NO_EYES;
            }
        default:
            return PreviewHint::NONE;
    }
}

// What the TA said about the frames of an authentication, for the log
class FrameStats {
  public:
    void add(int32_t status, bool eyes) {
        mFrames++;
        mStatuses[status]++;
        if (eyes) mEyeFrames++;
    }

    std::string toString() const {
        std::string out = ::android::base::StringPrintf(
                "%d frames in %lld ms, eyes in %d, statuses", mFrames,
                static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                               steady_clock::now() - mStart)
                                               .count()),
                mEyeFrames);
        for (const auto& [status, count] : mStatuses) {
            out += ::android::base::StringPrintf(" %d:%d", status, count);
        }
        return out;
    }

  private:
    const steady_clock::time_point mStart = steady_clock::now();
    int mFrames = 0;
    int mEyeFrames = 0;
    std::map<int32_t, int> mStatuses;
};

// Reports a hint once it held for a few frames, so the text does not flicker
class HintFilter {
  public:
    std::optional<Hint> update(const std::optional<Hint>& hint) {
        if (!hint) return std::nullopt;
        if (mCandidate && *mCandidate == *hint) {
            mCount++;
        } else {
            mCandidate = hint;
            mCount = 1;
        }
        if (mCount < kFrames || (mReported && *mReported == *hint)) return std::nullopt;
        mReported = hint;
        return hint;
    }

  private:
    static constexpr int kFrames = 3;
    std::optional<Hint> mCandidate;
    std::optional<Hint> mReported;
    int mCount = 0;
};

std::string eyeDump(const iris::EyeInfo& eyes) {
    int32_t v[9];
    memcpy(v, eyes.raw, sizeof(v));
    float q[2];
    memcpy(q, eyes.raw + 28, sizeof(q));
    return ::android::base::StringPrintf("eyes %d x %d/%d y %d/%d r %d/%d q %.2f/%.2f", v[0],
                                         v[1], v[2], v[3], v[4], v[5], v[6], q[0], q[1]);
}

// Where the time of a frame loop goes, logged when it ends
class LoopTiming {
  public:
    enum Phase { WAIT, PREVIEW, TA, DRAW, DONE, PHASES };

    ~LoopTiming() {
        if (mFrames == 0) return;
        static constexpr const char* kNames[PHASES] = {"wait", "preview", "TA", "draw", "done"};
        std::string out = ::android::base::StringPrintf("Frame time over %d frames, ms:", mFrames);
        for (int i = 0; i < PHASES; i++) {
            out += ::android::base::StringPrintf(" %s %.1f", kNames[i], mTotal[i] / 1e6 / mFrames);
        }
        LOG(INFO) << out;
    }

    void frame() { mFrames++; }

    // Adds the time since the previous mark to a phase
    void mark(Phase phase) {
        const auto now = steady_clock::now();
        mTotal[phase] += std::chrono::duration_cast<std::chrono::nanoseconds>(now - mLast).count();
        mLast = now;
    }
    void restart() { mLast = steady_clock::now(); }

  private:
    int mFrames = 0;
    double mTotal[PHASES] = {};
    steady_clock::time_point mLast = steady_clock::now();
};

// Stock's gain and LED current overexpose a face at enrollment distance
constexpr int32_t kStartGain = 6;
constexpr int32_t kStartLedCurrent = 3;

// Streams the IR camera while the lid is open and nothing is close to it, and
// passes frames to the handler until it returns true. Stops the LED while the
// proximity sensor is covered, with TOO_CLOSE as the acquired info. A closed lid
// covers both: then the loop waits without a word, and tells active() it can
// not see anything until the lid opens.
FrameLoop runFrames(iris::IrisTz& tz, std::chrono::seconds timeout,
                    const std::atomic<bool>& cancelled,
                    const std::function<void(AcquiredInfo)>& acquired,
                    const std::function<bool(const iris::Camera::Frame&, iris::IrSettings*)>& handle,
                    iris::Preview* preview = nullptr,
                    const std::function<void(bool)>& active = nullptr) {
    // The TA only takes frames from a secure camera session; off is for looking at the frames
    const bool secure = ::android::base::GetBoolProperty("vendor.iris.secure", true);
    // Bring-up aid: streams secure frames without giving them to the TA
    const bool tzFrames = ::android::base::GetBoolProperty("vendor.iris.tz_frames", true);
    iris::Proximity proximity;
    if (!proximity.open()) return FrameLoop::FAILED;
    iris::Lid lid;
    lid.open();
    std::optional<bool> lidClosed;
    iris::Camera camera;
    bool streaming = false;
    bool tooClose = false;
    // Bring-up aid: start settings other than stock's
    iris::IrSettings current = iris::kLykanCameraParams.cur;
    using ::android::base::GetIntProperty;
    current.exposureNs = GetIntProperty("vendor.iris.exposure_ns", current.exposureNs);
    current.gain = GetIntProperty("vendor.iris.gain", kStartGain);
    current.pulseWidthNs = GetIntProperty("vendor.iris.pulse_ns", current.pulseWidthNs);
    current.ledCurrent = GetIntProperty("vendor.iris.led", kStartLedCurrent);
    int frames = 0;
    auto deadline = steady_clock::now() + timeout;
    LoopTiming timing;

    while (steady_clock::now() < deadline) {
        if (cancelled) return FrameLoop::CANCELLED;
        if (const bool closed = lid.isClosed(); closed != lidClosed) {
            LOG(INFO) << "Lid " << (closed ? "closed" : "open");
            if (closed && streaming) {
                camera.stop();
                streaming = false;
            }
            // The whole timeout is for looking at the camera
            if (!closed && lidClosed.value_or(false)) deadline = steady_clock::now() + timeout;
            lidClosed = closed;
            if (active) active(!closed);
        }
        if (*lidClosed) {
            std::this_thread::sleep_for(kLidPoll);
            continue;
        }
        if (!proximity.isSafe()) {
            if (streaming) {
                camera.stop();
                streaming = false;
            }
            if (!tooClose) {
                acquired(AcquiredInfo::TOO_CLOSE);
                tooClose = true;
            }
            continue;
        }
        tooClose = false;
        if (!streaming) {
            if (!camera.start(current, secure)) return FrameLoop::FAILED;
            streaming = true;
        }

        bool done = false;
        iris::IrSettings settings;
        bool haveSettings = false;
        timing.restart();
        if (!camera.nextFrame(kFrameTimeout, [&](const iris::Camera::Frame& frame) {
                timing.mark(LoopTiming::WAIT);
                if (frame.pixels) {
                    if (preview) preview->post(frame.pixels, frame.stride, iris::kIrWidth,
                                               iris::kIrHeight);
                    frames++;
                    done = handle(frame, &settings);
                    return;
                }

                if (!tzFrames) {
                    frames++;
                    return;
                }

                // Only the TA can read a secure frame, and gives a scaled copy of it
                std::vector<uint8_t> image;
                if (int ret = tz.getPreviewFrame(frame.fd, iris::kIrWidth, iris::kIrHeight, 0,
                                                 kTaPreviewWidth, kTaPreviewHeight, &image);
                    ret != 0) {
                    LOG(WARNING) << "GetPreviewFrame: " << ret;
                }
                timing.mark(LoopTiming::PREVIEW);
                frames++;
                done = handle(frame, &settings);
                timing.mark(LoopTiming::TA);
                if (preview && !image.empty()) {
                    preview->post(image.data(), kTaPreviewWidth, kTaPreviewWidth,
                                  kTaPreviewHeight);
                }
                timing.mark(LoopTiming::DRAW);
                if (int ret = tz.securePreviewDone(frame.fd, iris::kIrWidth, iris::kIrHeight);
                    ret != 0) {
                    LOG(WARNING) << "SecurePreviewDone: " << ret;
                }
                timing.mark(LoopTiming::DONE);
                timing.frame();
                haveSettings = true;
            })) {
            LOG(WARNING) << "No frame";
            continue;
        }
        if (done) return FrameLoop::DONE;
        if (haveSettings && isValid(settings) && !(settings == current)) {
            LOG(INFO) << "Settings: exposure " << settings.exposureNs << " gain " << settings.gain
                       << " pulse " << settings.pulseWidthNs << "/" << settings.pulseDelayNs
                       << " LED " << settings.ledCurrent;
            current = settings;
            camera.apply(current);
        }
    }
    return FrameLoop::TIMEOUT;
}

}  // namespace

ndk::ScopedAStatus Session::Cancellation::cancel() {
    *mCancelled = true;
    return ndk::ScopedAStatus::ok();
}

Session::Session(int32_t userId, std::shared_ptr<ISessionCallback> cb,
                 std::shared_ptr<iris::Lockout> lockout,
                 std::shared_ptr<iris::PreviewService> preview)
    : mUserId(userId),
      mDir(::android::base::StringPrintf("%s/%d", kDataDir, userId)),
      mCb(std::move(cb)),
      mLockout(std::move(lockout)),
      mPreview(std::move(preview)) {
    mThread = std::thread(&Session::run, this);
}

Session::~Session() {
    {
        std::lock_guard<std::mutex> lock(mLock);
        mExit = true;
        mCond.notify_all();
    }
    mCancelled = true;
    mThread.join();
}

void Session::post(std::function<void()> task) {
    std::lock_guard<std::mutex> lock(mLock);
    mTasks.push_back(std::move(task));
    mCond.notify_all();
}

void Session::run() {
    while (true) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mLock);
            mCond.wait(lock, [this] { return mExit || !mTasks.empty(); });
            if (mExit) return;
            task = std::move(mTasks.front());
            mTasks.pop_front();
        }
        task();
    }
}

std::shared_ptr<ICancellationSignal> Session::startOperation(std::function<void()> task) {
    // A new operation replaces the current one
    mCancelled = true;
    post([this, task = std::move(task)] {
        mCancelled = false;
        task();
    });
    return ndk::SharedRefBase::make<Cancellation>(&mCancelled);
}

void Session::doGenerateChallenge() {
    iris::IrisTz tz;
    uint64_t challenge = 0;
    if (!openTz(&tz) || tz.preEnroll(&mChallengeBlob, &challenge) != 0) {
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }
    tz.close();
    mCb->onChallengeGenerated(static_cast<int64_t>(challenge));
}

void Session::doEnroll(const HardwareAuthToken& hat,
                       const std::shared_ptr<view::Surface>& previewSurface) {
    if (mChallengeBlob.empty()) {
        LOG(ERROR) << "Enrollment without a challenge";
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }
    if (mkdir(kDataDir, 0700) != 0 && errno != EEXIST) PLOG(ERROR) << "mkdir " << kDataDir;
    if (mkdir(mDir.c_str(), 0700) != 0 && errno != EEXIST) PLOG(ERROR) << "mkdir " << mDir;

    iris::IrisTz tz;
    uint64_t challenge = 0;
    if (!openTz(&tz)) {
        mCb->onError(Error::HW_UNAVAILABLE, 0);
        return;
    }
    if (tz.decryptMetaData(kMetaChallenge, mChallengeBlob, &challenge) != 0 ||
        static_cast<int64_t>(challenge) != hat.challenge) {
        LOG(ERROR) << "Challenge mismatch";
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }
    if (int ret = tz.enroll(toLegacy(hat), challenge, mDir); ret != 0) {
        LOG(ERROR) << "Enroll: " << ret;
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }

    iris::Preview preview(previewSurface ? previewSurface->get() : nullptr);

    std::vector<uint8_t> templ;
    int lastProgress = -1;
    int lastStatus = INT32_MIN;
    EyeMarkers markers;
    HintFilter hints;
    preview.setGuides(guideMarkers());
    const FrameLoop result = runFrames(
            tz, kEnrollTimeout, mCancelled,
            [this](AcquiredInfo info) {
                EnrollmentFrame frame;
                frame.data.acquiredInfo = info;
                mCb->onEnrollmentFrame(frame);
            },
            [&](const iris::Camera::Frame& image, iris::IrSettings* settings) {
                iris::FrameResult frame;
                const int ret = image.pixels
                                        ? tz.onEnrollFrame(image.pixels, image.stride, mUserId,
                                                           iris::kIrWidth, iris::kIrHeight, 0,
                                                           &frame)
                                        : tz.onEnrollFrame(image.fd, mUserId, iris::kIrWidth,
                                                           iris::kIrHeight, 0, &frame);
                if (ret != 0) return false;
                *settings = frame.settings;
                const auto eyes = foundEyes(frame.eyes);
                markers.update(preview, eyes);
                if (frame.status != lastStatus || frame.progress != lastProgress) {
                    LOG(INFO) << "Enroll frame: status " << frame.status << " progress "
                              << frame.progress << " template " << frame.templ.size() << " "
                              << eyeDump(frame.eyes);
                    lastStatus = frame.status;
                }
                if (const auto hint = hints.update(toHint(frame.status, eyes))) {
                    EnrollmentFrame acquired;
                    acquired.data.acquiredInfo = hint->info;
                    acquired.data.vendorCode = hint->vendorCode;
                    mCb->onEnrollmentFrame(acquired);
                }
                if (frame.progress != lastProgress && frame.progress >= 0 &&
                    frame.progress < 100) {
                    lastProgress = frame.progress;
                    mCb->onEnrollmentProgress(kEnrollmentId, 100 - frame.progress);
                }
                if (frame.status == 0 && !frame.templ.empty()) {
                    templ = std::move(frame.templ);
                    return true;
                }
                return false;
            },
            &preview);

    switch (result) {
        case FrameLoop::DONE:
            break;
        case FrameLoop::TIMEOUT:
            mCb->onError(Error::TIMEOUT, 0);
            return;
        case FrameLoop::CANCELLED:
            mCb->onError(Error::CANCELED, 0);
            return;
        case FrameLoop::FAILED:
            mCb->onError(Error::HW_UNAVAILABLE, 0);
            return;
    }

    std::vector<uint8_t> sid;
    uint64_t authId = 0;
    if (tz.encryptMetaData(kMetaSid, 0, &sid) != 0 || tz.getAuthId(&authId) != 0 ||
        !writeFile(mDir + "/" + kTemplateFile, templ.data(), templ.size()) ||
        !writeFile(mDir + "/" + kSidFile, sid.data(), sid.size()) ||
        !writeFile(mDir + "/" + kAuthIdFile, &authId, sizeof(authId))) {
        doRemove();
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }
    mChallengeBlob.clear();
    LOG(INFO) << "Enrolled user " << mUserId;
    mCb->onEnrollmentProgress(kEnrollmentId, 0);
}

void Session::doAuthenticate(int64_t operationId) {
    int64_t remainingMs = 0;
    switch (mLockout->state(mUserId, &remainingMs)) {
        case iris::Lockout::State::PERMANENT:
            mCb->onLockoutPermanent();
            return;
        case iris::Lockout::State::TIMED:
            mCb->onLockoutTimed(remainingMs);
            return;
        case iris::Lockout::State::NONE:
            break;
    }

    std::vector<uint8_t> templ, sidBlob, authIdData;
    if (!readFile(mDir + "/" + kTemplateFile, &templ) ||
        !readFile(mDir + "/" + kSidFile, &sidBlob) ||
        !readFile(mDir + "/" + kAuthIdFile, &authIdData)) {
        LOG(ERROR) << "No enrollment for user " << mUserId;
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }

    iris::IrisTz tz;
    uint64_t sid = 0, authId = 0;
    if (!openTz(&tz)) {
        mCb->onError(Error::HW_UNAVAILABLE, 0);
        return;
    }
    if (tz.decryptMetaData(kMetaSid, sidBlob, &sid) != 0 ||
        tz.initAuthenticate(templ, mUserId, mDir) != 0 || tz.getAuthId(&authId) != 0) {
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }

    bool rejected = false;
    bool matched = false;
    HintFilter hints;
    // The preview app shows a window for the frames once it learns about the authentication
    iris::Preview preview(nullptr);
    preview.setGuides(guideMarkers());
    preview.setFocusRow(guideMarkers().front().y);
    EyeMarkers markers;
    FrameStats stats;
    bool previewShown = false;
    const auto showPreview = [&](bool show) {
        if (show == previewShown) return;
        previewShown = show;
        if (show) {
            mPreview->authenticationStarted();
        } else {
            preview.setWindow(nullptr);
            mPreview->authenticationStopped();
        }
    };
    const FrameLoop result = runFrames(
            tz, kAuthTimeout, mCancelled,
            [this](AcquiredInfo info) {
                AuthenticationFrame frame;
                frame.data.acquiredInfo = info;
                mCb->onAuthenticationFrame(frame);
                mPreview->hint(toPreviewHint(Hint{info}));
            },
            [&](const iris::Camera::Frame& image, iris::IrSettings* settings) {
                iris::FrameResult frame;
                const int ret = image.pixels
                                        ? tz.onIdentifyFrame(image.pixels, image.stride,
                                                             iris::kIrWidth, iris::kIrHeight, 0,
                                                             &frame)
                                        : tz.onIdentifyFrame(image.fd, iris::kIrWidth,
                                                             iris::kIrHeight, 0, &frame);
                if (ret != 0) return false;
                *settings = frame.settings;
                const auto surface = mPreview->surface();
                preview.setWindow(surface ? surface->get() : nullptr);
                const auto eyes = foundEyes(frame.eyes);
                markers.update(preview, eyes);
                stats.add(frame.status, !eyes.empty());
                if (const auto hint = hints.update(toHint(frame.status, eyes))) {
                    AuthenticationFrame acquired;
                    acquired.data.acquiredInfo = hint->info;
                    acquired.data.vendorCode = hint->vendorCode;
                    mCb->onAuthenticationFrame(acquired);
                    mPreview->hint(toPreviewHint(*hint));
                }
                if (!frame.templ.empty()) {
                    writeFile(mDir + "/" + kTemplateFile, frame.templ.data(), frame.templ.size());
                }
                if (frame.status == iris::IrisTz::kStatusNoMatch) rejected = true;
                matched = frame.status == 0;
                return matched;
            },
            &preview, showPreview);
    showPreview(false);
    LOG(INFO) << "Authentication " << (matched ? "matched" : "ended") << ": " << stats.toString();

    switch (result) {
        case FrameLoop::DONE:
            break;
        case FrameLoop::TIMEOUT:
            if (rejected) {
                if (mLockout->addFailure(mUserId, &remainingMs) ==
                    iris::Lockout::State::PERMANENT) {
                    mCb->onLockoutPermanent();
                } else if (mLockout->state(mUserId, &remainingMs) ==
                           iris::Lockout::State::TIMED) {
                    mCb->onLockoutTimed(remainingMs);
                } else {
                    mCb->onAuthenticationFailed();
                }
            } else {
                mCb->onError(Error::TIMEOUT, 0);
            }
            return;
        case FrameLoop::CANCELLED:
            mCb->onError(Error::CANCELED, 0);
            return;
        case FrameLoop::FAILED:
            mCb->onError(Error::HW_UNAVAILABLE, 0);
            return;
    }

    hw_auth_token_t token = {};
    token.version = HW_AUTH_TOKEN_VERSION;
    token.challenge = operationId;
    token.user_id = sid;
    token.authenticator_id = authId;
    token.authenticator_type = kTaAuthenticatorType;
    if (int ret = tz.authenticate(&token); ret != 0) {
        LOG(ERROR) << "Authenticate: " << ret;
        mCb->onError(Error::UNABLE_TO_PROCESS, 0);
        return;
    }
    LOG(INFO) << "Matched user " << mUserId << ", token type 0x" << std::hex
              << token.authenticator_type << " timestamp 0x" << token.timestamp;
    mLockout->reset(mUserId);
    mCb->onAuthenticationSucceeded(kEnrollmentId, fromLegacy(token));
}

void Session::doRemove() {
    for (const char* file : {kTemplateFile, kSidFile, kAuthIdFile}) {
        const std::string path = mDir + "/" + file;
        if (unlink(path.c_str()) != 0 && errno != ENOENT) PLOG(ERROR) << "unlink " << path;
    }
}

ndk::ScopedAStatus Session::generateChallenge() {
    post([this] { doGenerateChallenge(); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::revokeChallenge(int64_t challenge) {
    post([this, challenge] {
        mChallengeBlob.clear();
        mCb->onChallengeRevoked(challenge);
    });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::getEnrollmentConfig(EnrollmentType,
                                                std::vector<EnrollmentStageConfig>* out) {
    out->clear();
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::enroll(const HardwareAuthToken& hat, EnrollmentType,
                                   const std::vector<Feature>&,
                                   const std::optional<NativeHandle>&,
                                   std::shared_ptr<ICancellationSignal>* out) {
    *out = startOperation([this, hat] { doEnroll(hat, nullptr); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::authenticate(int64_t operationId,
                                         std::shared_ptr<ICancellationSignal>* out) {
    *out = startOperation([this, operationId] { doAuthenticate(operationId); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::detectInteraction(std::shared_ptr<ICancellationSignal>* out) {
    *out = startOperation([this] { mCb->onError(Error::UNABLE_TO_PROCESS, 0); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::enumerateEnrollments() {
    post([this] {
        std::vector<int32_t> ids;
        if (access((mDir + "/" + kTemplateFile).c_str(), F_OK) == 0) ids.push_back(kEnrollmentId);
        mCb->onEnrollmentsEnumerated(ids);
    });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::removeEnrollments(const std::vector<int32_t>& enrollmentIds) {
    post([this, enrollmentIds] {
        doRemove();
        mCb->onEnrollmentsRemoved(enrollmentIds);
    });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::getFeatures() {
    post([this] { mCb->onFeaturesRetrieved({}); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::setFeature(const HardwareAuthToken&, Feature, bool) {
    post([this] { mCb->onError(Error::UNABLE_TO_PROCESS, 0); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::getAuthenticatorId() {
    post([this] {
        std::vector<uint8_t> data;
        int64_t authId = 0;
        if (readFile(mDir + "/" + kAuthIdFile, &data) && data.size() == sizeof(authId)) {
            memcpy(&authId, data.data(), sizeof(authId));
        }
        mCb->onAuthenticatorIdRetrieved(authId);
    });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::invalidateAuthenticatorId() {
    // The ID comes from the TA with the enrollment
    post([this] {
        std::vector<uint8_t> data;
        int64_t authId = 0;
        if (readFile(mDir + "/" + kAuthIdFile, &data) && data.size() == sizeof(authId)) {
            memcpy(&authId, data.data(), sizeof(authId));
        }
        mCb->onAuthenticatorIdInvalidated(authId);
    });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::resetLockout(const HardwareAuthToken&) {
    post([this] {
        mLockout->reset(mUserId);
        mCb->onLockoutCleared();
    });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::close() {
    mCancelled = true;
    post([this] { mCb->onSessionClosed(); });
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::authenticateWithContext(int64_t operationId, const OperationContext&,
                                                    std::shared_ptr<ICancellationSignal>* out) {
    return authenticate(operationId, out);
}

ndk::ScopedAStatus Session::enrollWithContext(
        const HardwareAuthToken& hat, EnrollmentType enrollmentType,
        const std::vector<Feature>& features,
        const std::optional<NativeHandle>& previewSurface, const OperationContext&,
        std::shared_ptr<ICancellationSignal>* out) {
    return enroll(hat, enrollmentType, features, previewSurface, out);
}

ndk::ScopedAStatus Session::detectInteractionWithContext(
        const OperationContext&, std::shared_ptr<ICancellationSignal>* out) {
    return detectInteraction(out);
}

ndk::ScopedAStatus Session::onContextChanged(const OperationContext&) {
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus Session::enrollWithOptions(const FaceEnrollOptions& options,
                                              std::shared_ptr<ICancellationSignal>* out) {
    std::shared_ptr<view::Surface> surface;
    if (options.surfacePreview && options.surfacePreview->get()) {
        surface = std::make_shared<view::Surface>(options.surfacePreview->get());
    }
    const HardwareAuthToken hat = options.hardwareAuthToken;
    *out = startOperation([this, hat, surface] { doEnroll(hat, surface); });
    return ndk::ScopedAStatus::ok();
}

}  // namespace aidl::android::hardware::biometrics::face

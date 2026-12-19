/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Command layouts follow the stock libIrisTlc.so client. Every command is
 * built in the QSEECom shared buffer: a 32-bit command ID at offset 0, then
 * its arguments; the TA answers in place at the given response offset with the
 * command ID echoed and a 32-bit status after it.
 */

#define LOG_TAG "IrisTz"

#include "IrisTz.h"

#include <android-base/logging.h>
#include <android-base/properties.h>
#include <android-base/unique_fd.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstring>

extern "C" {
struct QSEECom_handle {
    unsigned char* ion_sbuffer;
};

struct QSEECom_ion_fd_data {
    int32_t fd;
    uint32_t cmd_buf_offset;
};

struct QSEECom_ion_fd_info {
    QSEECom_ion_fd_data data[4];
};

int QSEECom_start_app(QSEECom_handle** handle, const char* path, const char* fname,
                      uint32_t sb_size);
int QSEECom_shutdown_app(QSEECom_handle** handle);
int QSEECom_send_cmd(QSEECom_handle* handle, void* send_buf, uint32_t sbuf_len, void* rcv_buf,
                     uint32_t rbuf_len);
int QSEECom_send_modified_cmd_64(QSEECom_handle* handle, void* send_buf, uint32_t sbuf_len,
                                 void* resp_buf, uint32_t rbuf_len, QSEECom_ion_fd_info* ifd);
int QSEECom_set_bandwidth(QSEECom_handle* handle, bool high);
}

namespace iris {

namespace {

constexpr const char* kAppPath = "/vendor/firmware_mnt/image";
constexpr const char* kIrisApp = "sec_iris";
constexpr uint32_t kIrisSbSize = 0x244200;
constexpr const char* kAuthhatApp = "authhat";
constexpr uint32_t kAuthhatSbSize = 0x800;
constexpr const char* kSkmApp = "skeymast";
constexpr uint32_t kSkmSbSize = 0x140C0;

constexpr int kStartRetries = 30;
constexpr useconds_t kStartRetryDelayUs = 10000;

// Template staging buffer, from the QSEECom heap like stock.
constexpr size_t kIonSize = 0x180000;
constexpr uint32_t kIonQseecomHeapId = 27;
constexpr size_t kPageSize = 4096;

// Linux 4.12+ ION allocation ioctl.
struct ion_allocation_data {
    uint64_t len;
    uint32_t heap_id_mask;
    uint32_t flags;
    uint32_t fd;
    uint32_t unused;
};
constexpr unsigned long kIonIocAlloc = _IOWR('I', 0, ion_allocation_data);

enum : uint32_t {
    CMD_GET_VERSION = 1,
    CMD_GET_PREVIEW_FRAME = 2,
    CMD_DECAP_KEY = 4,
    CMD_SEND_HAT_KEY = 5,
    CMD_INIT_LIB = 6,
    CMD_ENROLL = 7,
    CMD_ON_ENROLL_FRAME = 8,
    CMD_INIT_AUTHENTICATE = 10,
    CMD_AUTHENTICATE = 11,
    CMD_ON_IDENTIFY_FRAME = 12,
    CMD_GET_AUTH_ID = 13,
    CMD_ENCRYPT_METADATA = 16,
    CMD_DECRYPT_METADATA = 17,
    CMD_GET_PREVIEW_FRAME_DONE = 21,
    CMD_SECURE_PREVIEW_DONE = 25,
    CMD_DEINIT_LIB = 0x7FFFFFFF,
};

enum : uint32_t {
    AUTHHAT_ENCAP_KEY_IN = 1,
    AUTHHAT_ENCAP_KEY_OUT = 2,
    AUTHHAT_PRE_ENROLL = 3,
};
constexpr uint32_t kAuthhatVersion = 4;

constexpr uint32_t kSkmGetAuthTokenKey = 0x203;
constexpr uint32_t kSkmVersion = 8;

constexpr size_t kMaxKeyLen = 0x400;
constexpr size_t kMaxFrameData = 0x80000;
constexpr size_t kHatLen = sizeof(hw_auth_token_t);
static_assert(kHatLen == 69);

constexpr int32_t kInitAuthFlags = -2;

template <typename T>
T rd(const uint8_t* buf, size_t off) {
    T v;
    memcpy(&v, buf + off, sizeof(v));
    return v;
}

template <typename T>
void wr(uint8_t* buf, size_t off, T v) {
    memcpy(buf + off, &v, sizeof(v));
}

int startApp(QSEECom_handle** handle, const char* name, uint32_t sbSize, int retries) {
    int ret = -1;
    for (int i = 0; i < retries; i++) {
        ret = QSEECom_start_app(handle, kAppPath, name, sbSize);
        if (ret == 0) return 0;
        usleep(kStartRetryDelayUs);
    }
    LOG(ERROR) << "QSEECom_start_app(" << name << ") failed: " << ret;
    *handle = nullptr;
    return ret;
}

void stopApp(QSEECom_handle** handle) {
    if (*handle == nullptr) return;
    QSEECom_set_bandwidth(*handle, false);
    if (QSEECom_shutdown_app(handle) != 0) LOG(ERROR) << "QSEECom_shutdown_app failed";
    *handle = nullptr;
}

// Session with the authhat TA, which wraps keys between TAs.
class Authhat {
  public:
    Authhat() { mResult = startApp(&mHandle, kAuthhatApp, kAuthhatSbSize, 1); }
    ~Authhat() { stopApp(&mHandle); }
    int result() const { return mResult; }

    int preEnroll(std::vector<uint8_t>* blob, uint64_t* hint) {
        uint8_t* b = mHandle->ion_sbuffer;
        memset(b, 0, 0x480);
        wr<uint32_t>(b, 0, AUTHHAT_PRE_ENROLL);
        wr<uint32_t>(b, 4, kAuthhatVersion);
        int ret = QSEECom_send_cmd(mHandle, b, 0x40, b + 0x40, 0x440);
        if (ret != 0) return ret;
        uint32_t status = rd<uint32_t>(b, 0x44);
        if (status != 0) return static_cast<int>(status);
        *hint = rd<uint64_t>(b, 0x48);
        uint32_t len = rd<uint32_t>(b, 0x450);
        if (len == 0 || len > kMaxKeyLen) return -EINVAL;
        blob->assign(b + 0x50, b + 0x50 + len);
        return 0;
    }

    // Imports a key wrapped for authhat and rewraps it for sec_iris.
    int rewrap(const std::vector<uint8_t>& in, std::vector<uint8_t>* out) {
        uint8_t* b = mHandle->ion_sbuffer;
        if (in.size() > 0x3E8) return -EINVAL;
        memset(b, 0, 0x440);
        wr<uint32_t>(b, 0, AUTHHAT_ENCAP_KEY_IN);
        memcpy(b + 4, in.data(), in.size());
        wr<uint32_t>(b, 0x3EC, in.size());
        QSEECom_set_bandwidth(mHandle, true);
        int ret = QSEECom_send_cmd(mHandle, b, 0x400, b + 0x400, 0x40);
        if (ret != 0) return ret;
        if (uint32_t status = rd<uint32_t>(b, 0x400); status != 0) return static_cast<int>(status);

        memset(b, 0, 0x440);
        wr<uint32_t>(b, 0, AUTHHAT_ENCAP_KEY_OUT);
        wr<uint32_t>(b, 4, kAuthhatVersion);
        ret = QSEECom_send_cmd(mHandle, b, 0x40, b + 0x40, 0x400);
        if (ret != 0) return ret;
        if (uint32_t status = rd<uint32_t>(b, 0x42C); status != 0) return static_cast<int>(status);
        uint32_t len = rd<uint32_t>(b, 0x428);
        if (len == 0 || len > kMaxKeyLen) return -EINVAL;
        out->assign(b + 0x40, b + 0x40 + len);
        return 0;
    }

  private:
    QSEECom_handle* mHandle = nullptr;
    int mResult;
};

// Asks the Samsung keymaster TA for the auth token HMAC key, wrapped for authhat.
int getSkmAuthTokenKey(std::vector<uint8_t>* out) {
    constexpr size_t kDataLen = 0xA000;
    constexpr size_t kInOff = 0x10;
    constexpr size_t kOutOff = kInOff + kDataLen;
    constexpr size_t kCmdLen = kOutOff + kDataLen;  // 0x14010
    constexpr uint32_t kSendLen = 0x14080;

    QSEECom_handle* handle = nullptr;
    int ret = startApp(&handle, kSkmApp, kSkmSbSize, 1);
    if (ret != 0) return ret;

    uint8_t* b = handle->ion_sbuffer;
    memset(b, 0, kSendLen + 0x40);
    wr<uint32_t>(b, 0, kSkmGetAuthTokenKey);
    wr<uint32_t>(b, 4, kSkmVersion);
    wr<uint32_t>(b, 8, kDataLen);
    strcpy(reinterpret_cast<char*>(b + kInOff), kAuthhatApp);

    QSEECom_set_bandwidth(handle, true);
    ret = QSEECom_send_cmd(handle, b, kSendLen, b + kSendLen, 0x40);
    if (ret == 0) {
        uint32_t len = rd<uint32_t>(b, 8);
        int32_t status = rd<int32_t>(b, 12);
        if (status != 0) {
            ret = status;
        } else if (len == 0 || len > kMaxKeyLen) {
            ret = -EINVAL;
        } else {
            out->assign(b + kOutOff, b + kOutOff + len);
        }
    }
    static_assert(kCmdLen < kSendLen);
    stopApp(&handle);
    if (ret != 0) LOG(ERROR) << "skeymast auth token key: " << ret;
    return ret;
}

}  // namespace

IrisTz::~IrisTz() {
    close();
}

uint8_t* IrisTz::sbuf() {
    return mHandle->ion_sbuffer;
}

bool IrisTz::isOpen() const {
    return mHandle != nullptr;
}

int IrisTz::open(int bioType) {
    std::lock_guard<std::mutex> lock(mLock);
    return openLocked(bioType);
}

int IrisTz::openLocked(int bioType) {
    if (mHandle != nullptr) return 0;
    if (int ret = allocIonLocked(); ret != 0) return ret;
    if (int ret = startApp(&mHandle, kIrisApp, kIrisSbSize, kStartRetries); ret != 0) {
        freeIonLocked();
        return ret;
    }
    if (QSEECom_set_bandwidth(mHandle, true) != 0) {
        LOG(ERROR) << "QSEECom_set_bandwidth failed";
        closeLocked();
        return -EIO;
    }
    mBioType = bioType;
    return 0;
}

void IrisTz::close() {
    std::lock_guard<std::mutex> lock(mLock);
    closeLocked();
}

void IrisTz::closeLocked() {
    if (mHandle != nullptr) {
        uint8_t* b = sbuf();
        memset(b, 0, 0x80);
        wr<uint32_t>(b, 0, CMD_DEINIT_LIB);
        wr<uint32_t>(b, 4, mBioType);
        sendCmd(CMD_DEINIT_LIB, 0x40, 0x40, "DeInitLib");
        stopApp(&mHandle);
    }
    freeIonLocked();
}

int IrisTz::IonBuffer::alloc(size_t len) {
    android::base::unique_fd ion(::open("/dev/ion", O_RDWR | O_CLOEXEC));
    if (ion < 0) {
        PLOG(ERROR) << "open /dev/ion";
        return -errno;
    }
    ion_allocation_data data = {
            .len = len,
            .heap_id_mask = 1u << kIonQseecomHeapId,
            .flags = 0,
    };
    if (ioctl(ion.get(), kIonIocAlloc, &data) != 0) {
        PLOG(ERROR) << "ION_IOC_ALLOC " << len;
        return -errno;
    }
    android::base::unique_fd buf(static_cast<int>(data.fd));
    void* map = mmap(nullptr, len, PROT_READ | PROT_WRITE, MAP_SHARED, buf.get(), 0);
    if (map == MAP_FAILED) {
        PLOG(ERROR) << "mmap ION buffer";
        return -errno;
    }
    fd = buf.release();
    this->map = static_cast<uint8_t*>(map);
    size = len;
    return 0;
}

void IrisTz::IonBuffer::free() {
    if (map != nullptr) munmap(map, size);
    if (fd >= 0) ::close(fd);
    map = nullptr;
    fd = -1;
    size = 0;
}

int IrisTz::allocIonLocked() {
    return mTemplBuf.alloc(kIonSize);
}

void IrisTz::freeIonLocked() {
    mTemplBuf.free();
    mFrameBuf.free();
}

int IrisTz::stageFrameLocked(const uint8_t* pixels, int stride, int width, int height) {
    if (pixels == nullptr || width <= 0 || height <= 0 || stride < width) return -EINVAL;
    const size_t len = static_cast<size_t>(width) * height;
    if (mFrameBuf.size < len) {
        mFrameBuf.free();
        if (int ret = mFrameBuf.alloc((len + kPageSize - 1) & ~(kPageSize - 1)); ret != 0) {
            return ret;
        }
    }
    for (int y = 0; y < height; y++) {
        memcpy(mFrameBuf.map + static_cast<size_t>(y) * width,
               pixels + static_cast<size_t>(y) * stride, width);
    }
    return 0;
}

int IrisTz::checkResponse(uint32_t cmdId, uint32_t respOffset, const char* what) {
    uint32_t echoed = rd<uint32_t>(sbuf(), respOffset);
    if (echoed != cmdId) {
        LOG(ERROR) << what << ": response for command " << echoed;
        return -EPROTO;
    }
    int32_t status = rd<int32_t>(sbuf(), respOffset + 4);
    if (status != 0) LOG(WARNING) << what << ": TA status " << status;
    return status;
}

int IrisTz::sendCmd(uint32_t cmdId, uint32_t sendLen, uint32_t respLen, const char* what) {
    uint8_t* b = sbuf();
    int ret = QSEECom_send_cmd(mHandle, b, sendLen, b + sendLen, respLen);
    if (ret != 0) {
        LOG(ERROR) << what << ": QSEECom_send_cmd " << ret;
        return -EIO;
    }
    return checkResponse(cmdId, sendLen, what);
}

int IrisTz::sendCmdWithFd(uint32_t cmdId, int fd, uint32_t sendLen, uint32_t respLen,
                          const char* what) {
    uint8_t* b = sbuf();
    QSEECom_ion_fd_info info = {};
    info.data[0].fd = fd;
    info.data[0].cmd_buf_offset = 4;
    int ret = QSEECom_send_modified_cmd_64(mHandle, b, sendLen, b + sendLen, respLen, &info);
    if (ret != 0) {
        LOG(ERROR) << what << ": QSEECom_send_modified_cmd_64 " << ret;
        return -EIO;
    }
    return checkResponse(cmdId, sendLen, what);
}

int IrisTz::initLib(bool oneEye, const CameraParams& params, int width, int height) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    uint8_t* b = sbuf();
    memset(b, 0, 0xC0);
    wr<uint32_t>(b, 0, CMD_INIT_LIB);
    wr<int32_t>(b, 4, mBioType);
    wr<int32_t>(b, 8, oneEye ? 1 : 0);
    memcpy(b + 12, &params, sizeof(params));
    wr<int32_t>(b, 72, 1);
    wr<int32_t>(b, 76, width);
    wr<int32_t>(b, 80, height);
    return sendCmd(CMD_INIT_LIB, 0x80, 0x40, "InitLib");
}

int IrisTz::getVersion(std::string* version) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    uint8_t* b = sbuf();
    memset(b, 0, 0x180);
    wr<uint32_t>(b, 0, CMD_GET_VERSION);
    int ret = QSEECom_send_cmd(mHandle, b, 0x40, b + 0x40, 0x140);
    if (ret != 0) return -EIO;
    if (rd<uint32_t>(b, 0x40) != CMD_GET_VERSION) return -EPROTO;
    // The status follows the 256-byte version string.
    int32_t status = rd<int32_t>(b, 0x144);
    if (status != 0) return status;
    version->assign(reinterpret_cast<const char*>(b + 0x44), strnlen(reinterpret_cast<const char*>(b + 0x44), 256));
    return 0;
}

int IrisTz::sendHatKeyLocked() {
    if (mHatKey.empty()) return -ENOKEY;
    uint8_t* b = sbuf();
    memset(b, 0, 0x480);
    wr<uint32_t>(b, 0, CMD_SEND_HAT_KEY);
    memcpy(b + 4, mHatKey.data(), mHatKey.size());
    wr<uint32_t>(b, 0x404, mHatKey.size());
    return sendCmd(CMD_SEND_HAT_KEY, 0x440, 0x40, "SendHatHmacKey");
}

int IrisTz::fetchHatKeyLocked() {
    if (android::base::GetProperty("ro.hardware.keystore", "") != "mdfpp") {
        LOG(ERROR) << "Only the skeymast keymaster TA is supported";
        return -ENOTSUP;
    }
    Authhat authhat;
    if (authhat.result() != 0) return authhat.result();

    std::vector<uint8_t> forAuthhat, forIris;
    if (int ret = getSkmAuthTokenKey(&forAuthhat); ret != 0) return ret;
    if (int ret = authhat.rewrap(forAuthhat, &forIris); ret != 0) {
        LOG(ERROR) << "authhat rewrap: " << ret;
        return ret;
    }

    // sec_iris unwraps the key and hands back its own blob, to be sent again
    // after every TA restart.
    uint8_t* b = sbuf();
    memset(b, 0, 0xA480);
    wr<uint32_t>(b, 0, CMD_DECAP_KEY);
    memcpy(b + 4, forIris.data(), forIris.size());
    wr<uint32_t>(b, 0x404, forIris.size());
    QSEECom_set_bandwidth(mHandle, true);
    int ret = QSEECom_send_cmd(mHandle, b, 0x440, b + 0x440, 0xA040);
    if (ret != 0) return -EIO;
    if (ret = checkResponse(CMD_DECAP_KEY, 0x440, "DecapKey"); ret != 0) return ret;
    uint32_t len = rd<uint32_t>(b, 0xA448);
    if (len == 0 || len > kMaxKeyLen) return -EINVAL;
    mHatKey.assign(b + 0x448, b + 0x448 + len);
    return 0;
}

int IrisTz::provisionHatKey() {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    if (sendHatKeyLocked() == 0) return 0;
    mHatKey.clear();
    if (int ret = fetchHatKeyLocked(); ret != 0) {
        LOG(ERROR) << "Fetching the auth token key failed: " << ret;
        return ret;
    }
    return 0;
}

int IrisTz::preEnroll(std::vector<uint8_t>* challengeBlob, uint64_t* challengeHint) {
    std::lock_guard<std::mutex> lock(mLock);
    Authhat authhat;
    if (authhat.result() != 0) return authhat.result();
    return authhat.preEnroll(challengeBlob, challengeHint);
}

int IrisTz::decryptMetaData(int type, const std::vector<uint8_t>& blob, uint64_t* out) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    if (blob.empty() || blob.size() > kMaxKeyLen) return -EINVAL;
    uint8_t* b = sbuf();
    memset(b, 0, 0x480);
    wr<uint32_t>(b, 0, CMD_DECRYPT_METADATA);
    memcpy(b + 4, blob.data(), blob.size());
    wr<uint32_t>(b, 0x404, blob.size());
    wr<int32_t>(b, 0x408, type);
    int ret = sendCmd(CMD_DECRYPT_METADATA, 0x440, 0x40, "DecryptMetaData");
    if (ret == 0) *out = rd<uint64_t>(b, 0x448);
    return ret;
}

int IrisTz::encryptMetaData(int type, uint64_t value, std::vector<uint8_t>* out) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    uint8_t* b = sbuf();
    memset(b, 0, 0xA080);
    wr<uint32_t>(b, 0, CMD_ENCRYPT_METADATA);
    wr<int32_t>(b, 8, type);
    wr<uint64_t>(b, 12, value);
    int ret = sendCmd(CMD_ENCRYPT_METADATA, 0x40, 0xA040, "EncryptMetaData");
    if (ret != 0) return ret;
    uint32_t len = rd<uint32_t>(b, 0xA048);
    if (len == 0 || len > kMaxKeyLen) return -EINVAL;
    out->assign(b + 0x48, b + 0x48 + len);
    return 0;
}

int IrisTz::enroll(const hw_auth_token_t& hat, uint64_t challenge, const std::string& storePath) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    constexpr size_t kMaxPath = 100;
    if (storePath.size() > kMaxPath) return -EINVAL;
    uint8_t* b = sbuf();
    memset(b, 0, 0x100);
    wr<uint32_t>(b, 0, CMD_ENROLL);
    memcpy(b + 4, &hat, kHatLen);
    wr<uint64_t>(b, 73, challenge);
    memcpy(b + 81, storePath.data(), storePath.size());
    wr<uint32_t>(b, 181, storePath.size());
    return sendCmd(CMD_ENROLL, 0xC0, 0x40, "Enroll");
}

int IrisTz::onEnrollFrame(const uint8_t* pixels, int stride, uint32_t gid, int width, int height,
                          int rotation, FrameResult* result) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    if (int ret = stageFrameLocked(pixels, stride, width, height); ret != 0) return ret;
    return enrollFrameLocked(mFrameBuf.fd, gid, width, height, rotation, result);
}

int IrisTz::onEnrollFrame(int fd, uint32_t gid, int width, int height, int rotation,
                          FrameResult* result) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    return enrollFrameLocked(fd, gid, width, height, rotation, result);
}

int IrisTz::enrollFrameLocked(int fd, uint32_t gid, int width, int height, int rotation,
                              FrameResult* result) {
    uint8_t* b = sbuf();
    memset(b, 0, 0x800C0);
    wr<uint32_t>(b, 0, CMD_ON_ENROLL_FRAME);
    wr<int32_t>(b, 12, width);
    wr<int32_t>(b, 16, height);
    wr<int32_t>(b, 20, rotation);
    wr<int32_t>(b, 24, 0);
    wr<uint32_t>(b, 28, gid);
    int ret = sendCmdWithFd(CMD_ON_ENROLL_FRAME, fd, 0x40, 0x80080, "OnEnrollFrame");
    // The frame status below is the result; the TA status is only logged.
    if (ret == -EIO || ret == -EPROTO) return ret;

    uint32_t len = rd<uint32_t>(b, 0x80048);
    result->status = rd<int32_t>(b, 0x8004C);
    result->progress = rd<int32_t>(b, 0x80050);
    memcpy(&result->eyes, b + 0x80058, sizeof(result->eyes));
    memcpy(&result->settings, b + 0x80090, sizeof(result->settings));
    if (len > kMaxFrameData) len = 0;
    result->templ.assign(b + 0x48, b + 0x48 + len);
    return 0;
}

int IrisTz::getPreviewFrame(int fd, int width, int height, int rotation, int outWidth,
                            int outHeight, std::vector<uint8_t>* out) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    constexpr uint32_t kRespLen = 0x1B31C0;
    if (outWidth <= 0 || outHeight <= 0 || outWidth * outHeight > kRespLen - 8) return -EINVAL;
    uint8_t* b = sbuf();
    memset(b, 0, 0x40 + kRespLen);
    wr<uint32_t>(b, 0, CMD_GET_PREVIEW_FRAME);
    wr<int32_t>(b, 12, width);
    wr<int32_t>(b, 16, height);
    wr<int32_t>(b, 20, 1);
    wr<int32_t>(b, 24, rotation);
    wr<int32_t>(b, 28, outWidth);
    wr<int32_t>(b, 32, outHeight);
    int ret = sendCmdWithFd(CMD_GET_PREVIEW_FRAME, fd, 0x40, kRespLen, "GetPreviewFrame");
    if (ret != 0) return ret;
    out->assign(b + 0x48, b + 0x48 + outWidth * outHeight);
    return 0;
}

int IrisTz::getPreviewFrameDone(int fd, int width, int height) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    uint8_t* b = sbuf();
    memset(b, 0, 0x80);
    wr<uint32_t>(b, 0, CMD_GET_PREVIEW_FRAME_DONE);
    wr<int32_t>(b, 12, width);
    wr<int32_t>(b, 16, height);
    return sendCmdWithFd(CMD_GET_PREVIEW_FRAME_DONE, fd, 0x40, 0x40, "GetPreviewFrameDone");
}

int IrisTz::securePreviewDone(int fd, int width, int height) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    uint8_t* b = sbuf();
    memset(b, 0, 0x80);
    wr<uint32_t>(b, 0, CMD_SECURE_PREVIEW_DONE);
    wr<int32_t>(b, 12, width);
    wr<int32_t>(b, 16, height);
    return sendCmdWithFd(CMD_SECURE_PREVIEW_DONE, fd, 0x40, 0x40, "SecurePreviewDone");
}

int IrisTz::initAuthenticate(const std::vector<uint8_t>& templ, uint32_t gid,
                             const std::string& storePath) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    constexpr size_t kMaxPath = 100;
    // The TA reads a template set: per template [tag][BE length][template]
    constexpr size_t kSetHeader = 5;
    const size_t setLen = templ.size() + kSetHeader;
    if (templ.empty() || setLen > kIonSize || storePath.size() > kMaxPath) return -EINVAL;
    uint8_t* set = mTemplBuf.map;
    set[0] = 0;
    set[1] = templ.size() >> 24;
    set[2] = templ.size() >> 16;
    set[3] = templ.size() >> 8;
    set[4] = templ.size();
    memcpy(set + kSetHeader, templ.data(), templ.size());

    uint8_t* b = sbuf();
    memset(b, 0, 0x1C0);
    wr<uint32_t>(b, 0, CMD_INIT_AUTHENTICATE);
    wr<uint32_t>(b, 12, setLen);
    wr<uint32_t>(b, 16, gid);
    wr<uint32_t>(b, 20, 0);  // no FIDO data
    memcpy(b + 224, storePath.data(), storePath.size());
    wr<uint32_t>(b, 324, storePath.size());
    wr<int32_t>(b, 328, kInitAuthFlags);
    return sendCmdWithFd(CMD_INIT_AUTHENTICATE, mTemplBuf.fd, 0x180, 0x40, "InitAuthenticate");
}

int IrisTz::onIdentifyFrame(const uint8_t* pixels, int stride, int width, int height,
                            int rotation, FrameResult* result) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    if (int ret = stageFrameLocked(pixels, stride, width, height); ret != 0) return ret;
    return identifyFrameLocked(mFrameBuf.fd, width, height, rotation, result);
}

int IrisTz::onIdentifyFrame(int fd, int width, int height, int rotation, FrameResult* result) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    return identifyFrameLocked(fd, width, height, rotation, result);
}

int IrisTz::identifyFrameLocked(int fd, int width, int height, int rotation,
                                FrameResult* result) {
    uint8_t* b = sbuf();
    memset(b, 0, 0x800C0);
    wr<uint32_t>(b, 0, CMD_ON_IDENTIFY_FRAME);
    wr<int32_t>(b, 12, width);
    wr<int32_t>(b, 16, height);
    wr<int32_t>(b, 20, rotation);
    wr<int32_t>(b, 24, 0);
    int ret = sendCmdWithFd(CMD_ON_IDENTIFY_FRAME, fd, 0x40, 0x80080, "OnIdentifyFrame");
    // The frame status below is the result; the TA status is only logged.
    if (ret == -EIO || ret == -EPROTO) return ret;

    result->status = rd<int32_t>(b, 0x48);
    result->progress = 0;
    memcpy(&result->eyes, b + 0x4C, sizeof(result->eyes));
    memcpy(&result->settings, b + 0x84, sizeof(result->settings));
    result->templ.clear();
    if (rd<uint32_t>(b, 0x8009C) != 0) {
        uint32_t len = rd<uint32_t>(b, 0x80098);
        if (len <= kMaxFrameData) result->templ.assign(b + 0x98, b + 0x98 + len);
    }
    return 0;
}

int IrisTz::authenticate(hw_auth_token_t* hat) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    uint8_t* b = sbuf();
    memset(b, 0, 0x500);
    wr<uint32_t>(b, 0, CMD_AUTHENTICATE);
    memcpy(b + 8, hat, kHatLen);
    int ret = sendCmd(CMD_AUTHENTICATE, 0x80, 0x480, "Authenticate");
    if (ret != 0) return ret;
    if (rd<uint32_t>(b, 205) == 0) {
        LOG(ERROR) << "Authenticate: no auth token from the TA";
        return -EPROTO;
    }
    memcpy(hat, b + 136, kHatLen);
    return 0;
}

int IrisTz::getAuthId(uint64_t* authId) {
    std::lock_guard<std::mutex> lock(mLock);
    if (!isOpen()) return -ENODEV;
    uint8_t* b = sbuf();
    memset(b, 0, 0x80);
    wr<uint32_t>(b, 0, CMD_GET_AUTH_ID);
    wr<int32_t>(b, 4, 0);
    int ret = sendCmd(CMD_GET_AUTH_ID, 0x40, 0x40, "GetAuthId");
    if (ret == 0) *authId = rd<uint64_t>(b, 0x48);
    return ret;
}

}  // namespace iris

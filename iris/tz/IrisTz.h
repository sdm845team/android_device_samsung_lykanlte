/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <hardware/hw_auth_token.h>

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

struct QSEECom_handle;

namespace iris {

// Camera parameters for the TA's auto exposure: current, minimum and maximum
// of exposure (ns), sensor gain, LED pulse width (ns), LED pulse delay (ns)
// and LED current (DAC step).
struct CameraParams {
    struct Values {
        int32_t exposureNs;
        int32_t gain;
        int32_t pulseWidthNs;
        int32_t pulseDelayNs;
        int32_t ledCurrent;
    };
    Values cur;
    Values min;
    Values max;
};
static_assert(sizeof(CameraParams) == 60);

// Per-frame settings requested by the TA. A negative value means unchanged.
using IrSettings = CameraParams::Values;

// Eye detection details reported for each frame.
struct EyeInfo {
    uint8_t raw[56];
};

struct FrameResult {
    int32_t status;     // 0 = done (match / enrollment complete), > 0 = keep going, < 0 = error
    int32_t progress;   // enrollment only
    EyeInfo eyes;
    IrSettings settings;
    std::vector<uint8_t> templ;  // new or updated template, if any
};

// Client of the "sec_iris" trusted application. Calls are serialised.
class IrisTz {
  public:
    static constexpr int kBioTypeIris = 0;
    static constexpr int kStatusNoMatch = 4002;

    ~IrisTz();

    int open(int bioType);
    void close();
    bool isOpen() const;

    int initLib(bool oneEye, const CameraParams& params, int width, int height);
    int getVersion(std::string* version);

    // Makes sure the TA knows the HMAC key for auth tokens, fetching it from
    // the keymaster TA through authhat the first time.
    int provisionHatKey();

    // Opens authhat to get an encrypted enrollment challenge.
    int preEnroll(std::vector<uint8_t>* challengeBlob, uint64_t* challengeHint);
    int decryptMetaData(int type, const std::vector<uint8_t>& blob, uint64_t* out);
    int encryptMetaData(int type, uint64_t value, std::vector<uint8_t>* out);

    int enroll(const hw_auth_token_t& hat, uint64_t challenge, const std::string& storePath);
    // Frames are 8-bit IR images, copied to a buffer the TA can read
    int onEnrollFrame(const uint8_t* pixels, int stride, uint32_t gid, int width, int height,
                      int rotation, FrameResult* result);
    // A frame the camera wrote to a secure buffer, which the TA reads in place
    int onEnrollFrame(int fd, uint32_t gid, int width, int height, int rotation,
                      FrameResult* result);

    // Stock brackets each frame call with these: a grey image of the (secure) frame,
    // scaled by the TA, and a release of the frame
    int getPreviewFrame(int fd, int width, int height, int rotation, int outWidth, int outHeight,
                        std::vector<uint8_t>* out);
    int getPreviewFrameDone(int fd, int width, int height);
    // Ends the TA's processing of a frame from the secure camera session
    int securePreviewDone(int fd, int width, int height);

    int initAuthenticate(const std::vector<uint8_t>& templ, uint32_t gid,
                         const std::string& storePath);
    int onIdentifyFrame(const uint8_t* pixels, int stride, int width, int height, int rotation,
                        FrameResult* result);
    int onIdentifyFrame(int fd, int width, int height, int rotation, FrameResult* result);
    int authenticate(hw_auth_token_t* hat);
    int getAuthId(uint64_t* authId);

  private:
    // Physically contiguous, from the QSEECom heap like stock
    struct IonBuffer {
        int fd = -1;
        uint8_t* map = nullptr;
        size_t size = 0;

        int alloc(size_t len);
        void free();
    };

    int openLocked(int bioType);
    void closeLocked();
    int allocIonLocked();
    void freeIonLocked();
    int stageFrameLocked(const uint8_t* pixels, int stride, int width, int height);
    int enrollFrameLocked(int fd, uint32_t gid, int width, int height, int rotation,
                          FrameResult* result);
    int identifyFrameLocked(int fd, int width, int height, int rotation, FrameResult* result);
    int sendCmd(uint32_t cmdId, uint32_t sendLen, uint32_t respLen, const char* what);
    int sendCmdWithFd(uint32_t cmdId, int fd, uint32_t sendLen, uint32_t respLen,
                      const char* what);
    int checkResponse(uint32_t cmdId, uint32_t respOffset, const char* what);
    uint8_t* sbuf();

    int fetchHatKeyLocked();
    int sendHatKeyLocked();

    std::mutex mLock;
    QSEECom_handle* mHandle = nullptr;
    int mBioType = kBioTypeIris;

    IonBuffer mTemplBuf;  // InitAuthenticate
    IonBuffer mFrameBuf;

    std::vector<uint8_t> mHatKey;
};

}  // namespace iris

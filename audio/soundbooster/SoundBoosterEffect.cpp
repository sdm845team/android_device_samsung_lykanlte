/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * SoundBooster effect for lib_SoundBooster_ver950, modelled on the stock
 * libsamsungSoundbooster_plus.so and the Samsung AudioFlinger effect stage:
 * - Music is processed in mode 1 (SoundBooster_Music). The stock stage picks
 *   it for the music sub-stage of deep-buffer outputs, mode 2
 *   (SoundBooster_Legacy + stereo-to-mono) for other streams and mode 0
 *   (SoundBooster_Lite) for fast outputs. AOSP sends EFFECT_CMD_INIT without
 *   the mode, so it defaults to music and can be changed with a parameter.
 * - The speaker music volume curve is passed to LoadParameter.
 * - Processing is limited to the speaker.
 */

#define LOG_TAG "SoundBoosterPlus"

#include <errno.h>
#include <math.h>
#include <string.h>

#include <mutex>
#include <new>
#include <vector>

#include <hardware/audio_effect.h>
#include <log/log.h>
#include <system/audio.h>

// lib_SoundBooster_ver950 API, declared to match its exported symbols.
enum SB_BitDepth_T {
    SB_BIT_DEPTH_16 = 0,
    SB_BIT_DEPTH_8_24 = 1,
    SB_BIT_DEPTH_FLOAT = 3,
};

enum SB_Device_Orientation_T {
    SB_ORIENTATION_0 = 0,
    SB_ORIENTATION_90 = 1,
    SB_ORIENTATION_180 = 2,
    SB_ORIENTATION_270 = 3,
};

class SoundBooster_Interface_IF;

class SoundBooster_Interface {
  public:
    int Init(SB_BitDepth_T bitDepth);
    int SamplingRateConfig(int sampleRate);
    int LoadParameter(const char* path, bool tuningMode, float* volumeTable);
    int SetMotion(int motion);
    int SetOrientation(SB_Device_Orientation_T orientation);
    int BuffClear();
    int Exe(void* out, const void* in, int frames, float volumeDb);
};

class SoundBooster_Interface_Factory {
  public:
    static SoundBooster_Interface_IF* Create(int mode);
    static void Destroy(SoundBooster_Interface_IF* booster);
};

namespace {

const effect_uuid_t kTypeUuid = {
        0xee8aeac0, 0x5d4b, 0x11e5, 0xa837, {0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66}};
const effect_uuid_t kImplUuid = {
        0x50de45f0, 0x5d4c, 0x11e5, 0xa837, {0x08, 0x00, 0x20, 0x0c, 0x9a, 0x66}};

const effect_descriptor_t kDescriptor = {
        .type = kTypeUuid,
        .uuid = kImplUuid,
        .apiVersion = EFFECT_CONTROL_API_VERSION,
        .flags = EFFECT_FLAG_TYPE_INSERT | EFFECT_FLAG_INSERT_LAST | EFFECT_FLAG_VOLUME_IND |
                 EFFECT_FLAG_DEVICE_IND,
        .cpuLoad = 75,
        .memoryUsage = 25,
        .name = "SoundBooster Plus",
        .implementor = "Samsung",
};

constexpr const char* kParamFile = "/vendor/etc/SoundBoosterParam.txt";

constexpr int kModeLite = 0;
constexpr int kModeMusic = 1;
constexpr int kModeLegacy = 2;

// Samsung speaker music volume curve: 100 - attenuation in dB per volume index.
constexpr float kVolumeTable[] = {0, 51, 56, 61, 65, 68, 71, 75, 76, 79, 81, 84, 87, 91, 96, 100};

constexpr uint32_t kChannels = 2;

// Stock EFFECT_CMD_INIT payload sent by the Samsung effect stage.
struct SamsungInitPayload {
    uint32_t reserved[3];
    uint32_t trackChannels;
    uint32_t threadChannels;
    uint32_t trackFormat;
    uint32_t mode;
};

enum Param : int32_t {
    PARAM_RELOAD_TUNING = 0,
    PARAM_ROTATION = 1,
    PARAM_FLAT_MOTION = 2,
    PARAM_MODE = 3,
};

struct Context {
    const struct effect_interface_s* itfe;  // effect_handle_t points here

    std::mutex lock;
    SoundBooster_Interface_IF* booster = nullptr;
    int mode = kModeMusic;
    float volumeTable[16];
    effect_config_t config = {};
    bool configured = false;
    bool enabled = false;
    bool speaker = false;
    float volumeDb = 0.0f;
    int32_t rotation = 0;
    int32_t flatMotion = 1;
    std::vector<float> scratch;

    SoundBooster_Interface* dsp() const {
        return reinterpret_cast<SoundBooster_Interface*>(booster);
    }
};

bool isValidMode(int mode) {
    return mode == kModeLite || mode == kModeMusic || mode == kModeLegacy;
}

void createBooster(Context* ctx, int mode) {
    if (ctx->booster != nullptr) {
        SoundBooster_Interface_Factory::Destroy(ctx->booster);
    }
    ctx->mode = mode;
    ctx->booster = SoundBooster_Interface_Factory::Create(mode);
    ctx->configured = false;
    ALOGI("Allocate SoundBooster mode:%d", mode);
}

void loadTuning(Context* ctx) {
    if (ctx->dsp()->LoadParameter(kParamFile, false, ctx->volumeTable) != 0) {
        ALOGE("Failed to load %s", kParamFile);
    }
}

void initBooster(Context* ctx) {
    ctx->dsp()->Init(SB_BIT_DEPTH_FLOAT);
    ctx->dsp()->SamplingRateConfig(static_cast<int>(ctx->config.inputCfg.samplingRate));
    loadTuning(ctx);
    if (ctx->rotation != SB_ORIENTATION_0) {
        ctx->dsp()->SetOrientation(static_cast<SB_Device_Orientation_T>(ctx->rotation));
    }
    ctx->configured = true;
    ALOGI("Configured mode %d for %u Hz", ctx->mode, ctx->config.inputCfg.samplingRate);
}

int setMode(Context* ctx, int mode) {
    if (!isValidMode(mode)) {
        return -EINVAL;
    }
    if (mode == ctx->mode && ctx->booster != nullptr) {
        return 0;
    }
    // Recreating drops configured, the stored config is still valid.
    bool configured = ctx->configured;
    createBooster(ctx, mode);
    if (ctx->booster == nullptr) {
        return -ENODEV;
    }
    if (configured) {
        initBooster(ctx);
    }
    return 0;
}

int setConfig(Context* ctx, const effect_config_t* config) {
    const buffer_config_t& in = config->inputCfg;
    const buffer_config_t& out = config->outputCfg;
    if (in.samplingRate != out.samplingRate || in.samplingRate == 0 ||
        in.format != AUDIO_FORMAT_PCM_FLOAT || out.format != AUDIO_FORMAT_PCM_FLOAT ||
        in.channels != AUDIO_CHANNEL_OUT_STEREO || out.channels != AUDIO_CHANNEL_OUT_STEREO ||
        (out.accessMode != EFFECT_BUFFER_ACCESS_WRITE &&
         out.accessMode != EFFECT_BUFFER_ACCESS_ACCUMULATE)) {
        ALOGE("Unsupported config: rate %u/%u format %#x/%#x channels %#x/%#x", in.samplingRate,
              out.samplingRate, in.format, out.format, in.channels, out.channels);
        return -EINVAL;
    }
    if (ctx->booster == nullptr) {
        return -ENODEV;
    }

    bool reinit = !ctx->configured || ctx->config.inputCfg.samplingRate != in.samplingRate;
    ctx->config = *config;
    if (reinit) {
        initBooster(ctx);
    }
    return 0;
}

void setDevice(Context* ctx, uint32_t device) {
    bool speaker = (device & AUDIO_DEVICE_OUT_SPEAKER) != 0;
    if (speaker && !ctx->speaker && ctx->configured) {
        ctx->dsp()->BuffClear();
    }
    ctx->speaker = speaker;
}

void setVolume(Context* ctx, const uint32_t* volume) {
    // 8.24 fixed point
    float left = volume[0] / static_cast<float>(1 << 24);
    float right = volume[1] / static_cast<float>(1 << 24);
    ctx->volumeDb = 20.0f * log10f(fmaxf(left, right) + 1e-5f);
}

int setParam(Context* ctx, const effect_param_t* param, uint32_t size) {
    if (size < sizeof(effect_param_t) + sizeof(int32_t) || param->psize != sizeof(int32_t) ||
        size < sizeof(effect_param_t) + param->psize + param->vsize) {
        return -EINVAL;
    }
    int32_t id;
    memcpy(&id, param->data, sizeof(id));
    if (id == PARAM_RELOAD_TUNING) {
        if (ctx->configured) {
            loadTuning(ctx);
        }
        return 0;
    }

    if (param->vsize < sizeof(int32_t)) {
        return -EINVAL;
    }
    int32_t value;
    memcpy(&value, param->data + param->psize, sizeof(value));
    switch (id) {
        case PARAM_ROTATION:
            if (value < SB_ORIENTATION_0 || value > SB_ORIENTATION_270) {
                return -EINVAL;
            }
            // The library counts 90 and 270 degrees the other way around.
            if (value == SB_ORIENTATION_90) {
                value = SB_ORIENTATION_270;
            } else if (value == SB_ORIENTATION_270) {
                value = SB_ORIENTATION_90;
            }
            ctx->rotation = value;
            ctx->dsp()->SetOrientation(static_cast<SB_Device_Orientation_T>(value));
            return 0;
        case PARAM_FLAT_MOTION:
            ctx->flatMotion = value;
            ctx->dsp()->SetMotion(value);
            return 0;
        case PARAM_MODE:
            return setMode(ctx, value);
        default:
            return -EINVAL;
    }
}

int process(effect_handle_t self, audio_buffer_t* in, audio_buffer_t* out) {
    auto* ctx = reinterpret_cast<Context*>(self);
    if (ctx == nullptr || in == nullptr || out == nullptr || in->f32 == nullptr ||
        out->f32 == nullptr || in->frameCount != out->frameCount) {
        return -EINVAL;
    }

    std::lock_guard<std::mutex> guard(ctx->lock);
    if (!ctx->enabled) {
        return -ENODATA;
    }

    const size_t frames = in->frameCount;
    const size_t samples = frames * kChannels;
    const bool accumulate = ctx->config.outputCfg.accessMode == EFFECT_BUFFER_ACCESS_ACCUMULATE;
    const bool active = ctx->configured && ctx->speaker;

    if (accumulate) {
        const float* src = in->f32;
        if (active) {
            ctx->scratch.assign(in->f32, in->f32 + samples);
            ctx->dsp()->Exe(ctx->scratch.data(), ctx->scratch.data(), static_cast<int>(frames),
                            ctx->volumeDb);
            src = ctx->scratch.data();
        }
        for (size_t i = 0; i < samples; i++) {
            out->f32[i] += src[i];
        }
        return 0;
    }

    if (out->f32 != in->f32) {
        memcpy(out->f32, in->f32, samples * sizeof(float));
    }
    if (active) {
        ctx->dsp()->Exe(out->f32, out->f32, static_cast<int>(frames), ctx->volumeDb);
    }
    return 0;
}

int command(effect_handle_t self, uint32_t cmdCode, uint32_t cmdSize, void* cmdData,
            uint32_t* replySize, void* replyData) {
    auto* ctx = reinterpret_cast<Context*>(self);
    if (ctx == nullptr) {
        return -EINVAL;
    }

    auto replyStatus = [&](int status) {
        if (replySize == nullptr || replyData == nullptr || *replySize < sizeof(int)) {
            return -EINVAL;
        }
        *static_cast<int*>(replyData) = status;
        *replySize = sizeof(int);
        return 0;
    };

    std::lock_guard<std::mutex> guard(ctx->lock);
    switch (cmdCode) {
        case EFFECT_CMD_INIT: {
            int mode = ctx->mode;
            if (cmdData != nullptr && cmdSize >= sizeof(SamsungInitPayload)) {
                mode = static_cast<int>(static_cast<SamsungInitPayload*>(cmdData)->mode);
            }
            if (!isValidMode(mode)) {
                ALOGE("Invalid SoundBooster mode %d", mode);
                mode = kModeMusic;
            }
            return replyStatus(setMode(ctx, mode));
        }

        case EFFECT_CMD_SET_CONFIG:
            if (cmdData == nullptr || cmdSize != sizeof(effect_config_t)) {
                return -EINVAL;
            }
            return replyStatus(setConfig(ctx, static_cast<effect_config_t*>(cmdData)));

        case EFFECT_CMD_GET_CONFIG:
            if (replyData == nullptr || replySize == nullptr ||
                *replySize != sizeof(effect_config_t)) {
                return -EINVAL;
            }
            *static_cast<effect_config_t*>(replyData) = ctx->config;
            return 0;

        case EFFECT_CMD_RESET:
            if (ctx->configured) {
                ctx->dsp()->BuffClear();
            }
            return 0;

        case EFFECT_CMD_ENABLE:
        case EFFECT_CMD_DISABLE:
            if (ctx->booster == nullptr) {
                return -ENODEV;
            }
            ctx->enabled = cmdCode == EFFECT_CMD_ENABLE;
            if (ctx->enabled && ctx->configured) {
                ctx->dsp()->BuffClear();
            }
            return replyStatus(0);

        case EFFECT_CMD_SET_PARAM:
        case EFFECT_CMD_SET_PARAM_DEFERRED:
        case EFFECT_CMD_SET_PARAM_COMMIT:
            if (cmdData == nullptr || ctx->booster == nullptr) {
                return -EINVAL;
            }
            return replyStatus(setParam(ctx, static_cast<effect_param_t*>(cmdData), cmdSize));

        case EFFECT_CMD_SET_DEVICE:
            if (cmdData == nullptr || cmdSize != sizeof(uint32_t)) {
                return -EINVAL;
            }
            setDevice(ctx, *static_cast<uint32_t*>(cmdData));
            return 0;

        case EFFECT_CMD_SET_VOLUME:
            if (cmdData == nullptr || cmdSize != 2 * sizeof(uint32_t)) {
                return -EINVAL;
            }
            setVolume(ctx, static_cast<uint32_t*>(cmdData));
            return 0;

        case EFFECT_CMD_SET_AUDIO_MODE:
            return 0;

        case EFFECT_CMD_DUMP:
            ALOGI("mode %d configured %d enabled %d speaker %d volume %.1f dB rotation %d motion "
                  "%d",
                  ctx->mode, ctx->configured, ctx->enabled, ctx->speaker, ctx->volumeDb,
                  ctx->rotation, ctx->flatMotion);
            return 0;

        default:
            return -EINVAL;
    }
}

int getDescriptor(effect_handle_t self, effect_descriptor_t* descriptor) {
    if (self == nullptr || descriptor == nullptr) {
        return -EINVAL;
    }
    *descriptor = kDescriptor;
    return 0;
}

const struct effect_interface_s kInterface = {
        process,
        command,
        getDescriptor,
        nullptr,
};

int libCreate(const effect_uuid_t* uuid, int32_t /* sessionId */, int32_t /* ioId */,
              effect_handle_t* handle) {
    if (uuid == nullptr || handle == nullptr || memcmp(uuid, &kImplUuid, sizeof(*uuid)) != 0) {
        return -EINVAL;
    }
    auto* ctx = new (std::nothrow) Context();
    if (ctx == nullptr) {
        return -ENOMEM;
    }
    ctx->itfe = &kInterface;
    memcpy(ctx->volumeTable, kVolumeTable, sizeof(kVolumeTable));
    *handle = reinterpret_cast<effect_handle_t>(ctx);
    return 0;
}

int libRelease(effect_handle_t handle) {
    auto* ctx = reinterpret_cast<Context*>(handle);
    if (ctx == nullptr) {
        return -EINVAL;
    }
    if (ctx->booster != nullptr) {
        SoundBooster_Interface_Factory::Destroy(ctx->booster);
    }
    delete ctx;
    return 0;
}

int libGetDescriptor(const effect_uuid_t* uuid, effect_descriptor_t* descriptor) {
    if (uuid == nullptr || descriptor == nullptr ||
        (memcmp(uuid, &kImplUuid, sizeof(*uuid)) != 0 &&
         memcmp(uuid, &kTypeUuid, sizeof(*uuid)) != 0)) {
        return -EINVAL;
    }
    *descriptor = kDescriptor;
    return 0;
}

}  // namespace

extern "C" __attribute__((visibility("default"))) audio_effect_library_t
        AUDIO_EFFECT_LIBRARY_INFO_SYM = {
                .tag = AUDIO_EFFECT_LIBRARY_TAG,
                .version = EFFECT_LIBRARY_API_VERSION,
                .name = "SoundBooster Plus Library",
                .implementor = "The LineageOS Project",
                .create_effect = libCreate,
                .release_effect = libRelease,
                .get_descriptor = libGetDescriptor,
};

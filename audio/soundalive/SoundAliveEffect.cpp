/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * Wraps the stock SoundAlivePlus effect (libaudiosaplus_sec.so). The Samsung
 * AudioFlinger sends EFFECT_CMD_INIT with the track/thread channel counts and
 * format; AOSP sends it without a payload, so the effect lazily initializes on
 * the first process() call with hardcoded 44.1 kHz / 16-bit and ignores the
 * EFFECT_CMD_SET_CONFIG received before. Supply the payload instead.
 */

#define LOG_TAG "SoundAliveEffectPlus"

#include <dlfcn.h>
#include <errno.h>

#include <new>

#include <hardware/audio_effect.h>
#include <log/log.h>
#include <system/audio.h>

namespace {

#ifdef __LP64__
constexpr const char* kSoundAliveLibrary = "/vendor/lib64/soundfx/libaudiosaplus_sec.so";
#else
constexpr const char* kSoundAliveLibrary = "/vendor/lib/soundfx/libaudiosaplus_sec.so";
#endif

constexpr uint32_t kChannelCount = 2;

struct SamsungInitPayload {
    uint32_t reserved[3];
    uint32_t trackChannels;
    uint32_t threadChannels;
    uint32_t trackFormat;
};

struct WrappedEffect {
    const struct effect_interface_s* itfe;  // effect_handle_t points here
    effect_handle_t inner;
};

audio_effect_library_t* innerLibrary() {
    static audio_effect_library_t* library = []() -> audio_effect_library_t* {
        void* handle = dlopen(kSoundAliveLibrary, RTLD_NOW);
        if (handle == nullptr) {
            ALOGE("Failed to load %s: %s", kSoundAliveLibrary, dlerror());
            return nullptr;
        }
        auto* lib = static_cast<audio_effect_library_t*>(
                dlsym(handle, AUDIO_EFFECT_LIBRARY_INFO_SYM_AS_STR));
        if (lib == nullptr) {
            ALOGE("No effect library info in %s", kSoundAliveLibrary);
        }
        return lib;
    }();
    return library;
}

effect_handle_t innerHandle(effect_handle_t self) {
    return reinterpret_cast<WrappedEffect*>(self)->inner;
}

int wrapperProcess(effect_handle_t self, audio_buffer_t* in, audio_buffer_t* out) {
    effect_handle_t inner = innerHandle(self);
    return (*inner)->process(inner, in, out);
}

int wrapperCommand(effect_handle_t self, uint32_t cmdCode, uint32_t cmdSize, void* cmdData,
                   uint32_t* replySize, void* replyData) {
    effect_handle_t inner = innerHandle(self);
    if (cmdCode == EFFECT_CMD_INIT && cmdSize < sizeof(SamsungInitPayload)) {
        SamsungInitPayload payload = {
                .reserved = {},
                .trackChannels = kChannelCount,
                .threadChannels = kChannelCount,
                .trackFormat = AUDIO_FORMAT_PCM_FLOAT,
        };
        return (*inner)->command(inner, cmdCode, sizeof(payload), &payload, replySize,
                                 replyData);
    }
    return (*inner)->command(inner, cmdCode, cmdSize, cmdData, replySize, replyData);
}

int wrapperGetDescriptor(effect_handle_t self, effect_descriptor_t* descriptor) {
    effect_handle_t inner = innerHandle(self);
    return (*inner)->get_descriptor(inner, descriptor);
}

int wrapperProcessReverse(effect_handle_t self, audio_buffer_t* in, audio_buffer_t* out) {
    effect_handle_t inner = innerHandle(self);
    if ((*inner)->process_reverse == nullptr) {
        return -ENOSYS;
    }
    return (*inner)->process_reverse(inner, in, out);
}

const struct effect_interface_s kWrapperInterface = {
        wrapperProcess,
        wrapperCommand,
        wrapperGetDescriptor,
        wrapperProcessReverse,
};

int createEffect(const effect_uuid_t* uuid, int32_t sessionId, int32_t ioId,
                 effect_handle_t* handle) {
    audio_effect_library_t* lib = innerLibrary();
    if (lib == nullptr || handle == nullptr) {
        return -EINVAL;
    }

    effect_handle_t inner;
    int ret = lib->create_effect(uuid, sessionId, ioId, &inner);
    if (ret != 0) {
        return ret;
    }

    auto* effect = new (std::nothrow) WrappedEffect{&kWrapperInterface, inner};
    if (effect == nullptr) {
        lib->release_effect(inner);
        return -ENOMEM;
    }
    *handle = reinterpret_cast<effect_handle_t>(effect);
    return 0;
}

int releaseEffect(effect_handle_t handle) {
    audio_effect_library_t* lib = innerLibrary();
    if (lib == nullptr || handle == nullptr) {
        return -EINVAL;
    }

    auto* effect = reinterpret_cast<WrappedEffect*>(handle);
    int ret = lib->release_effect(effect->inner);
    delete effect;
    return ret;
}

int getDescriptor(const effect_uuid_t* uuid, effect_descriptor_t* descriptor) {
    audio_effect_library_t* lib = innerLibrary();
    if (lib == nullptr) {
        return -EINVAL;
    }
    return lib->get_descriptor(uuid, descriptor);
}

}  // namespace

extern "C" __attribute__((visibility("default"))) audio_effect_library_t
        AUDIO_EFFECT_LIBRARY_INFO_SYM = {
                .tag = AUDIO_EFFECT_LIBRARY_TAG,
                .version = EFFECT_LIBRARY_API_VERSION,
                .name = "SoundAlivePlus Wrapper",
                .implementor = "The LineageOS Project",
                .create_effect = createEffect,
                .release_effect = releaseEffect,
                .get_descriptor = getDescriptor,
};

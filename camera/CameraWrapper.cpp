/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The Samsung camera HAL picks the sensor mode of a session by a
 * "recording-fps" parameter, which only Samsung's framework sets, and it runs at
 * 30 FPS without it. Advertise 60 FPS the AOSP way instead, as a session key,
 * and translate it to that parameter.
 *
 * Its use cases for 60 FPS need DDR above the level that the bandwidth governors
 * pick, or the second IFE overflows. It asks for that through QTI perf locks,
 * which don't exist here, so ask the power HAL instead.
 *
 * It also has cameras under IDs that only Samsung's framework knows about. Add
 * the telephoto one after the regular cameras, and the iris one after it. The
 * iris camera is a hidden secure camera, for vendor clients only, without its
 * IR LED as a torch.
 */

#define LOG_TAG "CameraWrapper"

#include <aidl/android/hardware/power/IPower.h>
#include <android/binder_manager.h>
#include <dlfcn.h>
#include <errno.h>
#include <hardware/camera3.h>
#include <hardware/camera_common.h>
#include <log/log.h>
#include <stdlib.h>
#include <string.h>
#include <system/camera_metadata.h>

#include <algorithm>
#include <map>
#include <set>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace {

using aidl::android::hardware::power::IPower;
using aidl::android::hardware::power::Mode;

constexpr char kVendorHal[] = "/vendor/lib/hw/camera.qcom.so";

constexpr int32_t kHighFps = 60;
// Only the use cases for Samsung's camera app may use both IFEs, and a single
// one is too slow for the 60 FPS sensor modes
constexpr char kHighFpsParameters[] = "samsungcamera=true;recording-fps=60;";
constexpr char kDefaultParameters[] = "samsungcamera=false;recording-fps=0;";
constexpr int64_t kHighFpsMaxFrameDurationNs = 16700000;
constexpr int32_t kHighFpsMinWidth = 1920;
constexpr int32_t kHighFpsMinHeight = 1080;
// The power HAL mode with the DDR floor of the 60 FPS use cases
constexpr Mode kHighFpsPowerMode = Mode::CAMERA_STREAMING_HIGH;

// The telephoto camera in the HAL
constexpr int kVendorTelephotoId = 50;
// The iris camera in the HAL, with the use case of Samsung's iris service
constexpr int kVendorIrisId = 90;
// The HAL enables the secure sensor path only for samsungcamera=true with this shooting mode
constexpr char kIrisParameters[] = "samsungcamera=true;recording-fps=0;shootingmode=18;";
// Samsung's per-stream option (camera3_stream_t.reserved[0]) for the iris stream
constexpr uintptr_t kIrisStreamOption = 0x10;
// The HAL gives 51, which keeps the iris camera from running next to the front one
constexpr int kIrisResourceCost = 49;

// Samsung's setParameters(), in the first reserved slot of the device ops
using SetParameters = void (*)(const camera3_device*, const char*);
// Samsung's set_torch_mode() takes the flashlight level (1 - 5) as well
using SetTorchModeWithStrength = int (*)(const char* id, bool enabled, int strength);
// The level with the current of the torch in the camera's own torch mode
constexpr int kTorchStrength = 5;

struct MetadataDeleter {
    void operator()(camera_metadata_t* metadata) const { free_camera_metadata(metadata); }
};
using Metadata = std::unique_ptr<camera_metadata_t, MetadataDeleter>;

const camera_module_t* gVendorModule;
const camera3_device_ops_t* gVendorOps;
camera3_device_ops_t gOps;
int (*gVendorClose)(hw_device_t*);
const camera_module_callbacks_t* gFrameworkCallbacks;
std::mutex gLock;
std::map<int, Metadata> gCharacteristics;
std::set<const camera3_device*> gIrisDevices;
std::set<const camera3_device*> gHighFpsDevices;
std::shared_ptr<IPower> gPower;

// Conflicting device lists in framework IDs
struct ConflictingDevices {
    std::vector<std::string> ids;
    std::vector<char*> ptrs;
};
std::map<int, ConflictingDevices> gConflictingDevices;

template <typename T>
const T* dataOf(const camera_metadata_ro_entry_t& entry);
template <>
const int32_t* dataOf(const camera_metadata_ro_entry_t& entry) {
    return entry.data.i32;
}
template <>
const int64_t* dataOf(const camera_metadata_ro_entry_t& entry) {
    return entry.data.i64;
}

template <typename T>
std::vector<T> get(const camera_metadata_t* metadata, uint32_t tag) {
    camera_metadata_ro_entry_t entry;
    if (find_camera_metadata_ro_entry(metadata, tag, &entry) != 0) return {};
    const T* data = dataOf<T>(entry);
    return std::vector<T>(data, data + entry.count);
}

template <typename T>
int set(camera_metadata_t* metadata, uint32_t tag, const std::vector<T>& values) {
    camera_metadata_entry_t entry;
    if (find_camera_metadata_entry(metadata, tag, &entry) == 0) {
        return update_camera_metadata_entry(metadata, entry.index, values.data(), values.size(),
                                            nullptr);
    }
    return add_camera_metadata_entry(metadata, tag, values.data(), values.size());
}

// Whether the camera can stream at least 1080p at 60 FPS
bool supportsHighFps(const camera_metadata_t* metadata) {
    const auto durations =
            get<int64_t>(metadata, ANDROID_SCALER_AVAILABLE_MIN_FRAME_DURATIONS);
    // (format, width, height, duration)
    for (size_t i = 0; i + 3 < durations.size(); i += 4) {
        if (durations[i] == HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED &&
            durations[i + 1] >= kHighFpsMinWidth && durations[i + 2] >= kHighFpsMinHeight &&
            durations[i + 3] <= kHighFpsMaxFrameDurationNs) {
            return true;
        }
    }
    return false;
}

Metadata addHighFps(const camera_metadata_t* metadata) {
    auto ranges = get<int32_t>(metadata, ANDROID_CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES);
    auto sessionKeys = get<int32_t>(metadata, ANDROID_REQUEST_AVAILABLE_SESSION_KEYS);
    auto keys = get<int32_t>(metadata, ANDROID_REQUEST_AVAILABLE_CHARACTERISTICS_KEYS);

    ranges.insert(ranges.end(), {kHighFps, kHighFps});
    if (std::find(sessionKeys.begin(), sessionKeys.end(), ANDROID_CONTROL_AE_TARGET_FPS_RANGE) ==
        sessionKeys.end()) {
        sessionKeys.push_back(ANDROID_CONTROL_AE_TARGET_FPS_RANGE);
    }
    if (std::find(keys.begin(), keys.end(), ANDROID_REQUEST_AVAILABLE_SESSION_KEYS) ==
        keys.end()) {
        keys.push_back(ANDROID_REQUEST_AVAILABLE_SESSION_KEYS);
    }

    const size_t extraData = (ranges.size() + sessionKeys.size() + keys.size()) * sizeof(int32_t);
    Metadata copy(allocate_camera_metadata(get_camera_metadata_entry_count(metadata) + 3,
                                           get_camera_metadata_data_count(metadata) + extraData +
                                                   3 * sizeof(int64_t)));
    if (!copy || append_camera_metadata(copy.get(), metadata) != 0 ||
        set(copy.get(), ANDROID_CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES, ranges) != 0 ||
        set(copy.get(), ANDROID_REQUEST_AVAILABLE_SESSION_KEYS, sessionKeys) != 0 ||
        set(copy.get(), ANDROID_REQUEST_AVAILABLE_CHARACTERISTICS_KEYS, keys) != 0) {
        ALOGE("Failed to extend the camera characteristics");
        return nullptr;
    }
    sort_camera_metadata(copy.get());
    return copy;
}

// Hide the camera from apps, and its IR LED from the torch. The HAL lists its
// IR stream as RAW16 only, but Samsung's iris service gets it as Y8.
Metadata makeIrisCharacteristics(const camera_metadata_t* metadata) {
    const std::vector<uint8_t> capabilities = {
            ANDROID_REQUEST_AVAILABLE_CAPABILITIES_SECURE_IMAGE_DATA};
    const std::vector<uint8_t> noFlash = {ANDROID_FLASH_INFO_AVAILABLE_FALSE};
    auto configs = get<int32_t>(metadata, ANDROID_SCALER_AVAILABLE_STREAM_CONFIGURATIONS);
    auto durations = get<int64_t>(metadata, ANDROID_SCALER_AVAILABLE_MIN_FRAME_DURATIONS);
    auto stalls = get<int64_t>(metadata, ANDROID_SCALER_AVAILABLE_STALL_DURATIONS);
    for (size_t i = 0; i + 3 < durations.size(); i += 4) {
        if (durations[i] == HAL_PIXEL_FORMAT_RAW16) {
            const int32_t width = durations[i + 1], height = durations[i + 2];
            configs.insert(configs.end(),
                           {HAL_PIXEL_FORMAT_Y8, width, height,
                            ANDROID_SCALER_AVAILABLE_STREAM_CONFIGURATIONS_OUTPUT});
            durations.insert(durations.end(), {HAL_PIXEL_FORMAT_Y8, width, height,
                                               durations[i + 3]});
            stalls.insert(stalls.end(), {HAL_PIXEL_FORMAT_Y8, width, height, 0});
            break;
        }
    }

    const size_t extraData = configs.size() * sizeof(int32_t) +
                             (durations.size() + stalls.size()) * sizeof(int64_t) + 16;
    Metadata copy(allocate_camera_metadata(get_camera_metadata_entry_count(metadata) + 5,
                                           get_camera_metadata_data_count(metadata) + extraData));
    if (!copy || append_camera_metadata(copy.get(), metadata) != 0 ||
        set(copy.get(), ANDROID_REQUEST_AVAILABLE_CAPABILITIES, capabilities) != 0 ||
        set(copy.get(), ANDROID_FLASH_INFO_AVAILABLE, noFlash) != 0 ||
        set(copy.get(), ANDROID_SCALER_AVAILABLE_STREAM_CONFIGURATIONS, configs) != 0 ||
        set(copy.get(), ANDROID_SCALER_AVAILABLE_MIN_FRAME_DURATIONS, durations) != 0 ||
        set(copy.get(), ANDROID_SCALER_AVAILABLE_STALL_DURATIONS, stalls) != 0) {
        ALOGE("Failed to make the iris camera characteristics");
        return nullptr;
    }
    sort_camera_metadata(copy.get());
    return copy;
}

// Called with gLock held
void setHighFpsPowerMode(bool enabled) {
    if (!gPower) {
        const std::string name = std::string(IPower::descriptor) + "/default";
        gPower = IPower::fromBinder(ndk::SpAIBinder(AServiceManager_checkService(name.c_str())));
        if (!gPower) {
            ALOGE("No power HAL for the 60 FPS mode");
            return;
        }
    }
    const auto status = gPower->setMode(kHighFpsPowerMode, enabled);
    if (!status.isOk()) {
        ALOGE("Failed to %s the 60 FPS power mode: %s", enabled ? "set" : "clear",
              status.getDescription().c_str());
        gPower.reset();
    }
}

void setHighFps(const camera3_device* device, bool highFps) {
    std::lock_guard<std::mutex> lock(gLock);
    const bool wasActive = !gHighFpsDevices.empty();
    if (highFps) {
        gHighFpsDevices.insert(device);
    } else {
        gHighFpsDevices.erase(device);
    }
    const bool active = !gHighFpsDevices.empty();
    if (active != wasActive) setHighFpsPowerMode(active);
}

int configureStreams(const camera3_device* device, camera3_stream_configuration_t* config) {
    const auto setParameters = reinterpret_cast<SetParameters>(gVendorOps->reserved[0]);

    bool iris;
    {
        std::lock_guard<std::mutex> lock(gLock);
        iris = gIrisDevices.count(device) != 0;
    }
    if (iris) {
        if (!setParameters) return -ENODEV;
        ALOGI("Configuring streams for iris");
        setParameters(device, kIrisParameters);
        for (uint32_t i = 0; config && i < config->num_streams; i++) {
            if (config->streams[i]->stream_type == CAMERA3_STREAM_OUTPUT) {
                config->streams[i]->reserved[0] = reinterpret_cast<void*>(kIrisStreamOption);
            }
        }
    } else if (setParameters) {
        bool highFps = false;
        if (config && config->session_parameters &&
            config->operation_mode == CAMERA3_STREAM_CONFIGURATION_NORMAL_MODE) {
            const auto range = get<int32_t>(config->session_parameters,
                                            ANDROID_CONTROL_AE_TARGET_FPS_RANGE);
            highFps = range.size() == 2 && range[1] >= kHighFps;
        }
        ALOGI("Configuring streams for %s FPS", highFps ? "60" : "up to 30");
        // The parameters stay set, so always pass them
        setParameters(device, highFps ? kHighFpsParameters : kDefaultParameters);
        setHighFps(device, highFps);
    }

    return gVendorOps->configure_streams(device, config);
}

int closeDevice(hw_device_t* device) {
    setHighFps(reinterpret_cast<camera3_device*>(device), false);
    return gVendorClose(device);
}

bool loadVendorModule();

// The telephoto camera gets the first free ID, and the iris camera the next one
int getTelephotoId() {
    static const int id = gVendorModule->get_number_of_cameras();
    return id;
}

int getIrisId() {
    return getTelephotoId() + 1;
}

int toVendorId(int id) {
    if (id == getTelephotoId()) return kVendorTelephotoId;
    if (id == getIrisId()) return kVendorIrisId;
    return id;
}

std::string toVendorId(const char* id) {
    return std::to_string(toVendorId(atoi(id)));
}

// The ID of a HAL camera for the framework, or -1 for one it doesn't see
int fromVendorId(int id) {
    if (id == kVendorTelephotoId) return getTelephotoId();
    if (id == kVendorIrisId) return getIrisId();
    return id < getTelephotoId() ? id : -1;
}

int openDevice(const hw_module_t*, const char* id, hw_device_t** device) {
    if (!loadVendorModule()) return -ENODEV;

    const int ret = gVendorModule->common.methods->open(&gVendorModule->common,
                                                        toVendorId(id).c_str(), device);
    if (ret != 0 || !*device) return ret;

    auto* camera = reinterpret_cast<camera3_device_t*>(*device);
    std::lock_guard<std::mutex> lock(gLock);
    // The HAL may reuse the memory of a closed device
    if (toVendorId(atoi(id)) == kVendorIrisId) {
        gIrisDevices.insert(camera);
    } else {
        gIrisDevices.erase(camera);
    }
    if (camera->common.close != closeDevice) {
        gVendorClose = camera->common.close;
        camera->common.close = closeDevice;
    }
    if (camera->ops != &gOps) {
        // The HAL has a single table for all of its devices
        gVendorOps = camera->ops;
        gOps = *gVendorOps;
        gOps.configure_streams = configureStreams;
        camera->ops = &gOps;
    }
    return 0;
}

int getNumberOfCameras() {
    return loadVendorModule() ? getIrisId() + 1 : 0;
}

int getCameraInfo(int id, camera_info* info) {
    if (!loadVendorModule()) return -ENODEV;

    const int ret = gVendorModule->get_camera_info(toVendorId(id), info);
    if (ret != 0 || !info->static_camera_characteristics) return ret;

    std::lock_guard<std::mutex> lock(gLock);
    auto it = gCharacteristics.find(id);
    if (it == gCharacteristics.end()) {
        Metadata metadata;
        if (id == getIrisId()) {
            metadata = makeIrisCharacteristics(info->static_camera_characteristics);
            if (!metadata) return -ENOMEM;
        } else if (supportsHighFps(info->static_camera_characteristics)) {
            metadata = addHighFps(info->static_camera_characteristics);
        }
        it = gCharacteristics.emplace(id, std::move(metadata)).first;
    }
    if (it->second) info->static_camera_characteristics = it->second.get();

    auto conflicting = gConflictingDevices.find(id);
    if (conflicting == gConflictingDevices.end()) {
        ConflictingDevices devices;
        for (size_t i = 0; i < info->conflicting_devices_length; i++) {
            const int frameworkId = fromVendorId(atoi(info->conflicting_devices[i]));
            if (frameworkId >= 0 && frameworkId != id) {
                devices.ids.push_back(std::to_string(frameworkId));
            }
        }
        for (auto& device : devices.ids) devices.ptrs.push_back(device.data());
        conflicting = gConflictingDevices.emplace(id, std::move(devices)).first;
    }
    info->conflicting_devices = conflicting->second.ptrs.data();
    info->conflicting_devices_length = conflicting->second.ptrs.size();
    if (id == getIrisId()) info->resource_cost = kIrisResourceCost;

    // Session parameters need at least the 3.4 HIDL interface
    if (info->device_version < CAMERA_DEVICE_API_VERSION_3_5) {
        info->device_version = CAMERA_DEVICE_API_VERSION_3_5;
    }
    return 0;
}

// The HAL reports its cameras under its own IDs
void cameraDeviceStatusChange(const camera_module_callbacks_t*, int id, int status) {
    const int frameworkId = fromVendorId(id);
    if (frameworkId >= 0) {
        gFrameworkCallbacks->camera_device_status_change(gFrameworkCallbacks, frameworkId, status);
    }
}

void torchModeStatusChange(const camera_module_callbacks_t*, const char* id, int status) {
    const int frameworkId = fromVendorId(atoi(id));
    if (frameworkId >= 0 && frameworkId != getIrisId()) {
        gFrameworkCallbacks->torch_mode_status_change(
                gFrameworkCallbacks, std::to_string(frameworkId).c_str(), status);
    }
}

int setCallbacks(const camera_module_callbacks_t* callbacks) {
    static const camera_module_callbacks_t kCallbacks = {
            .camera_device_status_change = cameraDeviceStatusChange,
            .torch_mode_status_change = torchModeStatusChange,
    };

    if (!loadVendorModule()) return -ENODEV;
    gFrameworkCallbacks = callbacks;
    return gVendorModule->set_callbacks(&kCallbacks);
}

void getVendorTagOps(vendor_tag_ops_t* ops) {
    if (loadVendorModule()) gVendorModule->get_vendor_tag_ops(ops);
}

int openLegacy(const hw_module_t*, const char*, uint32_t, hw_device_t**) {
    return -ENOSYS;
}

int setTorchMode(const char* id, bool enabled) {
    if (!loadVendorModule()) return -ENODEV;
    if (toVendorId(atoi(id)) == kVendorIrisId) return -ENOSYS;

    const auto setTorchModeWithStrength =
            reinterpret_cast<SetTorchModeWithStrength>(gVendorModule->set_torch_mode);
    return setTorchModeWithStrength(toVendorId(id).c_str(), enabled, kTorchStrength);
}

int init() {
    if (!loadVendorModule()) return -ENODEV;
    {
        // A previous instance of the provider may have died with the mode set
        std::lock_guard<std::mutex> lock(gLock);
        setHighFpsPowerMode(false);
    }
    return gVendorModule->init ? gVendorModule->init() : 0;
}

hw_module_methods_t gMethods = {
        .open = openDevice,
};

}  // namespace

camera_module_t HAL_MODULE_INFO_SYM = {
        .common =
                {
                        .tag = HARDWARE_MODULE_TAG,
                        .module_api_version = CAMERA_MODULE_API_VERSION_2_5,
                        .hal_api_version = HARDWARE_HAL_API_VERSION,
                        .id = CAMERA_HARDWARE_MODULE_ID,
                        .name = "lykanlte camera wrapper",
                        .author = "The LineageOS Project",
                        .methods = &gMethods,
                        .dso = nullptr,
                        .reserved = {},
                },
        .get_number_of_cameras = getNumberOfCameras,
        .get_camera_info = getCameraInfo,
        .set_callbacks = setCallbacks,
        .get_vendor_tag_ops = getVendorTagOps,
        .open_legacy = openLegacy,
        .set_torch_mode = setTorchMode,
        .init = init,
        .get_physical_camera_info = nullptr,
        .is_stream_combination_supported = nullptr,
        .notify_device_state_change = nullptr,
        .reserved = {},
};

namespace {

bool loadVendorModule() {
    static const bool loaded = [] {
        void* handle = dlopen(kVendorHal, RTLD_NOW);
        if (!handle) {
            ALOGE("Failed to load %s: %s", kVendorHal, dlerror());
            return false;
        }
        gVendorModule = static_cast<const camera_module_t*>(
                dlsym(handle, HAL_MODULE_INFO_SYM_AS_STR));
        if (!gVendorModule) {
            ALOGE("No HAL module in %s", kVendorHal);
            return false;
        }
        // Samsung's own module functions
        std::copy(std::begin(gVendorModule->reserved), std::end(gVendorModule->reserved),
                  std::begin(HAL_MODULE_INFO_SYM.reserved));
        return true;
    }();
    return loaded;
}

}  // namespace

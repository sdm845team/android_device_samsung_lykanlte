/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The QTI sound trigger HAL implements device API 1.0, while the soundtrigger@2.3 service
 * only accepts 1.3. Report 1.3 and translate the 1.3 entry points to the 1.0 ones.
 */

#define LOG_TAG "SoundTriggerHalWrapper"

#include <dlfcn.h>
#include <errno.h>
#include <hardware/hardware.h>
#include <hardware/sound_trigger.h>
#include <log/log.h>
#include <stdlib.h>
#include <string.h>

namespace {

// The audio HAL loads the same library by this path, both must share one instance.
constexpr char kVendorHal[] = "/vendor/lib/hw/sound_trigger.primary.sdm845.so";

struct WrapperDevice {
    sound_trigger_hw_device device;
    sound_trigger_hw_device* vendor;
    sound_trigger_properties_extended_1_3 properties;
};

const hw_module_t* gVendorModule;

sound_trigger_hw_device* vendorOf(const sound_trigger_hw_device* dev) {
    return reinterpret_cast<const WrapperDevice*>(dev)->vendor;
}

int getProperties(const sound_trigger_hw_device* dev, sound_trigger_properties* properties) {
    auto* vendor = vendorOf(dev);
    return vendor->get_properties(vendor, properties);
}

int loadSoundModel(const sound_trigger_hw_device* dev, sound_trigger_sound_model* soundModel,
                   sound_model_callback_t callback, void* cookie, sound_model_handle_t* handle) {
    auto* vendor = vendorOf(dev);
    return vendor->load_sound_model(vendor, soundModel, callback, cookie, handle);
}

int unloadSoundModel(const sound_trigger_hw_device* dev, sound_model_handle_t handle) {
    auto* vendor = vendorOf(dev);
    return vendor->unload_sound_model(vendor, handle);
}

int startRecognition(const sound_trigger_hw_device* dev, sound_model_handle_t handle,
                     const sound_trigger_recognition_config* config,
                     recognition_callback_t callback, void* cookie) {
    auto* vendor = vendorOf(dev);
    return vendor->start_recognition(vendor, handle, config, callback, cookie);
}

int stopRecognition(const sound_trigger_hw_device* dev, sound_model_handle_t handle) {
    auto* vendor = vendorOf(dev);
    return vendor->stop_recognition(vendor, handle);
}

int stopAllRecognitions(const sound_trigger_hw_device* dev) {
    auto* vendor = vendorOf(dev);
    if (vendor->common.version < SOUND_TRIGGER_DEVICE_API_VERSION_1_1) {
        return -ENOSYS;
    }
    return vendor->stop_all_recognitions(vendor);
}

int getModelState(const sound_trigger_hw_device* dev, sound_model_handle_t handle) {
    auto* vendor = vendorOf(dev);
    if (vendor->common.version < SOUND_TRIGGER_DEVICE_API_VERSION_1_2) {
        return -ENOSYS;
    }
    return vendor->get_model_state(vendor, handle);
}

int setParameter(const sound_trigger_hw_device* /* dev */, sound_model_handle_t /* handle */,
                 sound_trigger_model_parameter_t /* param */, int32_t /* value */) {
    return -ENOSYS;
}

int getParameter(const sound_trigger_hw_device* /* dev */, sound_model_handle_t /* handle */,
                 sound_trigger_model_parameter_t /* param */, int32_t* /* value */) {
    return -ENOSYS;
}

int queryParameter(const sound_trigger_hw_device* /* dev */, sound_model_handle_t /* handle */,
                   sound_trigger_model_parameter_t /* param */,
                   sound_trigger_model_parameter_range_t* range) {
    range->is_supported = false;
    return 0;
}

const sound_trigger_properties_header* getPropertiesExtended(const sound_trigger_hw_device* dev) {
    auto* wrapper = reinterpret_cast<WrapperDevice*>(const_cast<sound_trigger_hw_device*>(dev));
    if (const int ret = wrapper->vendor->get_properties(wrapper->vendor,
                                                        &wrapper->properties.base);
        ret) {
        ALOGE("Failed to get properties: %d", ret);
    }
    return &wrapper->properties.header;
}

int startRecognitionExtended(const sound_trigger_hw_device* dev, sound_model_handle_t handle,
                             const sound_trigger_recognition_config_header* header,
                             recognition_callback_t callback, void* cookie) {
    if (header->version < SOUND_TRIGGER_DEVICE_API_VERSION_1_3) {
        return -EINVAL;
    }
    const auto* extended = reinterpret_cast<const sound_trigger_recognition_config_extended_1_3*>(
            header);
    const sound_trigger_recognition_config& base = extended->base;

    // The data offset is counted from the header, the vendor HAL expects it after the base.
    auto* config = static_cast<sound_trigger_recognition_config*>(
            malloc(sizeof(base) + base.data_size));
    if (!config) {
        return -ENOMEM;
    }
    *config = base;
    config->data_offset = sizeof(base);
    memcpy(reinterpret_cast<uint8_t*>(config) + config->data_offset,
           reinterpret_cast<const uint8_t*>(header) + base.data_offset, base.data_size);

    const int ret = startRecognition(dev, handle, config, callback, cookie);
    free(config);
    return ret;
}

int close(hw_device_t* device) {
    auto* wrapper = reinterpret_cast<WrapperDevice*>(device);
    const int ret = wrapper->vendor->common.close(&wrapper->vendor->common);
    delete wrapper;
    return ret;
}

int open(const hw_module_t* module, const char* name, hw_device_t** device) {
    if (!gVendorModule) {
        void* handle = dlopen(kVendorHal, RTLD_NOW);
        if (!handle) {
            ALOGE("Failed to load %s: %s", kVendorHal, dlerror());
            return -EINVAL;
        }
        gVendorModule = static_cast<const hw_module_t*>(dlsym(handle, HAL_MODULE_INFO_SYM_AS_STR));
        if (!gVendorModule) {
            ALOGE("No HAL module in %s", kVendorHal);
            return -EINVAL;
        }
    }

    hw_device_t* vendorDevice;
    if (const int ret = gVendorModule->methods->open(gVendorModule, name, &vendorDevice); ret) {
        return ret;
    }

    auto* wrapper = new WrapperDevice{};
    wrapper->vendor = reinterpret_cast<sound_trigger_hw_device*>(vendorDevice);
    wrapper->properties.header = {
            .version = SOUND_TRIGGER_DEVICE_API_VERSION_1_3,
            .size = sizeof(wrapper->properties),
    };

    sound_trigger_hw_device& dev = wrapper->device;
    dev.common = {
            .tag = HARDWARE_DEVICE_TAG,
            .version = SOUND_TRIGGER_DEVICE_API_VERSION_1_3,
            .module = const_cast<hw_module_t*>(module),
            .close = close,
    };
    dev.get_properties = getProperties;
    dev.load_sound_model = loadSoundModel;
    dev.unload_sound_model = unloadSoundModel;
    dev.start_recognition = startRecognition;
    dev.stop_recognition = stopRecognition;
    dev.stop_all_recognitions = stopAllRecognitions;
    dev.get_model_state = getModelState;
    dev.set_parameter = setParameter;
    dev.get_parameter = getParameter;
    dev.query_parameter = queryParameter;
    dev.get_properties_extended = getPropertiesExtended;
    dev.start_recognition_extended = startRecognitionExtended;

    *device = &dev.common;
    return 0;
}

hw_module_methods_t gMethods = {
        .open = open,
};

}  // namespace

extern "C" __attribute__((visibility("default"))) sound_trigger_module HAL_MODULE_INFO_SYM = {
        .common =
                {
                        .tag = HARDWARE_MODULE_TAG,
                        .module_api_version = SOUND_TRIGGER_MODULE_API_VERSION_1_0,
                        .hal_api_version = HARDWARE_HAL_API_VERSION,
                        .id = SOUND_TRIGGER_HARDWARE_MODULE_ID,
                        .name = "QTI sound trigger HAL wrapper",
                        .author = "The LineageOS Project",
                        .methods = &gMethods,
                        .dso = nullptr,
                        .reserved = {},
                },
};

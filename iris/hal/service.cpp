/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#include <android-base/logging.h>
#include <android/binder_manager.h>
#include <android/binder_process.h>

#include "Face.h"
#include "PreviewService.h"

using aidl::android::hardware::biometrics::face::Face;

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);
    auto preview = ndk::SharedRefBase::make<iris::PreviewService>();
    auto face = ndk::SharedRefBase::make<Face>(preview);

    const std::string faceInstance = std::string(Face::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(face->asBinder().get(), faceInstance.c_str()), STATUS_OK);
    const std::string previewInstance = std::string(iris::PreviewService::descriptor) + "/default";
    CHECK_EQ(AServiceManager_addService(preview->asBinder().get(), previewInstance.c_str()),
             STATUS_OK);

    ABinderProcess_joinThreadPool();
    return EXIT_FAILURE;
}

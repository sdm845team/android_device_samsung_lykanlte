/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "IrisPreviewService"

#include "PreviewService.h"

#include <android-base/logging.h>

namespace iris {

PreviewService::PreviewService()
    : mDeathRecipient(AIBinder_DeathRecipient_new(&PreviewService::onCallbackDied)) {}

ndk::ScopedAStatus PreviewService::setCallback(
        const std::shared_ptr<IIrisPreviewCallback>& callback) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mCallback) {
        AIBinder_unlinkToDeath(mCallback->asBinder().get(), mDeathRecipient.get(), this);
    }
    mCallback = callback;
    if (mCallback) {
        AIBinder_linkToDeath(mCallback->asBinder().get(), mDeathRecipient.get(), this);
    } else {
        mSurface.reset();
    }
    return ndk::ScopedAStatus::ok();
}

ndk::ScopedAStatus PreviewService::setSurface(const std::optional<Surface>& surface) {
    std::lock_guard<std::mutex> lock(mLock);
    mSurface = surface && surface->get() ? std::make_shared<Surface>(surface->get()) : nullptr;
    return ndk::ScopedAStatus::ok();
}

void PreviewService::authenticationStarted() {
    std::lock_guard<std::mutex> lock(mLock);
    mSurface.reset();
    if (mCallback) mCallback->onAuthenticationStarted();
}

void PreviewService::authenticationStopped() {
    std::lock_guard<std::mutex> lock(mLock);
    mSurface.reset();
    if (mCallback) mCallback->onAuthenticationStopped();
}

void PreviewService::hint(PreviewHint hint) {
    std::lock_guard<std::mutex> lock(mLock);
    if (mCallback) mCallback->onHint(hint);
}

std::shared_ptr<PreviewService::Surface> PreviewService::surface() {
    std::lock_guard<std::mutex> lock(mLock);
    return mSurface;
}

void PreviewService::onCallbackDied(void* cookie) {
    auto* self = static_cast<PreviewService*>(cookie);
    LOG(INFO) << "Preview client died";
    std::lock_guard<std::mutex> lock(self->mLock);
    self->mCallback.reset();
    self->mSurface.reset();
}

}  // namespace iris

/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#define LOG_TAG "IrisPreview"

#include "Preview.h"

#include <android-base/logging.h>
#include <android/hardware_buffer.h>

#include <algorithm>
#include <vector>

namespace iris {

Preview::Preview(ANativeWindow* window) {
    setWindow(window);
}

Preview::~Preview() {
    setWindow(nullptr);
}

void Preview::setWindow(ANativeWindow* window) {
    if (window == mWindow) return;
    if (mWindow) ANativeWindow_release(mWindow);
    mWindow = window;
    if (!mWindow) return;
    ANativeWindow_acquire(mWindow);
    if (int ret = ANativeWindow_setBuffersGeometry(mWindow, 0, 0,
                                                   AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM);
        ret != 0) {
        LOG(ERROR) << "Preview format: " << ret;
    }
}

void Preview::post(const uint8_t* pixels, int stride, int width, int height) {
    if (!mWindow) return;
    ANativeWindow_Buffer buffer;
    if (ANativeWindow_lock(mWindow, &buffer, nullptr) != 0) return;

    // Nearest neighbour, at one scale: the whole image centred with black bars, or a band
    // around the focus row over the full width of a window wider than the image
    Area area = {0, height, width, std::min(buffer.width, buffer.height * width / height), 0};
    area.height = area.width * height / width;
    if (mFocusRow && buffer.width * height > buffer.height * width) {
        area.srcRows = buffer.height * width / buffer.width;
        area.srcTop = std::clamp(*mFocusRow - area.srcRows / 2, 0, height - area.srcRows);
        area.width = buffer.width;
        area.height = buffer.height;
    }
    const int left = (buffer.width - area.width) / 2;
    const int top = (buffer.height - area.height) / 2;
    auto* out = static_cast<uint32_t*>(buffer.bits);
    for (int y = 0; y < buffer.height; y++) {
        std::fill_n(out + y * buffer.stride, buffer.width, 0xff000000);
    }
    std::vector<int> columns(area.width);
    for (int x = 0; x < area.width; x++) {
        columns[x] = (area.width - 1 - x) * width / area.width;
    }
    for (int y = 0; y < area.height; y++) {
        const uint8_t* row = pixels + (area.srcTop + y * area.srcRows / area.height) * stride;
        uint32_t* line = out + (top + y) * buffer.stride + left;
        for (int x = 0; x < area.width; x++) {
            const uint32_t v = row[columns[x]];
            line[x] = 0xff000000 | v << 16 | v << 8 | v;
        }
    }
    for (const auto* markers : {&mGuides, &mMarkers}) {
        drawMarkers(*markers, out + top * buffer.stride + left, buffer.stride, area);
    }
    ANativeWindow_unlockAndPost(mWindow);
}

void Preview::drawMarkers(const std::vector<Marker>& markers, uint32_t* out, int stride,
                          const Area& area) const {
    constexpr int kThickness = 4;
    for (const auto& marker : markers) {
        const int cx = area.width - 1 - marker.x * area.width / area.srcWidth;
        const int cy = (marker.y - area.srcTop) * area.height / area.srcRows;
        const int r = std::max(marker.radius * area.width / area.srcWidth, 2 * kThickness);
        const int outer = (r + kThickness) * (r + kThickness);
        const int inner = r * r;
        for (int y = std::max(cy - r - kThickness, 0);
             y <= std::min(cy + r + kThickness, area.height - 1); y++) {
            for (int x = std::max(cx - r - kThickness, 0);
                 x <= std::min(cx + r + kThickness, area.width - 1); x++) {
                const int d = (x - cx) * (x - cx) + (y - cy) * (y - cy);
                if (d >= inner && d <= outer) out[y * stride + x] = marker.color;
            }
        }
    }
}

}  // namespace iris

/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <android/native_window.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace iris {

// Shows the IR frames in a preview surface: the one the framework passes with an
// enrollment, or the window of the preview app while authenticating
class Preview {
  public:
    explicit Preview(ANativeWindow* window);
    ~Preview();

    Preview(const Preview&) = delete;
    Preview& operator=(const Preview&) = delete;

    // A ring around a point of the image passed to post(), in its pixels
    struct Marker {
        int x;
        int y;
        int radius;
        uint32_t color;  // ABGR
    };

    static constexpr uint32_t kGreen = 0xff00ff00;
    static constexpr uint32_t kWhite = 0xffffffff;

    // Draws into another window from the next frame on; null stops drawing
    void setWindow(ANativeWindow* window);

    // Rings drawn over the next frames: guides, and the eyes the TA found
    void setGuides(std::vector<Marker> guides) { mGuides = std::move(guides); }
    void setMarkers(std::vector<Marker> markers) { mMarkers = std::move(markers); }

    // In windows wider than the image, shows the rows around this one at full width
    void setFocusRow(int row) { mFocusRow = row; }

    // Draws a grey image, mirrored and fitted to the surface
    void post(const uint8_t* pixels, int stride, int width, int height);

  private:
    // The rows of the image shown, and the size they are drawn at
    struct Area {
        int srcTop;
        int srcRows;
        int srcWidth;
        int width;
        int height;
    };

    void drawMarkers(const std::vector<Marker>& markers, uint32_t* out, int stride,
                     const Area& area) const;

    ANativeWindow* mWindow = nullptr;
    std::vector<Marker> mGuides;
    std::vector<Marker> mMarkers;
    std::optional<int> mFocusRow;
};

}  // namespace iris

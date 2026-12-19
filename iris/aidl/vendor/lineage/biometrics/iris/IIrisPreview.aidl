/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.biometrics.iris;

import android.view.Surface;
import vendor.lineage.biometrics.iris.IIrisPreviewCallback;

/**
 * The IR camera preview of iris authentications, for a window that shows it.
 */
@VintfStability
interface IIrisPreview {
    /**
     * Sets the callback told about authentications, replacing the current one.
     * Null removes it.
     */
    void setCallback(in @nullable IIrisPreviewCallback callback);

    /**
     * Sets the surface the frames of the current authentication are drawn into.
     * Null stops drawing.
     */
    void setSurface(in @nullable Surface surface);
}

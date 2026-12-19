/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.biometrics.iris;

import vendor.lineage.biometrics.iris.PreviewHint;

@VintfStability
oneway interface IIrisPreviewCallback {
    /**
     * An authentication started: a surface set now gets its frames.
     */
    void onAuthenticationStarted();

    /**
     * The authentication ended. The surface was dropped.
     */
    void onAuthenticationStopped();

    /**
     * What the user should do now, until the next hint.
     */
    void onHint(PreviewHint hint);
}

/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package vendor.lineage.biometrics.iris;

/**
 * What the user should do for the sensor to see their eyes well.
 */
@VintfStability
@Backing(type="int")
enum PreviewHint {
    /** Nothing: the eyes are where they should be. */
    NONE,
    /** No eyes in the frame. */
    NO_EYES,
    MOVE_CLOSER,
    MOVE_FARTHER,
    /** The eyes are too high in the frame. */
    MOVE_PHONE_UP,
    MOVE_PHONE_DOWN,
    /** Towards the user's left. */
    MOVE_PHONE_LEFT,
    MOVE_PHONE_RIGHT,
    OPEN_EYES_WIDER,
    HOLD_STILL,
    CHANGE_POSITION,
    TOO_BRIGHT,
}

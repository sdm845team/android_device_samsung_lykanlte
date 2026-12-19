/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.keypad

enum class KeyActionType(val id: String, val hasValue: Boolean) {
    DISABLED("disabled", false),
    KEY("key", true),
    APP("app", true);

    companion object {
        fun fromId(id: String?): KeyActionType? = entries.find { it.id == id }
    }
}

/** What a key does instead of its own function. [value] is a KEYCODE_* name or a package name. */
data class KeyAction(val type: KeyActionType, val value: String = "")

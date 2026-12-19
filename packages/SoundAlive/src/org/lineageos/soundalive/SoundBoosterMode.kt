/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.soundalive

/** SoundBooster processing modes of lib_SoundBooster_ver950, [value] is null when off. */
enum class SoundBoosterMode(val id: String, val value: Int?) {
    OFF("off", null),
    LITE("lite", 0),
    MUSIC("music", 1),
    LEGACY("legacy", 2);

    companion object {
        val DEFAULT = MUSIC

        fun fromId(id: String?) = entries.find { it.id == id } ?: DEFAULT
    }
}

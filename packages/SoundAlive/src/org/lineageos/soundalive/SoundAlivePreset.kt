/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.soundalive

enum class SoundAlivePreset(val id: String, val eqPosition: Int?) {
    NORMAL("normal", 40),
    POP("pop", 42),
    CLASSIC("classic", 4),
    JAZZ("jazz", 56),
    ROCK("rock", 36),
    CUSTOM("custom", null);

    val preferenceKey = "soundalive_preset_$id"

    companion object {
        fun fromId(id: String?) = entries.find { it.id == id } ?: NORMAL
    }
}

/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.soundalive

import android.media.audiofx.AudioEffect
import android.util.Log
import java.util.UUID

/** Stock vendor SoundAlivePlus effect (libaudiosaplus_sec.so) on the output mix. */
class SoundAliveEffect private constructor(private val effect: AudioEffect) {

    var enabled: Boolean
        get() = effect.enabled
        set(value) {
            effect.enabled = value
        }

    /** Equalizer square position used by the presets, both coordinates in 0..8. */
    fun setEqPosition(row: Int, column: Int) =
        check("eq position", effect.setParameter(intArrayOf(PARAM_EQ_POSITION), intArrayOf(row, column)))

    fun setBandLevel(band: Int, level: Int) =
        check(
            "band $band",
            effect.setParameter(intArrayOf(PARAM_BAND_LEVEL, band), shortArrayOf(level.toShort())),
        )

    fun setStrength(type: Int, value: Int) =
        check(
            "strength $type",
            effect.setParameter(intArrayOf(PARAM_STRENGTH, type), shortArrayOf(value.toShort())),
        )

    fun release() = effect.release()

    private fun check(what: String, status: Int) {
        if (status != AudioEffect.SUCCESS) {
            Log.w(TAG, "Failed to set $what: $status")
        }
    }

    companion object {
        private const val TAG = "SoundAliveEffect"

        private val EFFECT_TYPE_SOUNDALIVE = UUID.fromString("c4da1d1f-7cdf-42e2-ba60-efc7eb3508a3")
        private val EFFECT_IMPL_SOUNDALIVE = UUID.fromString("cf65eb39-ce2f-48a8-a903-ceb818c06745")

        private const val PARAM_BAND_LEVEL = 2
        private const val PARAM_STRENGTH = 10
        private const val PARAM_EQ_POSITION = 11

        const val STRENGTH_BASS = 0
        const val STRENGTH_INSTRUMENT = 1
        const val STRENGTH_CLARITY = 2
        const val STRENGTH_CONCERT_HALL = 3
        const val STRENGTH_TUBE_AMP = 5

        const val BAND_COUNT = 9
        const val EQ_SQUARE_SIZE = 9

        fun create(): SoundAliveEffect? =
            try {
                SoundAliveEffect(AudioEffect(EFFECT_TYPE_SOUNDALIVE, EFFECT_IMPL_SOUNDALIVE, 0, 0))
            } catch (e: RuntimeException) {
                Log.e(TAG, "Failed to create SoundAlive effect", e)
                null
            }
    }
}

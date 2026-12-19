/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.soundalive

import android.media.audiofx.AudioEffect
import android.util.Log
import java.util.UUID

/** SoundBooster speaker effect (libsamsungSoundBoosterPlus) on the output mix. */
class SoundBoosterEffect private constructor(private val effect: AudioEffect) {

    var enabled: Boolean
        get() = effect.enabled
        set(value) {
            effect.enabled = value
        }

    fun setMode(mode: Int) {
        val status = effect.setParameter(PARAM_MODE, mode)
        if (status != AudioEffect.SUCCESS) {
            Log.w(TAG, "Failed to set mode $mode: $status")
        }
    }

    fun release() = effect.release()

    companion object {
        private const val TAG = "SoundBoosterEffect"

        private val EFFECT_TYPE_SOUNDBOOSTER = UUID.fromString("ee8aeac0-5d4b-11e5-a837-0800200c9a66")
        private val EFFECT_IMPL_SOUNDBOOSTER = UUID.fromString("50de45f0-5d4c-11e5-a837-0800200c9a66")

        private const val PARAM_MODE = 3

        fun create(): SoundBoosterEffect? =
            try {
                SoundBoosterEffect(AudioEffect(EFFECT_TYPE_SOUNDBOOSTER, EFFECT_IMPL_SOUNDBOOSTER, 0, 0))
            } catch (e: RuntimeException) {
                Log.e(TAG, "Failed to create SoundBooster effect", e)
                null
            }
    }
}

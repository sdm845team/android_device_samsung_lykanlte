/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.soundalive

import android.content.Context
import android.content.SharedPreferences
import android.media.AudioAttributes
import android.media.AudioDeviceAttributes
import android.media.AudioDeviceInfo
import android.media.AudioManager
import android.util.Log
import androidx.preference.PreferenceManager

/** Applies the stored settings to the effect and follows routing and audioserver restarts. */
class SoundAliveController(context: Context) {

    private val prefs = PreferenceManager.getDefaultSharedPreferences(context)
    private val audioManager = context.getSystemService(AudioManager::class.java)
    private val executor = context.mainExecutor

    private var effect: SoundAliveEffect? = null
    private var speakerOutput = false

    private val prefsListener =
        SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
            if (key?.startsWith(KEY_PREFIX) == true) {
                apply()
            }
        }

    var preset: SoundAlivePreset
        get() = SoundAlivePreset.fromId(prefs.getString(KEY_PRESET, null))
        set(value) = prefs.edit().putString(KEY_PRESET, value.id).apply()

    fun start() {
        prefs.registerOnSharedPreferenceChangeListener(prefsListener)
        audioManager.addOnDevicesForAttributesChangedListener(MEDIA_ATTRIBUTES, executor) {
            _,
            devices ->
            onMediaDevicesChanged(devices)
        }
        speakerOutput = isSpeaker(audioManager.getDevicesForAttributes(MEDIA_ATTRIBUTES))
        apply()
    }

    fun onAudioServerDown() {
        effect?.release()
        effect = null
    }

    fun onAudioServerUp() = apply()

    private fun onMediaDevicesChanged(devices: List<AudioDeviceAttributes>) {
        val speaker = isSpeaker(devices)
        if (speaker != speakerOutput) {
            speakerOutput = speaker
            apply()
        }
    }

    private fun apply() {
        if (!prefs.getBoolean(KEY_ENABLE, false)) {
            effect?.release()
            effect = null
            return
        }

        val fx = effect ?: SoundAliveEffect.create()?.also { effect = it } ?: return
        val eqPosition = preset.eqPosition
        if (eqPosition != null) {
            fx.setEqPosition(
                eqPosition / SoundAliveEffect.EQ_SQUARE_SIZE,
                eqPosition % SoundAliveEffect.EQ_SQUARE_SIZE,
            )
        } else {
            for (band in 0 until SoundAliveEffect.BAND_COUNT) {
                val level =
                    if (speakerOutput && band < SPEAKER_MUTED_BANDS) 0
                    else prefs.getInt(bandKey(band), 0)
                fx.setBandLevel(band, level)
            }
            fx.setStrength(SoundAliveEffect.STRENGTH_BASS, 0)
            fx.setStrength(SoundAliveEffect.STRENGTH_INSTRUMENT, 0)
            fx.setStrength(SoundAliveEffect.STRENGTH_CLARITY, 0)
        }

        val tubeAmp = prefs.getBoolean(KEY_TUBE_AMP, false) && !speakerOutput
        fx.setStrength(SoundAliveEffect.STRENGTH_TUBE_AMP, if (tubeAmp) 1 else 0)
        val concertHall = prefs.getBoolean(KEY_CONCERT_HALL, false)
        fx.setStrength(SoundAliveEffect.STRENGTH_CONCERT_HALL, if (concertHall) 1 else 0)

        fx.enabled = true
        Log.d(TAG, "Applied preset=$preset tube=$tubeAmp hall=$concertHall speaker=$speakerOutput")
    }

    companion object {
        private const val TAG = "SoundAliveController"

        private const val KEY_PREFIX = "soundalive_"

        const val KEY_ENABLE = "soundalive_enable"
        const val KEY_PRESET = "soundalive_preset"
        const val KEY_CUSTOM_EQ = "soundalive_custom_eq"
        const val KEY_TUBE_AMP = "soundalive_tube_amp"
        const val KEY_CONCERT_HALL = "soundalive_concert_hall"

        // The stock app does not apply the two lowest bands to the speaker.
        private const val SPEAKER_MUTED_BANDS = 2

        private val MEDIA_ATTRIBUTES =
            AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build()

        fun bandKey(band: Int) = "soundalive_band_$band"

        private fun isSpeaker(devices: List<AudioDeviceAttributes>) =
            devices.isNotEmpty() &&
                devices.all {
                    it.type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER ||
                        it.type == AudioDeviceInfo.TYPE_BUILTIN_SPEAKER_SAFE
                }
    }
}

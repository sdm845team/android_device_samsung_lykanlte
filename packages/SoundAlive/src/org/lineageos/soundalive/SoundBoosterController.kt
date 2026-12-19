/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.soundalive

import android.content.Context
import android.content.SharedPreferences
import android.media.AudioManager
import android.util.Log
import androidx.preference.PreferenceManager

/**
 * Keeps the SoundBooster effect in the selected mode. The effect itself only processes the
 * built-in speaker; calls and VoIP bypass it like on stock.
 */
class SoundBoosterController(context: Context) {

    private val prefs = PreferenceManager.getDefaultSharedPreferences(context)
    private val audioManager = context.getSystemService(AudioManager::class.java)
    private val executor = context.mainExecutor

    private var effect: SoundBoosterEffect? = null
    private var inCall = false

    private val prefsListener =
        SharedPreferences.OnSharedPreferenceChangeListener { _, key ->
            if (key == KEY_MODE) {
                apply()
            }
        }

    fun start() {
        prefs.registerOnSharedPreferenceChangeListener(prefsListener)
        audioManager.addOnModeChangedListener(executor) { mode -> onAudioModeChanged(mode) }
        inCall = isCallMode(audioManager.mode)
        apply()
    }

    fun onAudioServerDown() {
        effect?.release()
        effect = null
    }

    fun onAudioServerUp() = apply()

    private fun onAudioModeChanged(mode: Int) {
        val call = isCallMode(mode)
        if (call != inCall) {
            inCall = call
            apply()
        }
    }

    private fun apply() {
        val mode = SoundBoosterMode.fromId(prefs.getString(KEY_MODE, null))
        val value = mode.value
        if (value == null) {
            effect?.release()
            effect = null
            return
        }

        val fx = effect ?: SoundBoosterEffect.create()?.also { effect = it } ?: return
        fx.setMode(value)
        fx.enabled = !inCall
        Log.d(TAG, "Applied mode=$mode inCall=$inCall")
    }

    companion object {
        private const val TAG = "SoundBoosterController"

        const val KEY_MODE = "soundbooster_mode"

        private fun isCallMode(mode: Int) =
            mode == AudioManager.MODE_IN_CALL || mode == AudioManager.MODE_IN_COMMUNICATION
    }
}

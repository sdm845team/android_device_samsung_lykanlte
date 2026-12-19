/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.soundalive

import android.os.Bundle
import androidx.preference.Preference
import com.android.settingslib.widget.SelectorWithWidgetPreference
import com.android.settingslib.widget.SettingsBasePreferenceFragment

class SoundAliveFragment : SettingsBasePreferenceFragment() {

    private val controller
        get() = (requireActivity().application as SoundAliveApplication).controller

    private lateinit var customEq: Preference

    override fun onCreatePreferences(savedInstanceState: Bundle?, rootKey: String?) {
        setPreferencesFromResource(R.xml.soundalive_settings, rootKey)

        customEq = requireNotNull(findPreference(SoundAliveController.KEY_CUSTOM_EQ))
        for (preset in SoundAlivePreset.entries) {
            presetPreference(preset).setOnPreferenceClickListener {
                controller.preset = preset
                updatePresets()
                true
            }
        }
        updatePresets()
    }

    private fun presetPreference(preset: SoundAlivePreset): SelectorWithWidgetPreference =
        requireNotNull(findPreference(preset.preferenceKey))

    private fun updatePresets() {
        val current = controller.preset
        for (preset in SoundAlivePreset.entries) {
            presetPreference(preset).isChecked = preset == current
        }
        customEq.isVisible = current == SoundAlivePreset.CUSTOM
    }
}

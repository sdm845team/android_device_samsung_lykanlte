/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.keypad

import android.os.Bundle
import androidx.preference.Preference
import com.android.settingslib.widget.SettingsBasePreferenceFragment

/** The keypad keys of one profile with their actions. */
class KeyListFragment : SettingsBasePreferenceFragment() {

    private lateinit var store: KeyActionStore

    private val packageName: String?
        get() = arguments?.getString(KeypadActivity.ARG_PACKAGE)

    override fun onCreatePreferences(savedInstanceState: Bundle?, rootKey: String?) {
        val context = requireContext()
        store = KeyActionStore(context)

        val screen = preferenceManager.createPreferenceScreen(context)
        for (key in KeypadKey.entries) {
            screen.addPreference(
                Preference(context).apply {
                    this.key = key.name
                    title = key.name
                    fragment = KeyActionFragment::class.java.name
                    extras.putAll(requireArguments())
                    extras.putString(KeypadActivity.ARG_KEY, key.name)
                }
            )
        }
        preferenceScreen = screen
    }

    override fun onResume() {
        super.onResume()
        requireActivity().title = requireArguments().getCharSequence(KeypadActivity.ARG_TITLE)
        val actions = store.getActions(packageName)
        for (key in KeypadKey.entries) {
            findPreference<Preference>(key.name)?.summary =
                KeyActionFormatter.format(requireContext(), actions[key], packageName == null)
        }
    }
}

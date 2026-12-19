/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.keypad

import android.os.Bundle
import android.view.KeyEvent
import androidx.preference.ListPreference
import com.android.settingslib.widget.SettingsBasePreferenceFragment
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

/** The action of one key in one profile: its type and, for some types, a value. */
class KeyActionFragment : SettingsBasePreferenceFragment() {

    private val executor: ExecutorService = Executors.newSingleThreadExecutor()
    private lateinit var store: KeyActionStore
    private lateinit var typePreference: ListPreference
    private lateinit var valuePreference: ListPreference
    private var appEntries: Pair<Array<CharSequence>, Array<CharSequence>>? = null

    private val packageName: String?
        get() = arguments?.getString(KeypadActivity.ARG_PACKAGE)

    private val keypadKey: KeypadKey
        get() = KeypadKey.valueOf(requireNotNull(requireArguments().getString(KeypadActivity.ARG_KEY)))

    override fun onCreatePreferences(savedInstanceState: Bundle?, rootKey: String?) {
        val context = requireContext()
        store = KeyActionStore(context)

        typePreference = ListPreference(context).apply {
            key = KEY_TYPE
            title = getString(R.string.keypad_action_type_title)
            dialogTitle = title
            isPersistent = false
            entries = arrayOf(
                getString(
                    if (packageName == null) R.string.keypad_action_default_key
                    else R.string.keypad_action_default_app
                ),
                getString(R.string.keypad_action_disabled),
                getString(R.string.keypad_action_key),
                getString(R.string.keypad_action_app),
            )
            entryValues = arrayOf(
                TYPE_DEFAULT,
                KeyActionType.DISABLED.id,
                KeyActionType.KEY.id,
                KeyActionType.APP.id,
            )
            summaryProvider = ListPreference.SimpleSummaryProvider.getInstance()
            setOnPreferenceChangeListener { _, newValue ->
                onTypeChanged(KeyActionType.fromId(newValue as String))
                true
            }
        }
        valuePreference = ListPreference(context).apply {
            key = KEY_VALUE
            title = getString(R.string.keypad_action_value_title)
            dialogTitle = title
            isPersistent = false
            summaryProvider = ListPreference.SimpleSummaryProvider.getInstance()
            setOnPreferenceChangeListener { _, newValue ->
                val type = KeyActionType.fromId(typePreference.value)
                if (type != null) {
                    store.setAction(packageName, keypadKey, KeyAction(type, newValue as String))
                }
                true
            }
        }

        val screen = preferenceManager.createPreferenceScreen(context)
        screen.addPreference(typePreference)
        screen.addPreference(valuePreference)
        preferenceScreen = screen

        val appContext = context.applicationContext
        executor.execute {
            val apps = loadLaunchableApps(appContext)
            val entries: Array<CharSequence> = apps.map { it.label }.toTypedArray()
            val values: Array<CharSequence> = apps.map { it.packageName }.toTypedArray()
            appContext.mainExecutor.execute {
                if (isAdded) {
                    appEntries = entries to values
                    updateUi()
                }
            }
        }
        updateUi()
    }

    override fun onResume() {
        super.onResume()
        requireActivity().title = keypadKey.name
    }

    override fun onDestroy() {
        executor.shutdownNow()
        super.onDestroy()
    }

    private fun onTypeChanged(type: KeyActionType?) {
        val current = store.getAction(packageName, keypadKey)
        val action = when {
            type == null -> null
            // Keep the value when only the type is set again
            current?.type == type -> current
            else -> KeyAction(type)
        }
        store.setAction(packageName, keypadKey, action)
        updateUi()
    }

    private fun updateUi() {
        val action = store.getAction(packageName, keypadKey)
        typePreference.value = action?.type?.id ?: TYPE_DEFAULT

        val type = action?.type
        valuePreference.isVisible = type?.hasValue == true
        when (type) {
            KeyActionType.KEY -> {
                valuePreference.entries = KEY_CODES
                valuePreference.entryValues = KEY_CODES
                valuePreference.isEnabled = true
            }
            KeyActionType.APP -> {
                val apps = appEntries
                valuePreference.entries = apps?.first ?: emptyArray()
                valuePreference.entryValues = apps?.second ?: emptyArray()
                // Not clickable until the app list has loaded
                valuePreference.isEnabled = apps != null
            }
            KeyActionType.DISABLED, null -> {}
        }
        valuePreference.value = action?.value?.takeIf { it.isNotEmpty() }
    }

    companion object {
        private const val KEY_TYPE = "type"
        private const val KEY_VALUE = "value"
        private const val TYPE_DEFAULT = "default"

        private val KEY_CODES: Array<CharSequence> =
            (1..KeyEvent.getMaxKeyCode()).map { KeyEvent.keyCodeToString(it) }.toTypedArray()
    }
}

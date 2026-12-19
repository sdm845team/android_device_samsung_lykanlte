/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.keypad

import android.os.Bundle
import androidx.preference.Preference
import androidx.preference.PreferenceCategory
import com.android.settingslib.widget.SettingsBasePreferenceFragment
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors

/** The default profile, then every launchable app. */
class AppListFragment : SettingsBasePreferenceFragment() {

    private val executor: ExecutorService = Executors.newSingleThreadExecutor()
    private lateinit var store: KeyActionStore
    private lateinit var appsCategory: PreferenceCategory
    private var apps = emptyList<LaunchableApp>()

    override fun onCreatePreferences(savedInstanceState: Bundle?, rootKey: String?) {
        val context = requireContext()
        store = KeyActionStore(context)

        val screen = preferenceManager.createPreferenceScreen(context)
        screen.addPreference(
            Preference(context).apply {
                key = KEY_DEFAULT
                title = getString(R.string.keypad_default_profile_title)
                summary = getString(R.string.keypad_default_profile_summary)
                fragment = KeyListFragment::class.java.name
                extras.putCharSequence(KeypadActivity.ARG_TITLE, title)
            }
        )
        appsCategory = PreferenceCategory(context).apply {
            key = KEY_APPS
            title = getString(R.string.keypad_apps_title)
        }
        screen.addPreference(appsCategory)
        preferenceScreen = screen

        val appContext = context.applicationContext
        executor.execute {
            val loaded = loadLaunchableApps(appContext)
            appContext.mainExecutor.execute {
                if (isAdded) {
                    apps = loaded
                    updateApps()
                }
            }
        }
    }

    override fun onResume() {
        super.onResume()
        requireActivity().title = getString(R.string.keypad_title)
        // Refresh the override counts when coming back from an app
        updateApps()
    }

    override fun onDestroy() {
        executor.shutdownNow()
        super.onDestroy()
    }

    private fun updateApps() {
        val context = requireContext()
        val counts = store.getOverrideCounts()
        appsCategory.removeAll()
        for (app in apps) {
            appsCategory.addPreference(
                Preference(context).apply {
                    key = app.packageName
                    title = app.label
                    icon = app.icon
                    summary = counts[app.packageName]?.let {
                        resources.getQuantityString(R.plurals.keypad_app_overrides, it, it)
                    }
                    fragment = KeyListFragment::class.java.name
                    extras.putString(KeypadActivity.ARG_PACKAGE, app.packageName)
                    extras.putCharSequence(KeypadActivity.ARG_TITLE, app.label)
                }
            )
        }
    }

    companion object {
        private const val KEY_DEFAULT = "default"
        private const val KEY_APPS = "apps"
    }
}

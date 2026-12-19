/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.keypad

import android.content.Context
import android.provider.Settings
import android.util.Log
import org.json.JSONException
import org.json.JSONObject

/**
 * Keeps the key actions in a secure setting, for the key handler in system_server to read:
 * {"default": {"KEY_1": {"type": "key", "value": "KEYCODE_CAMERA"}}, "apps": {"<package>": {...}}}
 * A key without an action keeps its own function, or the default profile's action for an app.
 */
class KeyActionStore(context: Context) {

    private val resolver = context.contentResolver

    fun getActions(packageName: String?): Map<KeypadKey, KeyAction> {
        val profile = profile(load(), packageName) ?: return emptyMap()
        return KeypadKey.entries.mapNotNull { key ->
            profile.optJSONObject(key.name)?.let { json ->
                KeyActionType.fromId(json.optString(TYPE))?.let { type ->
                    key to KeyAction(type, json.optString(VALUE))
                }
            }
        }.toMap()
    }

    fun getAction(packageName: String?, key: KeypadKey): KeyAction? = getActions(packageName)[key]

    fun setAction(packageName: String?, key: KeypadKey, action: KeyAction?) {
        val root = load()
        val profiles = if (packageName == null) root else root.ensureObject(APPS)
        val profileKey = packageName ?: DEFAULT
        val profile = profiles.ensureObject(profileKey)
        if (action == null) {
            profile.remove(key.name)
        } else {
            profile.put(key.name, JSONObject().put(TYPE, action.type.id).put(VALUE, action.value))
        }
        if (profile.length() == 0) {
            profiles.remove(profileKey)
        }
        if (root.optJSONObject(APPS)?.length() == 0) {
            root.remove(APPS)
        }
        Settings.Secure.putString(resolver, SETTING, root.toString())
    }

    /** Number of overridden keys per package. */
    fun getOverrideCounts(): Map<String, Int> {
        val apps = load().optJSONObject(APPS) ?: return emptyMap()
        return apps.keys().asSequence().associateWith { apps.optJSONObject(it)?.length() ?: 0 }
    }

    private fun load(): JSONObject {
        val value = Settings.Secure.getString(resolver, SETTING) ?: return JSONObject()
        return try {
            JSONObject(value)
        } catch (e: JSONException) {
            Log.e(TAG, "Ignoring malformed $SETTING", e)
            JSONObject()
        }
    }

    private fun profile(root: JSONObject, packageName: String?): JSONObject? =
        if (packageName == null) {
            root.optJSONObject(DEFAULT)
        } else {
            root.optJSONObject(APPS)?.optJSONObject(packageName)
        }

    private fun JSONObject.ensureObject(name: String): JSONObject =
        optJSONObject(name) ?: JSONObject().also { put(name, it) }

    companion object {
        private const val TAG = "KeyActionStore"

        const val SETTING = "keypad_key_actions"
        private const val DEFAULT = "default"
        private const val APPS = "apps"
        private const val TYPE = "type"
        private const val VALUE = "value"
    }
}

/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.irispreview

import android.content.Context
import android.graphics.Point

/**
 * Where the user dragged the preview to, one place over the keyguard and one over apps.
 */
class PreviewPositions(context: Context) {
    private val prefs = context.getSharedPreferences(PREFS_NAME, Context.MODE_PRIVATE)

    fun get(keyguard: Boolean): Point? {
        val prefix = prefix(keyguard)
        if (!prefs.contains("$prefix$KEY_X")) return null
        return Point(prefs.getInt("$prefix$KEY_X", 0), prefs.getInt("$prefix$KEY_Y", 0))
    }

    fun set(keyguard: Boolean, position: Point) {
        val prefix = prefix(keyguard)
        prefs.edit()
            .putInt("$prefix$KEY_X", position.x)
            .putInt("$prefix$KEY_Y", position.y)
            .apply()
    }

    private fun prefix(keyguard: Boolean) = if (keyguard) PREFIX_KEYGUARD else PREFIX_APP

    companion object {
        private const val PREFS_NAME = "positions"
        private const val PREFIX_KEYGUARD = "keyguard_"
        private const val PREFIX_APP = "app_"
        private const val KEY_X = "x"
        private const val KEY_Y = "y"
    }
}

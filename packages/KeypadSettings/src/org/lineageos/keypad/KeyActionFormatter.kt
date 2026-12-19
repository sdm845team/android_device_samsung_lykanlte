/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.keypad

import android.content.Context

object KeyActionFormatter {
    fun format(context: Context, action: KeyAction?, isDefaultProfile: Boolean): String {
        if (action == null) {
            return context.getString(
                if (isDefaultProfile) R.string.keypad_action_default_key else R.string.keypad_action_default_app
            )
        }
        return when (action.type) {
            KeyActionType.DISABLED -> context.getString(R.string.keypad_action_disabled)
            KeyActionType.KEY -> context.getString(
                R.string.keypad_action_with_value, context.getString(R.string.keypad_action_key), action.value
            )
            KeyActionType.APP -> context.getString(
                R.string.keypad_action_with_value,
                context.getString(R.string.keypad_action_app),
                appLabel(context, action.value),
            )
        }
    }
}

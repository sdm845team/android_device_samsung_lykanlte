/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.keypad

import android.content.Context
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.drawable.Drawable

data class LaunchableApp(val packageName: String, val label: CharSequence, val icon: Drawable)

/** Apps with a launcher activity, sorted by label. Slow: call off the main thread. */
fun loadLaunchableApps(context: Context): List<LaunchableApp> {
    val pm = context.packageManager
    val intent = Intent(Intent.ACTION_MAIN).addCategory(Intent.CATEGORY_LAUNCHER)
    return pm.queryIntentActivities(intent, PackageManager.ResolveInfoFlags.of(0))
        .distinctBy { it.activityInfo.packageName }
        .map { LaunchableApp(it.activityInfo.packageName, it.loadLabel(pm), it.loadIcon(pm)) }
        .sortedBy { it.label.toString().lowercase() }
}

fun appLabel(context: Context, packageName: String): CharSequence {
    val pm = context.packageManager
    return try {
        pm.getApplicationLabel(pm.getApplicationInfo(packageName, PackageManager.ApplicationInfoFlags.of(0)))
    } catch (e: PackageManager.NameNotFoundException) {
        packageName
    }
}

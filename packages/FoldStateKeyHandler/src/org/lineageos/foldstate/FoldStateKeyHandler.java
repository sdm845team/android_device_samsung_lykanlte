/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.foldstate;

import android.content.BroadcastReceiver;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Flags;
import android.os.PowerManager;
import android.provider.Settings;
import android.view.KeyEvent;

import com.android.internal.os.BackgroundThread;
import com.android.internal.os.DeviceKeyHandler;
import com.android.server.LocalServices;
import com.android.server.input.InputManagerInternal;
import com.android.server.lights.LightsManager;
import com.android.server.lights.LogicalLight;

/**
 * Publishes the lid switch state as the "foldable_state" global setting, which SystemUI matches
 * against config_sfpsHintRequiredFoldableState, and suppresses the always on display while the
 * lid is open: it belongs on the outer panel only. Also turns the button lights off as soon as the
 * device goes to sleep: the display stays on for the lock screen to AOD animation first. Loaded
 * into system_server as a device key handler, it never consumes key events.
 */
public class FoldStateKeyHandler implements DeviceKeyHandler {
    private static final String SETTING_FOLDABLE_STATE = "foldable_state";
    private static final String FOLDABLE_STATE_OPEN = "open";
    private static final String FOLDABLE_STATE_CLOSED = "closed";
    private static final String AOD_SUPPRESSION_TOKEN = "lid_open";

    private final ContentResolver mResolver;
    private final PowerManager mPowerManager;

    // Only accessed on the background thread
    private Boolean mLidOpen;

    public FoldStateKeyHandler(Context context) {
        mResolver = context.getContentResolver();
        mPowerManager = context.getSystemService(PowerManager.class);

        context.registerReceiver(new BroadcastReceiver() {
            @Override
            public void onReceive(Context context, Intent intent) {
                turnOffButtonLights();
                // SystemUI does not get the suppression state when it starts: resend it
                updateAodSuppression();
            }
        }, new IntentFilter(Intent.ACTION_SCREEN_OFF), null, BackgroundThread.getHandler());

        LocalServices.getService(InputManagerInternal.class)
                .registerLidSwitchCallback(this::onLidSwitchChanged);
    }

    private void onLidSwitchChanged(long whenNanos, boolean lidOpen) {
        final String state = lidOpen ? FOLDABLE_STATE_OPEN : FOLDABLE_STATE_CLOSED;
        // Called on the input reader thread: keep the settings write off it.
        BackgroundThread.getHandler().post(() -> {
            mLidOpen = lidOpen;
            updateAodSuppression();
            Settings.Global.putString(mResolver, SETTING_FOLDABLE_STATE, state);
        });
    }

    private void turnOffButtonLights() {
        // Woken up again before the broadcast arrived
        if (mPowerManager.isInteractive()) {
            return;
        }
        final LogicalLight buttons = LocalServices.getService(LightsManager.class)
                .getLight(LightsManager.LIGHT_ID_BUTTONS);
        // Turned back on by the power manager on wake up
        if (buttons != null) {
            buttons.setBrightness(PowerManager.BRIGHTNESS_OFF_FLOAT);
        }
    }

    private void updateAodSuppression() {
        if (mLidOpen == null) {
            return;
        }
        if (Flags.lowLightDreamBehavior()) {
            mPowerManager.suppressAmbientDisplay(AOD_SUPPRESSION_TOKEN, mLidOpen
                    ? PowerManager.FLAG_AMBIENT_SUPPRESSION_AOD
                    : PowerManager.FLAG_AMBIENT_SUPPRESSION_NONE);
        } else {
            mPowerManager.suppressAmbientDisplay(AOD_SUPPRESSION_TOKEN, mLidOpen);
        }
    }

    @Override
    public KeyEvent handleKeyEvent(KeyEvent event) {
        return event;
    }
}

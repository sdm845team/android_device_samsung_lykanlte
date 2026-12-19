/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.soundalive

import android.app.Application
import android.media.AudioManager

class SoundAliveApplication : Application() {

    lateinit var controller: SoundAliveController
        private set

    private lateinit var boosterController: SoundBoosterController

    override fun onCreate() {
        super.onCreate()
        controller = SoundAliveController(this)
        boosterController = SoundBoosterController(this)

        // AudioManager accepts a single audioserver state callback.
        getSystemService(AudioManager::class.java)
            .setAudioServerStateCallback(
                mainExecutor,
                object : AudioManager.AudioServerStateCallback() {
                    override fun onAudioServerDown() {
                        controller.onAudioServerDown()
                        boosterController.onAudioServerDown()
                    }

                    override fun onAudioServerUp() {
                        controller.onAudioServerUp()
                        boosterController.onAudioServerUp()
                    }
                },
            )

        controller.start()
        boosterController.start()
    }
}

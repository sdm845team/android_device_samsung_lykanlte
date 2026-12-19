/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.irispreview

import android.app.Application
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.os.RemoteException
import android.os.ServiceManager
import android.util.Log
import android.view.Surface
import kotlin.concurrent.thread
import vendor.lineage.biometrics.iris.IIrisPreview
import vendor.lineage.biometrics.iris.IIrisPreviewCallback

/**
 * Shows the IR camera while the face HAL authenticates with the iris sensor.
 */
class IrisPreviewApplication : Application() {
    private val handler = Handler(Looper.getMainLooper())
    private lateinit var window: PreviewWindow
    // Main thread only
    private var service: IIrisPreview? = null

    private val callback = object : IIrisPreviewCallback.Stub() {
        override fun onAuthenticationStarted() {
            handler.post { window.show() }
        }

        override fun onAuthenticationStopped() {
            handler.post { window.hide() }
        }

        override fun onHint(hint: Int) {
            handler.post { window.setHint(hint) }
        }

        override fun getInterfaceVersion() = IIrisPreviewCallback.VERSION

        override fun getInterfaceHash(): String = IIrisPreviewCallback.HASH
    }

    override fun onCreate() {
        super.onCreate()
        window = PreviewWindow(this, ::setSurface)
        connect()
    }

    private fun connect() {
        thread(name = TAG) {
            // Blocks until the face HAL is up
            val binder = ServiceManager.waitForDeclaredService(SERVICE_NAME)
            if (binder == null) {
                Log.e(TAG, "$SERVICE_NAME is not declared")
                return@thread
            }
            handler.post { onConnected(binder) }
        }
    }

    private fun onConnected(binder: IBinder) {
        val preview = IIrisPreview.Stub.asInterface(binder)
        try {
            binder.linkToDeath({ handler.post(::onDisconnected) }, 0)
            preview.setCallback(callback)
        } catch (e: RemoteException) {
            Log.e(TAG, "Failed to register with the face HAL", e)
            onDisconnected()
            return
        }
        service = preview
    }

    private fun onDisconnected() {
        Log.w(TAG, "Face HAL died")
        service = null
        window.hide()
        connect()
    }

    private fun setSurface(surface: Surface?) {
        try {
            service?.setSurface(surface)
        } catch (e: RemoteException) {
            Log.e(TAG, "Failed to pass the preview surface", e)
        }
    }

    companion object {
        private const val TAG = "IrisPreview"
        private val SERVICE_NAME = "${IIrisPreview.DESCRIPTOR}/default"
    }
}

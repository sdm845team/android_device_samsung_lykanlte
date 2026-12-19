/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

package org.lineageos.irispreview

import android.annotation.StringRes
import android.annotation.SuppressLint
import android.app.KeyguardManager
import android.content.Context
import android.graphics.PixelFormat
import android.graphics.Point
import android.view.Gravity
import android.view.LayoutInflater
import android.view.MotionEvent
import android.view.Surface
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowManager
import android.view.WindowManager.LayoutParams
import android.widget.LinearLayout
import android.widget.TextView
import kotlin.math.min
import vendor.lineage.biometrics.iris.PreviewHint

/**
 * A window over everything, the keyguard included, for the frames the face HAL draws.
 * The user can drag it out of the way; it comes back where it was left.
 */
class PreviewWindow(
    private val context: Context,
    private val onSurface: (Surface?) -> Unit,
) : SurfaceHolder.Callback {
    private val windowManager = context.getSystemService(WindowManager::class.java)
    private val keyguardManager = context.getSystemService(KeyguardManager::class.java)
    private val positions = PreviewPositions(context)
    private var view: View? = null
    private var hintView: TextView? = null

    fun show() {
        if (view != null) return
        val res = context.resources
        val bounds = windowManager.currentWindowMetrics.bounds
        val width = res.getFraction(R.fraction.preview_width, min(bounds.width(), bounds.height()), 0)
            .toInt()
        val height = width * PREVIEW_HEIGHT / PREVIEW_WIDTH
        val keyguard = keyguardManager.isKeyguardLocked
        val position = positions.get(keyguard) ?: Point(
            (bounds.width() - width) / 2,
            if (keyguard) {
                res.getFraction(R.fraction.preview_keyguard_top, bounds.height(), 0).toInt()
            } else {
                res.getDimensionPixelSize(R.dimen.preview_app_top)
            },
        )

        val params = LayoutParams(
            width,
            LayoutParams.WRAP_CONTENT,
            LayoutParams.TYPE_SECURE_SYSTEM_OVERLAY,
            LayoutParams.FLAG_NOT_FOCUSABLE or LayoutParams.FLAG_NOT_TOUCH_MODAL or
                LayoutParams.FLAG_LAYOUT_IN_SCREEN or LayoutParams.FLAG_LAYOUT_NO_LIMITS,
            PixelFormat.TRANSLUCENT,
        ).apply {
            gravity = Gravity.TOP or Gravity.LEFT
            x = position.x.coerceIn(0, bounds.width() - width)
            y = position.y.coerceIn(0, bounds.height() - height)
            title = TITLE
            windowAnimations = android.R.style.Animation_Toast
            layoutInDisplayCutoutMode = LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
            privateFlags = privateFlags or LayoutParams.SYSTEM_FLAG_SHOW_FOR_ALL_USERS
        }
        val root = LayoutInflater.from(context).inflate(R.layout.preview, null)
        root.findViewById<SurfaceView>(R.id.preview).apply {
            layoutParams = LinearLayout.LayoutParams(width, height)
            holder.setFixedSize(PREVIEW_WIDTH, PREVIEW_HEIGHT)
            holder.addCallback(this@PreviewWindow)
            setCornerRadius(res.getDimension(R.dimen.preview_corner_radius))
        }
        root.setOnTouchListener(DragListener(params, bounds.width(), bounds.height(), height, keyguard))
        windowManager.addView(root, params)
        view = root
        hintView = root.findViewById(R.id.hint)
    }

    fun hide() {
        view?.let { windowManager.removeView(it) }
        view = null
        hintView = null
    }

    fun setHint(hint: Int) {
        val text = hintText(hint)
        hintView?.apply {
            visibility = if (text != null) View.VISIBLE else View.GONE
            if (text != null) setText(text)
        }
    }

    @StringRes
    private fun hintText(hint: Int): Int? = when (hint) {
        PreviewHint.NO_EYES -> R.string.hint_no_eyes
        PreviewHint.MOVE_CLOSER -> R.string.hint_move_closer
        PreviewHint.MOVE_FARTHER -> R.string.hint_move_farther
        PreviewHint.MOVE_PHONE_UP -> R.string.hint_move_phone_up
        PreviewHint.MOVE_PHONE_DOWN -> R.string.hint_move_phone_down
        PreviewHint.MOVE_PHONE_LEFT -> R.string.hint_move_phone_left
        PreviewHint.MOVE_PHONE_RIGHT -> R.string.hint_move_phone_right
        PreviewHint.OPEN_EYES_WIDER -> R.string.hint_open_eyes_wider
        PreviewHint.HOLD_STILL -> R.string.hint_hold_still
        PreviewHint.CHANGE_POSITION -> R.string.hint_change_position
        PreviewHint.TOO_BRIGHT -> R.string.hint_too_bright
        else -> null
    }

    override fun surfaceCreated(holder: SurfaceHolder) = onSurface(holder.surface)

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) = Unit

    override fun surfaceDestroyed(holder: SurfaceHolder) = onSurface(null)

    private inner class DragListener(
        private val params: LayoutParams,
        private val displayWidth: Int,
        private val displayHeight: Int,
        private val previewHeight: Int,
        private val keyguard: Boolean,
    ) : View.OnTouchListener {
        private var startX = 0f
        private var startY = 0f
        private var startPosition = Point()

        @SuppressLint("ClickableViewAccessibility")
        override fun onTouch(v: View, event: MotionEvent): Boolean {
            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    startX = event.rawX
                    startY = event.rawY
                    startPosition = Point(params.x, params.y)
                }
                MotionEvent.ACTION_MOVE -> {
                    params.x = (startPosition.x + (event.rawX - startX).toInt())
                        .coerceIn(0, displayWidth - params.width)
                    params.y = (startPosition.y + (event.rawY - startY).toInt())
                        .coerceIn(0, displayHeight - previewHeight)
                    if (v.isAttachedToWindow) windowManager.updateViewLayout(v, params)
                }
                MotionEvent.ACTION_UP -> positions.set(keyguard, Point(params.x, params.y))
            }
            return true
        }
    }

    companion object {
        private const val TITLE = "IrisPreview"

        // The band of the TA's preview image around the eyes that the HAL draws
        private const val PREVIEW_WIDTH = 960
        private const val PREVIEW_HEIGHT = 360
    }
}

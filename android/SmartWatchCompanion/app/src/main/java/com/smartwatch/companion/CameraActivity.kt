package com.smartwatch.companion

import android.Manifest
import android.content.ContentValues
import android.content.res.ColorStateList
import android.content.Intent
import android.content.pm.PackageManager
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.graphics.drawable.RippleDrawable
import android.media.MediaActionSound
import android.os.Bundle
import android.provider.MediaStore
import android.util.Log
import android.util.TypedValue
import android.view.Gravity
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import androidx.activity.ComponentActivity
import androidx.activity.result.contract.ActivityResultContracts
import androidx.camera.core.CameraSelector
import androidx.camera.core.ImageCapture
import androidx.camera.core.ImageCaptureException
import androidx.camera.view.CameraController
import androidx.camera.view.LifecycleCameraController
import androidx.camera.view.PreviewView
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Full-screen camera the watch can trigger. Photos go to Pictures/Smartwatch.
 * The on-screen shutter works too, so it doubles as a normal camera.
 */
class CameraActivity : ComponentActivity() {

    companion object {
        const val EXTRA_CAPTURE = "capture"
        private const val TAG = "CameraActivity"
    }

    private lateinit var previewView: PreviewView
    private lateinit var statusView: TextView
    private lateinit var flashView: View
    private var controller: LifecycleCameraController? = null
    private var cameraReady = false
    private var pendingCapture = false
    private var capturing = false
    private val shutterSound = MediaActionSound()

    private val permissionLauncher =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
            if (granted) {
                startCamera()
            } else {
                statusView.text = "Camera permission is needed for the watch shutter"
                CameraRemote.report(WatchProtocol.CamState.NEED_USER)
            }
        }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // Usable straight from the lock screen, like the system camera.
        setShowWhenLocked(true)
        setTurnScreenOn(true)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        window.statusBarColor = Color.BLACK
        window.navigationBarColor = Color.BLACK
        WindowCompat.getInsetsController(window, window.decorView).apply {
            isAppearanceLightStatusBars = false
            isAppearanceLightNavigationBars = false
        }
        setContentView(buildLayout())

        pendingCapture = intent.getBooleanExtra(EXTRA_CAPTURE, false)
        shutterSound.load(MediaActionSound.SHUTTER_CLICK)

        if (ContextCompat.checkSelfPermission(this, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED) {
            startCamera()
        } else {
            permissionLauncher.launch(Manifest.permission.CAMERA)
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        if (intent.getBooleanExtra(EXTRA_CAPTURE, false)) takePhoto()
    }

    override fun onStart() {
        super.onStart()
        AppVisibility.onActivityStarted()
        CameraRemote.attach(this)
        CameraRemote.cancelNotification(this)
        if (cameraReady) CameraRemote.report(WatchProtocol.CamState.READY)
    }

    override fun onStop() {
        super.onStop()
        AppVisibility.onActivityStopped()
        CameraRemote.report(WatchProtocol.CamState.CLOSED)
    }

    override fun onDestroy() {
        super.onDestroy()
        CameraRemote.detach(this)
        shutterSound.release()
    }

    private fun startCamera() {
        val c = LifecycleCameraController(this)
        c.setEnabledUseCases(CameraController.IMAGE_CAPTURE)
        c.cameraSelector = CameraSelector.DEFAULT_BACK_CAMERA
        c.bindToLifecycle(this)
        previewView.controller = c
        controller = c
        statusView.text = "Starting camera…"

        c.initializationFuture.addListener({
            cameraReady = true
            statusView.text = "Ready — hold the watch button to shoot"
            CameraRemote.report(WatchProtocol.CamState.READY)
            if (pendingCapture) {
                pendingCapture = false
                takePhoto()
            }
        }, ContextCompat.getMainExecutor(this))
    }

    /** Called by the on-screen shutter and by the watch via [CameraRemote]. */
    fun takePhoto() {
        val c = controller
        if (c == null || !cameraReady) {
            pendingCapture = true
            return
        }
        if (capturing) return
        capturing = true
        CameraRemote.report(WatchProtocol.CamState.BUSY)

        val name = "SW_" + SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())
        val values = ContentValues().apply {
            put(MediaStore.MediaColumns.DISPLAY_NAME, name)
            put(MediaStore.MediaColumns.MIME_TYPE, "image/jpeg")
            put(MediaStore.MediaColumns.RELATIVE_PATH, "Pictures/Smartwatch")
        }
        val options = ImageCapture.OutputFileOptions.Builder(
            contentResolver, MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values
        ).build()

        shutterSound.play(MediaActionSound.SHUTTER_CLICK)
        flashView.alpha = 0.8f
        flashView.animate().alpha(0f).setDuration(250).start()

        c.takePicture(options, ContextCompat.getMainExecutor(this), object : ImageCapture.OnImageSavedCallback {
            override fun onImageSaved(output: ImageCapture.OutputFileResults) {
                capturing = false
                statusView.text = "Saved to Pictures/Smartwatch"
                CameraRemote.report(WatchProtocol.CamState.SAVED)
            }

            override fun onError(exception: ImageCaptureException) {
                capturing = false
                Log.e(TAG, "Capture failed", exception)
                statusView.text = "Couldn't save the photo"
                CameraRemote.report(WatchProtocol.CamState.READY)
            }
        })
    }

    private fun flipCamera() {
        val c = controller ?: return
        if (!cameraReady) return
        val next = if (c.cameraSelector == CameraSelector.DEFAULT_FRONT_CAMERA)
            CameraSelector.DEFAULT_BACK_CAMERA else CameraSelector.DEFAULT_FRONT_CAMERA
        if (c.hasCamera(next)) c.cameraSelector = next
    }

    // ---- Layout (built in code — no XML resources to keep in sync) -----------

    private fun dp(v: Int) = TypedValue.applyDimension(
        TypedValue.COMPLEX_UNIT_DIP, v.toFloat(), resources.displayMetrics
    ).toInt()

    private fun textButton(label: String, onClick: () -> Unit) = TextView(this).apply {
        text = label
        setTextColor(Color.WHITE)
        textSize = 14f
        gravity = Gravity.CENTER
        setPadding(dp(16), dp(12), dp(16), dp(12))
        minHeight = dp(48)
        isFocusable = true
        contentDescription = if (label == "Switch") "Switch camera" else label
        background = RippleDrawable(ColorStateList.valueOf(0x33FFFFFF), GradientDrawable().apply {
            setColor(0xFF26322A.toInt()); cornerRadius = dp(24).toFloat()
        }, null)
        setOnClickListener { onClick() }
    }

    private fun buildLayout(): View {
        val root = FrameLayout(this).apply {
            setBackgroundColor(Color.BLACK)
            fitsSystemWindows = true
        }

        previewView = PreviewView(this)
        root.addView(previewView, FrameLayout.LayoutParams(MATCH, MATCH))

        flashView = View(this).apply { setBackgroundColor(Color.WHITE); alpha = 0f }
        root.addView(flashView, FrameLayout.LayoutParams(MATCH, MATCH))

        statusView = TextView(this).apply {
            setTextColor(Color.WHITE)
            textSize = 15f
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(20), dp(20), dp(20), dp(20))
            accessibilityLiveRegion = View.ACCESSIBILITY_LIVE_REGION_POLITE
            setBackgroundColor(0xCC101713.toInt())
        }
        root.addView(statusView, FrameLayout.LayoutParams(MATCH, WRAP, Gravity.TOP))

        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(16), dp(16), dp(16), dp(24))
            setBackgroundColor(0xF0101713.toInt())
        }
        bar.addView(textButton("Close") { finish() }, LinearLayout.LayoutParams(0, WRAP, 1f))

        val shutter = View(this).apply {
            background = RippleDrawable(ColorStateList.valueOf(0x33216142), GradientDrawable().apply {
                shape = GradientDrawable.OVAL
                setColor(Color.WHITE)
                setStroke(dp(4), 0xFFB9E6A8.toInt())
            }, null)
            isFocusable = true
            contentDescription = "Take photo"
            setOnClickListener { takePhoto() }
        }
        bar.addView(shutter, LinearLayout.LayoutParams(dp(72), dp(72)))

        bar.addView(textButton("Switch") { flipCamera() }, LinearLayout.LayoutParams(0, WRAP, 1f))
        root.addView(bar, FrameLayout.LayoutParams(MATCH, WRAP, Gravity.BOTTOM))
        return root
    }
}

private const val MATCH = ViewGroup.LayoutParams.MATCH_PARENT
private const val WRAP = ViewGroup.LayoutParams.WRAP_CONTENT

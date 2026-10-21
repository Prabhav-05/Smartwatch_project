package com.smartwatch.companion

import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.os.Handler
import android.os.Looper
import android.provider.Settings
import android.util.Log
import androidx.core.app.NotificationCompat
import androidx.lifecycle.Lifecycle
import java.lang.ref.WeakReference

/**
 * Bridges the watch's camera page to [CameraActivity].
 *
 * Android 10+ blocks apps from opening screens while in the background unless
 * the user granted "Display over other apps". With that permission the watch
 * opens the camera directly; without it we post a notification the user taps
 * once, and tell the watch to show "Unlock your phone".
 */
object CameraRemote {
    private const val TAG = "CameraRemote"
    private const val NOTIF_ID = 43
    private const val OPEN_CHECK_MS = 3_500L

    private val handler = Handler(Looper.getMainLooper())
    private var activityRef: WeakReference<CameraActivity>? = null

    /** The camera screen, only while it's actually visible. */
    private val visibleActivity: CameraActivity?
        get() = activityRef?.get()?.takeIf { it.lifecycle.currentState.isAtLeast(Lifecycle.State.STARTED) }

    fun attach(activity: CameraActivity) { activityRef = WeakReference(activity) }
    fun detach(activity: CameraActivity) { if (activityRef?.get() === activity) activityRef = null }

    fun canOpenFromBackground(context: Context): Boolean =
        Settings.canDrawOverlays(context) || AppVisibility.isForeground

    /** Watch entered its camera page. */
    fun open(context: Context) = launch(context, capture = false)

    /** Watch shutter button: shoot now if the camera is up, else open + shoot. */
    fun shutter(context: Context) {
        val a = visibleActivity
        if (a != null) a.takePhoto() else launch(context, capture = true)
    }

    fun report(state: Int) {
        BleForegroundService.bleManager?.sendCommand(WatchProtocol.TAG_CAMERA, state.toString())
    }

    private fun cameraIntent(context: Context, capture: Boolean) =
        Intent(context, CameraActivity::class.java)
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP)
            .putExtra(CameraActivity.EXTRA_CAPTURE, capture)

    private fun launch(context: Context, capture: Boolean) {
        val ctx = context.applicationContext
        if (visibleActivity != null) {
            report(WatchProtocol.CamState.READY)
            return
        }
        if (!canOpenFromBackground(ctx)) {
            notifyNeedUser(ctx, capture)
            return
        }
        try {
            ctx.startActivity(cameraIntent(ctx, capture))
        } catch (e: Exception) {
            Log.w(TAG, "startActivity failed: ${e.message}")
            notifyNeedUser(ctx, capture)
            return
        }
        // Some phones still silently block the launch — fall back after a moment.
        handler.postDelayed({ if (visibleActivity == null) notifyNeedUser(ctx, capture) }, OPEN_CHECK_MS)
    }

    private fun notifyNeedUser(ctx: Context, capture: Boolean) {
        AppNotifications.ensureChannels(ctx)
        val pending = PendingIntent.getActivity(
            ctx, 2, cameraIntent(ctx, capture),
            PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val notif = NotificationCompat.Builder(ctx, AppNotifications.CHANNEL_CAMERA)
            .setSmallIcon(android.R.drawable.ic_menu_camera)
            .setContentTitle("Remote camera")
            .setContentText("Tap to open the camera for your watch")
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setAutoCancel(true)
            .setContentIntent(pending)
            .build()
        try {
            ctx.getSystemService(NotificationManager::class.java).notify(NOTIF_ID, notif)
        } catch (e: SecurityException) {
            Log.w(TAG, "No notification permission")
        }
        report(WatchProtocol.CamState.NEED_USER)
    }

    fun cancelNotification(context: Context) {
        context.getSystemService(NotificationManager::class.java).cancel(NOTIF_ID)
    }
}

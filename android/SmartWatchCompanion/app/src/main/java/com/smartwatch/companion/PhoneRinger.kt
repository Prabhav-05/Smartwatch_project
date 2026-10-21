package com.smartwatch.companion

import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.media.AudioAttributes
import android.media.AudioManager
import android.media.Ringtone
import android.media.RingtoneManager
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.os.VibrationEffect
import android.os.Vibrator
import android.os.VibratorManager
import android.util.Log
import androidx.core.app.NotificationCompat

/**
 * "Find my phone": the watch asks the phone to ring. Plays the alarm sound on
 * the alarm stream (audible on silent / vibrate mode), vibrates, and shows a
 * notification with a Stop button. Stops by itself after [AUTO_STOP_MS].
 */
object PhoneRinger {
    private const val TAG = "PhoneRinger"
    private const val AUTO_STOP_MS = 30_000L
    private const val NOTIF_ID = 42

    private val handler = Handler(Looper.getMainLooper())
    private var ringtone: Ringtone? = null
    private var vibrator: Vibrator? = null
    private var savedAlarmVolume = -1
    private var appContext: Context? = null
    private var ringing = false

    val isRinging: Boolean get() = ringing

    private val autoStop = Runnable { appContext?.let { stop(it) } }

    fun start(context: Context) {
        if (ringing) return
        ringing = true
        val ctx = context.applicationContext
        appContext = ctx

        val audio = ctx.getSystemService(AudioManager::class.java)
        try {
            savedAlarmVolume = audio.getStreamVolume(AudioManager.STREAM_ALARM)
            audio.setStreamVolume(AudioManager.STREAM_ALARM, audio.getStreamMaxVolume(AudioManager.STREAM_ALARM), 0)
        } catch (e: Exception) {
            savedAlarmVolume = -1  // e.g. Do Not Disturb policy — play at current volume
        }

        val uri = RingtoneManager.getActualDefaultRingtoneUri(ctx, RingtoneManager.TYPE_ALARM)
            ?: RingtoneManager.getDefaultUri(RingtoneManager.TYPE_RINGTONE)
            ?: RingtoneManager.getDefaultUri(RingtoneManager.TYPE_NOTIFICATION)
        ringtone = RingtoneManager.getRingtone(ctx, uri)?.apply {
            audioAttributes = AudioAttributes.Builder()
                .setUsage(AudioAttributes.USAGE_ALARM)
                .setContentType(AudioAttributes.CONTENT_TYPE_SONIFICATION)
                .build()
            isLooping = true
            play()
        }
        if (ringtone == null) Log.w(TAG, "No ringtone available — vibrating only")

        vibrator = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            ctx.getSystemService(VibratorManager::class.java)?.defaultVibrator
        } else {
            @Suppress("DEPRECATION")
            ctx.getSystemService(Vibrator::class.java)
        }
        vibrator?.vibrate(VibrationEffect.createWaveform(longArrayOf(0, 700, 400), 0))

        showNotification(ctx)
        handler.removeCallbacks(autoStop)
        handler.postDelayed(autoStop, AUTO_STOP_MS)
        BleForegroundService.bleManager?.sendCommand(WatchProtocol.TAG_PHONE, "1")
    }

    fun stop(context: Context) {
        val ctx = context.applicationContext
        ringing = false
        handler.removeCallbacks(autoStop)
        try { ringtone?.stop() } catch (_: Exception) { }
        ringtone = null
        vibrator?.cancel()
        vibrator = null
        if (savedAlarmVolume >= 0) {
            try {
                ctx.getSystemService(AudioManager::class.java)
                    .setStreamVolume(AudioManager.STREAM_ALARM, savedAlarmVolume, 0)
            } catch (_: Exception) { }
            savedAlarmVolume = -1
        }
        ctx.getSystemService(NotificationManager::class.java).cancel(NOTIF_ID)
        BleForegroundService.bleManager?.sendCommand(WatchProtocol.TAG_PHONE, "0")
    }

    private fun showNotification(ctx: Context) {
        AppNotifications.ensureChannels(ctx)
        val stopIntent = Intent(ctx, BleForegroundService::class.java).setAction(BleForegroundService.ACTION_STOP_RING)
        val stopPending = PendingIntent.getService(
            ctx, 1, stopIntent, PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT
        )
        val notif = NotificationCompat.Builder(ctx, AppNotifications.CHANNEL_FIND_PHONE)
            .setSmallIcon(android.R.drawable.ic_lock_idle_alarm)
            .setContentTitle("Your watch is looking for this phone")
            .setContentText("Tap Stop to silence")
            .setPriority(NotificationCompat.PRIORITY_HIGH)
            .setCategory(NotificationCompat.CATEGORY_ALARM)
            .setOngoing(true)
            .setContentIntent(stopPending)
            .addAction(android.R.drawable.ic_media_pause, "Stop", stopPending)
            .build()
        try {
            ctx.getSystemService(NotificationManager::class.java).notify(NOTIF_ID, notif)
        } catch (e: SecurityException) {
            Log.w(TAG, "No notification permission")
        }
    }
}

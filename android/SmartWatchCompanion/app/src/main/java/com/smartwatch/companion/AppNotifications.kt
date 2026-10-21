package com.smartwatch.companion

import android.app.NotificationChannel
import android.app.NotificationManager
import android.content.Context

/** Notification channels used outside the BLE foreground service. */
object AppNotifications {
    const val CHANNEL_FIND_PHONE = "find_phone_channel"
    const val CHANNEL_CAMERA = "camera_remote_channel"

    fun ensureChannels(context: Context) {
        val nm = context.getSystemService(NotificationManager::class.java)
        if (nm.getNotificationChannel(CHANNEL_FIND_PHONE) == null) {
            nm.createNotificationChannel(
                NotificationChannel(CHANNEL_FIND_PHONE, "Find my phone", NotificationManager.IMPORTANCE_HIGH).apply {
                    description = "Shown while the watch is ringing this phone"
                    setSound(null, null)  // PhoneRinger plays its own alarm sound
                }
            )
        }
        if (nm.getNotificationChannel(CHANNEL_CAMERA) == null) {
            nm.createNotificationChannel(
                NotificationChannel(CHANNEL_CAMERA, "Remote camera", NotificationManager.IMPORTANCE_HIGH).apply {
                    description = "Lets the watch open the remote camera"
                }
            )
        }
    }
}

/** Tracks whether one of our activities is on screen (needed to know if we
 *  may start an activity from the background). */
object AppVisibility {
    @Volatile
    private var startedActivities = 0

    val isForeground: Boolean get() = startedActivities > 0

    fun onActivityStarted() { startedActivities++ }
    fun onActivityStopped() { if (startedActivities > 0) startedActivities-- }
}

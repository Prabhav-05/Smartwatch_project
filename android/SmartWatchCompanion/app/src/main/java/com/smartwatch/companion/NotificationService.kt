package com.smartwatch.companion

import android.app.Notification
import android.app.Person
import android.content.ComponentName
import android.content.Context
import android.media.MediaMetadata
import android.media.session.MediaController
import android.media.session.MediaSessionManager
import android.media.session.PlaybackState
import android.os.Build
import android.os.SystemClock
import android.service.notification.NotificationListenerService
import android.service.notification.StatusBarNotification
import android.util.Log
import com.vdurmont.emoji.EmojiParser
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.launch
import java.util.Calendar

private const val TAG = "NotifService"
private const val DUPLICATE_WINDOW_MS = 5_000L
// Apps like WhatsApp re-post the same notification as a burst arrives
// ("Sent 14 photos" → "Sent 17 photos" → …). The first one goes out at once;
// further updates to that conversation within the window are merged and only
// the final text is sent once it settles.
private const val BURST_WINDOW_MS = 10_000L
private const val BURST_SETTLE_MS = 2_500L

// Navigation: Maps updates the distance every few seconds. A new instruction
// goes out at once, distance-only updates at most this often.
private const val NAV_MIN_INTERVAL_MS = 4_000L
private val NAV_PACKAGES = setOf("com.google.android.apps.maps", "com.google.android.apps.mapslite", "com.waze")
private val DISTANCE = Regex("""\b\d+([.,]\d+)?\s?(m|km|ft|mi|yd)\b""", RegexOption.IGNORE_CASE)

private data class SettingsSnapshot(
    val allowedApps: Set<String>,
    val dndEnabled: Boolean,
    val dndStartH: Int,
    val dndStartM: Int,
    val dndEndH: Int,
    val dndEndM: Int
)

/**
 * Forwards allowed notifications to the watch and owns the phone's media
 * session (now-playing info out, play/pause/next in).
 */
class NotificationService : NotificationListenerService() {

    private val serviceScope = CoroutineScope(
        Dispatchers.IO + SupervisorJob() + CoroutineExceptionHandler { _, e -> Log.e(TAG, "Task failed", e) }
    )
    private var collectorJob: Job? = null

    private var allowedPackages = SettingsManager.defaultAllowedApps
    private var dndEnabled = false
    private var dndStartH = 22
    private var dndStartM = 0
    private var dndEndH = 7
    private var dndEndM = 0

    private val bleManager get() = BleForegroundService.bleManager

    private var mediaSessionManager: MediaSessionManager? = null
    private var activeMediaController: MediaController? = null
    private var lastMediaPayload: String? = null

    // De-dupe apps that re-post the same notification text.
    private var lastForwardKey: String? = null
    private var lastForwardAt = 0L

    // Per-conversation burst merging (main thread only).
    private val lastSentByKey = HashMap<String, Long>()
    private val pendingByKey = HashMap<String, Job>()

    // The ringing call's notification (dialer, WhatsApp, …): its removal ends
    // the call on the watch, and its Decline action is what the watch presses.
    @Volatile private var activeCall: StatusBarNotification? = null

    private val activeSessionsChangedListener =
        MediaSessionManager.OnActiveSessionsChangedListener { controllers ->
            updateActiveMediaController(controllers)
        }

    private val mediaControllerCallback = object : MediaController.Callback() {
        override fun onMetadataChanged(metadata: MediaMetadata?) { pushMediaState() }
        override fun onPlaybackStateChanged(state: PlaybackState?) { pushMediaState() }
    }

    companion object {
        /** Set while the listener is connected; the BLE service routes the
         *  watch's media keys here. Looked up on demand, so it no longer
         *  matters whether this or the BLE service starts first after boot. */
        @Volatile
        var instance: NotificationService? = null
            private set

        fun isEnabled(context: Context): Boolean {
            val cn = ComponentName(context, NotificationService::class.java)
            val flat = android.provider.Settings.Secure.getString(
                context.contentResolver,
                "enabled_notification_listeners"
            ) ?: return false
            return flat.contains(cn.flattenToString())
        }
    }

    override fun onListenerConnected() {
        super.onListenerConnected()
        Log.d(TAG, "NotificationListenerService connected")
        instance = this

        collectorJob?.cancel()
        val settingsManager = SettingsManager(this)
        collectorJob = serviceScope.launch {
            @Suppress("UNCHECKED_CAST")
            combine(
                settingsManager.allowedAppsFlow,
                settingsManager.dndEnabledFlow,
                settingsManager.dndStartHourFlow,
                settingsManager.dndStartMinFlow,
                settingsManager.dndEndHourFlow,
                settingsManager.dndEndMinFlow
            ) { values: Array<Any?> ->
                SettingsSnapshot(
                    values[0] as Set<String>,
                    values[1] as Boolean,
                    values[2] as Int,
                    values[3] as Int,
                    values[4] as Int,
                    values[5] as Int
                )
            }.collect { snap ->
                allowedPackages = snap.allowedApps
                dndEnabled = snap.dndEnabled
                dndStartH = snap.dndStartH
                dndStartM = snap.dndStartM
                dndEndH = snap.dndEndH
                dndEndM = snap.dndEndM
            }
        }

        mediaSessionManager = getSystemService(Context.MEDIA_SESSION_SERVICE) as MediaSessionManager
        val componentName = ComponentName(this, NotificationService::class.java)
        try {
            val controllers = mediaSessionManager?.getActiveSessions(componentName)
            mediaSessionManager?.addOnActiveSessionsChangedListener(activeSessionsChangedListener, componentName)
            updateActiveMediaController(controllers)
        } catch (e: SecurityException) {
            Log.e(TAG, "Missing permission for MediaSessionManager: ${e.message}")
        }
    }

    override fun onListenerDisconnected() {
        super.onListenerDisconnected()
        if (instance === this) instance = null
        collectorJob?.cancel()
        collectorJob = null
        try { mediaSessionManager?.removeOnActiveSessionsChangedListener(activeSessionsChangedListener) } catch (_: Exception) {}
        try { activeMediaController?.unregisterCallback(mediaControllerCallback) } catch (_: Exception) {}
        activeMediaController = null
    }

    private fun updateActiveMediaController(controllers: List<MediaController>?) {
        try { activeMediaController?.unregisterCallback(mediaControllerCallback) } catch (_: Exception) {}
        activeMediaController = controllers?.firstOrNull {
            val s = it.playbackState?.state
            s == PlaybackState.STATE_PLAYING || s == PlaybackState.STATE_PAUSED
        } ?: controllers?.firstOrNull()
        activeMediaController?.registerCallback(mediaControllerCallback)
        pushMediaState()
    }

    /** Send now-playing to the watch. Skips repeats unless [force] (used on
     *  connect) — some players report playback state every second. */
    fun pushMediaState(force: Boolean = false) {
        val controller = activeMediaController ?: return
        val metadata = controller.metadata
        val artist = clean(metadata?.getString(MediaMetadata.METADATA_KEY_ARTIST) ?: "Unknown Artist")
        val title = clean(metadata?.getString(MediaMetadata.METADATA_KEY_TITLE) ?: "Unknown Title")
        val playing = controller.playbackState?.state == PlaybackState.STATE_PLAYING
        val payload = WatchProtocol.media(artist, title, playing)
        if (!force && payload == lastMediaPayload) return
        lastMediaPayload = payload
        bleManager?.sendRaw(payload)
    }

    /** Play/pause or next track from the watch. */
    fun onMediaCommand(cmd: Int) {
        val controller = activeMediaController ?: return
        val transport = controller.transportControls
        Log.d(TAG, "Executing media command: $cmd")
        when (cmd) {
            WatchProtocol.Cmd.PLAY_PAUSE ->
                if (controller.playbackState?.state == PlaybackState.STATE_PLAYING) transport.pause()
                else transport.play()
            WatchProtocol.Cmd.NEXT_TRACK -> transport.skipToNext()
        }
    }

    private fun isDndActive(): Boolean {
        if (!dndEnabled) return false
        val cal = Calendar.getInstance()
        return DndWindow.isActive(
            nowMinute = DndWindow.minutesOfDay(cal.get(Calendar.HOUR_OF_DAY), cal.get(Calendar.MINUTE)),
            startMinute = DndWindow.minutesOfDay(dndStartH, dndStartM),
            endMinute = DndWindow.minutesOfDay(dndEndH, dndEndM)
        )
    }

    override fun onNotificationPosted(sbn: StatusBarNotification) {
        val pkg = sbn.packageName ?: return
        if (pkg == packageName) return  // our own camera / find-phone notices
        if (handleCall(sbn)) return
        if (handleNavigation(sbn)) return
        // Missed calls always go through: the dialer is rarely on the app list.
        val missedCall = sbn.notification.category == Notification.CATEGORY_MISSED_CALL
        if (pkg !in allowedPackages && !missedCall) return
        if (isDndActive()) {
            Log.d(TAG, "Dropping $pkg during DND window")
            return
        }
        val flags = sbn.notification.flags
        if (flags and Notification.FLAG_ONGOING_EVENT != 0) return
        if (flags and Notification.FLAG_FOREGROUND_SERVICE != 0) return
        // WhatsApp, Gmail etc. post a group summary alongside each message —
        // forwarding both made the watch buzz twice.
        if (flags and Notification.FLAG_GROUP_SUMMARY != 0) return

        val extras = sbn.notification.extras
        val title = extras.getCharSequence(Notification.EXTRA_TITLE)?.toString() ?: ""
        val text = extras.getCharSequence(Notification.EXTRA_TEXT)?.toString()
            ?: extras.getCharSequence(Notification.EXTRA_BIG_TEXT)?.toString()
            ?: ""
        if (title.isEmpty() && text.isEmpty()) return
        val appName = appLabel(pkg)
        val message = if (text.isNotEmpty()) {
            if (title.isNotEmpty()) "$title: $text" else text
        } else title
        val cleanMsg = clean(message).take(180)

        val dupKey = "$pkg|$cleanMsg"
        val now = SystemClock.elapsedRealtime()
        if (dupKey == lastForwardKey && now - lastForwardAt < DUPLICATE_WINDOW_MS) return
        lastForwardKey = dupKey
        lastForwardAt = now

        // Merge rapid updates of the same notification (same conversation).
        val convKey = sbn.key
        val lastSent = lastSentByKey[convKey]
        if (lastSent == null || now - lastSent > BURST_WINDOW_MS) {
            pendingByKey.remove(convKey)?.cancel()
            lastSentByKey[convKey] = now
            forward(appName, cleanMsg)
        } else {
            pendingByKey.remove(convKey)?.cancel()
            pendingByKey[convKey] = serviceScope.launch(Dispatchers.Main) {
                delay(BURST_SETTLE_MS)
                pendingByKey.remove(convKey)
                lastSentByKey[convKey] = SystemClock.elapsedRealtime()
                forward(appName, cleanMsg)
            }
        }
        if (lastSentByKey.size > 64) {  // forget conversations that went quiet
            lastSentByKey.entries.removeAll { now - it.value > BURST_WINDOW_MS }
        }
    }

    private fun forward(appName: String, text: String) {
        Log.d(TAG, "Forwarding: $appName | $text")
        bleManager?.sendNotification(appName, text)
        BleForegroundService.lastNotifCallback?.invoke(appName, text)
        serviceScope.launch { SettingsManager(this@NotificationService).setLastNotif(appName, text) }
    }

    override fun onNotificationRemoved(sbn: StatusBarNotification) {
        if (activeCall?.key == sbn.key) endCall()  // declined, missed or hung up
        if (navKey == sbn.key) {  // navigation stopped
            navKey = null
            lastNavInstruction = ""
            lastNavPayload = ""
            bleManager?.sendRaw(WatchProtocol.navigationEnded())
        }
    }

    // ---- Navigation (Google Maps) -----------------------------------------------
    // Maps keeps an ongoing notification for the next maneuver: the distance in
    // one field, the instruction in the other, "time · distance · ETA" as sub
    // text. It goes to the watch as NAV| whatever the app list says.

    @Volatile private var navKey: String? = null
    private var lastNavInstruction = ""
    @Volatile private var lastNavPayload = ""
    private var lastNavSentAt = 0L

    /** True if [sbn] is a navigation notification (never forwarded as a normal one). */
    private fun handleNavigation(sbn: StatusBarNotification): Boolean {
        val n = sbn.notification
        // "navigation" = Notification.CATEGORY_NAVIGATION
        val isNav = n.category == "navigation" || sbn.packageName in NAV_PACKAGES
        if (!isNav || n.flags and Notification.FLAG_ONGOING_EVENT == 0) return false
        val ex = n.extras
        val title = clean(ex.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty())
        val text = clean(
            (ex.getCharSequence(Notification.EXTRA_TEXT) ?: ex.getCharSequence(Notification.EXTRA_BIG_TEXT))
                ?.toString().orEmpty()
        )
        val eta = clean(ex.getCharSequence(Notification.EXTRA_SUB_TEXT)?.toString().orEmpty())
        // Which field holds the distance differs between Maps versions.
        val (distance, instruction) = when {
            DISTANCE.containsMatchIn(title) && text.isNotEmpty() -> title to text
            DISTANCE.containsMatchIn(text) && title.isNotEmpty() -> text to title
            else -> "" to listOf(title, text).filter { it.isNotEmpty() }.joinToString(" - ")
        }
        if (instruction.isEmpty()) return true
        navKey = sbn.key
        val payload = WatchProtocol.navigation(distance, instruction, eta)
        val now = SystemClock.elapsedRealtime()
        val newTurn = instruction != lastNavInstruction
        if (payload == lastNavPayload || (!newTurn && now - lastNavSentAt < NAV_MIN_INTERVAL_MS)) return true
        lastNavInstruction = instruction
        lastNavPayload = payload
        lastNavSentAt = now
        bleManager?.sendRaw(payload)
        return true
    }

    /** After the watch reconnects: the current maneuver, if Maps is navigating. */
    fun pushNavigationState() {
        if (navKey != null && lastNavPayload.isNotEmpty()) bleManager?.sendRaw(lastNavPayload)
    }

    private fun appLabel(pkg: String): String = runCatching {
        packageManager.getApplicationLabel(packageManager.getApplicationInfo(pkg, 0)).toString()
    }.getOrElse { pkg.substringAfterLast('.') }

    // ---- Incoming calls ---------------------------------------------------------
    // A ringing call is an ongoing CATEGORY_CALL notification, which the normal
    // path drops. Calls go to the watch as CALL|1|caller|app whatever the app
    // list says (every phone has its own dialer package), CALL|0 once over.

    /** True if [sbn] is a call notification; those never go out as normal ones. */
    private fun handleCall(sbn: StatusBarNotification): Boolean {
        val n = sbn.notification
        if (n.category != Notification.CATEGORY_CALL) return false
        if (isIncomingCall(n)) {
            if (activeCall?.key == sbn.key) return true  // same call, re-posted
            if (isDndActive()) {
                Log.d(TAG, "Call during DND window, not shown")
                return true
            }
            activeCall = sbn
            val caller = callerName(n)
            val app = appLabel(sbn.packageName)
            Log.d(TAG, "Incoming call: $caller ($app)")
            bleManager?.sendCall(caller, app)
        } else if (activeCall?.key == sbn.key && isAnsweredOrOngoing(n)) {
            endCall()  // answered: the same notification clearly became an active call
        }
        return true
    }

    private fun isIncomingCall(n: Notification): Boolean {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S && n.extras.containsKey(Notification.EXTRA_CALL_TYPE)) {
            return n.extras.getInt(Notification.EXTRA_CALL_TYPE) == Notification.CallStyle.CALL_TYPE_INCOMING
        }
        return n.fullScreenIntent != null  // older dialers: only the ringing screen is full-screen
    }

    /**
     * Returns true only when the notification has *positively* transitioned to
     * an answered or screened call — not just because incoming extras are absent.
     *
     * On Android 12+ we trust [Notification.EXTRA_CALL_TYPE] explicitly.
     * On older versions we require both [Notification.FLAG_ONGOING_EVENT] (the
     * call is active) and the absence of a fullScreenIntent (the ringing UI is
     * gone), to avoid false positives during the brief window between re-posts
     * where extras haven't been populated yet.
     */
    private fun isAnsweredOrOngoing(n: Notification): Boolean {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S && n.extras.containsKey(Notification.EXTRA_CALL_TYPE)) {
            val type = n.extras.getInt(Notification.EXTRA_CALL_TYPE)
            return type == Notification.CallStyle.CALL_TYPE_ONGOING ||
                   type == Notification.CallStyle.CALL_TYPE_SCREENING
        }
        // Pre-12 fallback: an answered call becomes an ongoing notification
        // without a full-screen intent.
        return n.flags and Notification.FLAG_ONGOING_EVENT != 0 && n.fullScreenIntent == null
    }

    private fun callerName(n: Notification): String {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            val person: Person? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                n.extras.getParcelable(Notification.EXTRA_CALL_PERSON, Person::class.java)
            } else {
                @Suppress("DEPRECATION") n.extras.getParcelable<Person>(Notification.EXTRA_CALL_PERSON)
            }
            val name = person?.name?.toString().orEmpty()
            if (name.isNotBlank()) return clean(name)
        }
        val title = n.extras.getCharSequence(Notification.EXTRA_TITLE)?.toString().orEmpty()
        return clean(title).ifBlank { "Unknown caller" }
    }

    private fun endCall() {
        activeCall = null
        bleManager?.sendCallEnded()
    }

    /** The watch asked to decline (bottom button held on its call screen): press
     *  the call notification's own Decline / Reject / Hang up action. */
    fun declineActiveCall() {
        val call = activeCall ?: return
        val n = call.notification
        val actions = n.actions ?: return
        val words = listOf("decline", "reject", "dismiss", "hang up", "end call")
        val byTitle = actions.firstOrNull { a ->
            val title = a.title?.toString()?.lowercase().orEmpty()
            words.any { title.contains(it) }
        }
        // CallStyle (Android 12+) always puts Decline first, in any language.
        val callStyleIncoming = Build.VERSION.SDK_INT >= Build.VERSION_CODES.S &&
            n.extras.getInt(Notification.EXTRA_CALL_TYPE) == Notification.CallStyle.CALL_TYPE_INCOMING
        val action = byTitle ?: if (callStyleIncoming) actions.firstOrNull() else null
        if (action == null) {
            Log.w(TAG, "No decline action on the ${call.packageName} call notification")
            return
        }
        runCatching { action.actionIntent.send() }
            .onFailure { Log.w(TAG, "Decline failed", it) }
    }

    override fun onDestroy() {
        super.onDestroy()
        if (instance === this) instance = null
        serviceScope.cancel()
    }
}

/** Emoji → ":alias:" text (the watch font only has Latin-1), capped length. */
private fun clean(s: String): String {
    var out = EmojiParser.parseToAliases(s)
    if (out.length > 200) out = out.take(200)
    return out
}

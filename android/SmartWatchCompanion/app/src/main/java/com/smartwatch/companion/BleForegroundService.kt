package com.smartwatch.companion

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.database.ContentObserver
import android.os.BatteryManager
import android.os.Build
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.provider.CalendarContract
import android.util.Log
import androidx.core.app.NotificationCompat
import androidx.core.content.ContextCompat
import kotlinx.coroutines.CoroutineExceptionHandler
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.withTimeoutOrNull
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.isActive
import kotlinx.coroutines.ensureActive
import kotlinx.coroutines.withContext
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.coroutines.coroutineContext

/**
 * Keeps the BLE link to the watch alive and makes the phone the watch's data
 * source: time, weather, settings, phone battery and media state are pushed on
 * every connect and kept fresh while connected. Also executes the commands the
 * watch sends back (media keys, remote camera, find my phone, steps).
 */
class BleForegroundService : Service() {

    companion object {
        const val CHANNEL_ID = "ble_service_channel"
        const val NOTIFICATION_ID = 1
        const val ACTION_FORCE_RESCAN = "ACTION_FORCE_RESCAN"
        const val ACTION_CONNECT_BONDED = "ACTION_CONNECT_BONDED"
        const val ACTION_STOP_RING = "ACTION_STOP_RING"
        private const val TAG = "BleFgSvc"

        private const val WEATHER_REFRESH_MS = 30 * 60_000L     // while connected
        private const val WEATHER_MAX_AGE_ON_CONNECT_MS = 20 * 60_000L
        private const val TIME_RESYNC_MS = 6 * 60 * 60_000L
        private const val CONFIG_DEBOUNCE_MS = 700L

        var bleManager: WatchBleManager? = null
            private set

        /** The running service, for "sync now" / "refresh weather" buttons. */
        @Volatile
        var instance: BleForegroundService? = null
            private set

        var connectionStateCallback: ((String) -> Unit)? = null
        var connectionDetailCallback: ((String) -> Unit)? = null
        var rssiCallback: ((Int) -> Unit)? = null
        var lastNotifCallback: ((String, String) -> Unit)? = null
    }

    private val batteryReceiver = BatterySyncReceiver()
    private val btStateReceiver = BluetoothStateReceiver()
    private val timeReceiver = object : BroadcastReceiver() {
        override fun onReceive(context: Context, intent: Intent) {
            Log.d(TAG, "Time/zone changed — pushing TIME")
            pushTime()
            serviceScope.launch { pushAgenda() }
        }
    }

    // A failed DataStore read or network call must never take the app down.
    private val errorHandler = CoroutineExceptionHandler { _, e -> Log.e(TAG, "Background task failed", e) }
    private val serviceScope = CoroutineScope(Dispatchers.IO + SupervisorJob() + errorHandler)
    private var rssiJob: Job? = null
    private var periodicJob: Job? = null
    private var agendaPeriodicJob: Job? = null
    private val agendaMutex = Mutex()
    private val agendaCache = arrayOfNulls<AgendaModel.Day>(2)
    private data class AgendaSelection(var cursor: Int = 0, var identity: Long = 0, var start: Long = 0)
    private val agendaSelection = arrayOf(AgendaSelection(65535), AgendaSelection())
    private val agendaId = java.util.concurrent.atomic.AtomicLong(System.currentTimeMillis() and 0x3fffffffL)
    @Volatile private var brightnessRevision: Long? = null
    @Volatile private var brightnessReady: CompletableDeferred<Unit>? = null
    private val brightnessMutex = Mutex()
    private val weatherMutex = Mutex()
    private lateinit var settingsManager: SettingsManager

    // Calendar changes reach the watch's Agenda page within a couple of seconds.
    private var agendaJob: Job? = null
    private var calendarObserverRegistered = false
    private val calendarObserver = object : ContentObserver(Handler(Looper.getMainLooper())) {
        override fun onChange(selfChange: Boolean) {
            agendaJob?.cancel()
            agendaJob = serviceScope.launch {
                delay(2_000L)  // a sync usually changes many rows at once
                pushAgenda()
            }
        }
    }

    override fun onCreate() {
        super.onCreate()
        instance = this
        settingsManager = SettingsManager(this)
        createNotificationChannel()
        AppNotifications.ensureChannels(this)
        startForeground(NOTIFICATION_ID, createNotification(getString(R.string.status_starting)))

        bleManager = WatchBleManager(this).also { mgr ->
            mgr.statusListener = statusListener
            mgr.commandListener = commandListener
        }

        registerSystemReceiver(batteryReceiver, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
        registerSystemReceiver(btStateReceiver, IntentFilter().apply {
            addAction("android.bluetooth.adapter.action.STATE_CHANGED")
            addAction("android.bluetooth.device.action.BOND_STATE_CHANGED")
        })
        registerSystemReceiver(timeReceiver, IntentFilter().apply {
            addAction(Intent.ACTION_TIME_CHANGED)
            addAction(Intent.ACTION_TIMEZONE_CHANGED)
            addAction(Intent.ACTION_DATE_CHANGED)
        })

        observeSettings()
        serviceScope.launch {
            settingsManager.calendarIdsFlow.distinctUntilChanged().collectLatest { pushAgenda() }
        }
        registerCalendarObserver()
        bleManager?.startScan()
    }

    private fun registerCalendarObserver() {
        if (calendarObserverRegistered || !CalendarSync.hasPermission(this)) return
        try {
            contentResolver.registerContentObserver(CalendarContract.CONTENT_URI, true, calendarObserver)
            calendarObserverRegistered = true
        } catch (e: Exception) {
            Log.w(TAG, "Calendar observer failed: ${e.message}")
        }
    }

    private fun registerSystemReceiver(receiver: BroadcastReceiver, filter: IntentFilter) {
        try {
            ContextCompat.registerReceiver(this, receiver, filter, ContextCompat.RECEIVER_NOT_EXPORTED)
        } catch (e: Exception) {
            Log.w(TAG, "registerReceiver failed: ${e.message}")
        }
    }

    // ---- BLE status ---------------------------------------------------------

    private val statusListener = object : BleStatusListener {
        override fun onConnected(deviceName: String) {
            updateNotification("Connected to $deviceName")
            connectionStateCallback?.invoke("Connected")
            connectionDetailCallback?.invoke(deviceName)
            startRssiPolling()
            onWatchConnected()
        }

        override fun onDisconnected() {
            updateNotification("Disconnected – looking for watch")
            connectionStateCallback?.invoke("Disconnected")
            connectionDetailCallback?.invoke("Looking for your watch…")
            stopRssiPolling()
            periodicJob?.cancel()
            agendaPeriodicJob?.cancel()
            brightnessRevision = null
        }

        override fun onProtocolError(reason: String) {
            connectionDetailCallback?.invoke(reason)
            updateNotification(reason)
        }

        override fun onScanning() {
            connectionStateCallback?.invoke("Scanning")
        }

        override fun onNotificationSent(appName: String, title: String) {
            lastNotifCallback?.invoke(appName, title)
            serviceScope.launch { settingsManager.setLastNotif(appName, title) }
        }

        override fun onRssiRead(rssi: Int) {
            rssiCallback?.invoke(rssi)
            serviceScope.launch { settingsManager.setLastRssi(rssi) }
        }
    }

    // ---- Watch → phone commands ----------------------------------------------

    private val commandListener = object : WatchCommandListener {
        override fun onWatchCommand(cmd: Int, payload: ByteArray) {
            val ctx = this@BleForegroundService
            when (cmd) {
                WatchProtocol.Cmd.PLAY_PAUSE, WatchProtocol.Cmd.NEXT_TRACK ->
                    NotificationService.instance?.onMediaCommand(cmd)
                        ?: Log.w(TAG, "Media key ignored — notification access is off")
                WatchProtocol.Cmd.OPEN_CAMERA -> CameraRemote.open(ctx)
                WatchProtocol.Cmd.SHUTTER -> CameraRemote.shutter(ctx)
                WatchProtocol.Cmd.RING_PHONE -> PhoneRinger.start(ctx)
                WatchProtocol.Cmd.STOP_RING -> PhoneRinger.stop(ctx)
                WatchProtocol.Cmd.DECLINE_CALL ->
                    NotificationService.instance?.declineActiveCall()
                        ?: Log.w(TAG, "Decline ignored — notification access is off")
                WatchProtocol.Cmd.BATTERY -> if (payload.size >= 2) {
                    val pct = payload[1].toInt() and 0xFF
                    val charging = payload.size >= 3 && payload[2].toInt() != 0
                    serviceScope.launch {
                        settingsManager.setWatchBattery(pct, charging)
                        settingsManager.recordWatchBattery(pct, System.currentTimeMillis())
                    }
                }
                WatchProtocol.Cmd.STEPS -> {
                    val steps = WatchProtocol.readUInt32LE(payload, 1)
                    if (steps >= 0) serviceScope.launch {
                        settingsManager.setWatchSteps(steps.coerceAtMost(Int.MAX_VALUE.toLong()).toInt(), today())
                        HealthStepSync.sync(ctx)
                    }
                }
                WatchProtocol.Cmd.SYNC_REQUEST -> {
                    pushTime()
                    serviceScope.launch {
                        pushAgenda()
                        refreshWeather(force = true)
                    }
                }
                WatchProtocol.Cmd.AGENDA_WINDOW -> if (payload.size >= 4) {
                    val day = payload[1].toInt() and 255
                    val cursor = (payload[2].toInt() and 255) or ((payload[3].toInt() and 255) shl 8)
                    val identity = if (payload.size >= 12) WatchProtocol.readUInt32LE(payload, 4) else 0
                    val start = if (payload.size >= 12) WatchProtocol.readUInt32LE(payload, 8) else 0
                    val fetch = payload.size < 13 || payload[12].toInt() != 0
                    if (day in 0..1) serviceScope.launch {
                        agendaMutex.withLock { agendaSelection[day] = AgendaSelection(cursor, identity, start) }
                        if (fetch) pushAgenda(force = false, onlyDay = day)
                    }
                }
                WatchProtocol.Cmd.BRIGHTNESS -> if (payload.size >= 8) {
                    val revision = WatchProtocol.readUInt32LE(payload, 4)
                    brightnessRevision = revision
                    serviceScope.launch {
                        brightnessMutex.withLock {
                            if (brightnessRevision != revision) return@withLock
                            if (payload[3].toInt() != 0) settingsManager.acceptWatchBrightness(payload[1].toInt() and 255, payload[2].toInt() != 0)
                            pushBrightness(settingsManager.watchSettingsFlow.first())
                            brightnessReady?.complete(Unit)
                        }
                    }
                }
                WatchProtocol.Cmd.WATCHFACE -> if (payload.size >= 2) {
                    val wf = payload[1].toInt() and 0xFF
                    serviceScope.launch { settingsManager.setWatchfaceStyle(wf) }
                }
                else -> Log.d(TAG, "Unknown watch command $cmd")
            }
        }
    }

    // ---- Phone → watch sync ------------------------------------------------------

    /** Everything the watch needs right after (re)connecting. */
    private fun onWatchConnected() {
        serviceScope.launch {
            delay(600)  // let notifications subscription settle
            pushTime()
            if (bleManager?.supportsBrightness == true) {
                val ready = CompletableDeferred<Unit>(); brightnessReady = ready
                bleManager?.sendRaw("BGET")
                withTimeoutOrNull(2500) { ready.await() }
            }
            pushConfig()
            pushPhoneBattery()
            pushCachedWeather()
            NotificationService.instance?.pushMediaState(force = true)
            withContext(Dispatchers.Main) { NotificationService.instance?.pushNavigationState() }
            NotificationService.instance?.pushCallState()
            registerCalendarObserver()  // the permission may have come since
            pushAgenda()
            bleManager?.sendCommand(WatchProtocol.TAG_REQUEST)  // steps + watchface back
            bleManager?.sendHeldNotifications()  // after TIME, so they get real timestamps
            val age = System.currentTimeMillis() - settingsManager.weatherCacheTimeFlow.first()
            if (age > WEATHER_MAX_AGE_ON_CONNECT_MS) refreshWeather(force = true)
        }
        agendaPeriodicJob?.cancel()
        agendaPeriodicJob = serviceScope.launch {
            while (isActive) {
                delay(5 * 60_000L)
                withContext(Dispatchers.Main) { NotificationService.instance?.pushNavigationState() }
                pushTime()
                pushAgenda()
            }
        }
        periodicJob?.cancel()
        periodicJob = serviceScope.launch {
            var lastTimeSync = System.currentTimeMillis()
            while (isActive) {
                delay(WEATHER_REFRESH_MS)
                refreshWeather(force = true)
                pushAgenda()
                if (System.currentTimeMillis() - lastTimeSync >= TIME_RESYNC_MS) {
                    pushTime()
                    lastTimeSync = System.currentTimeMillis()
                }
            }
        }
    }

    fun pushTime() {
        bleManager?.sendRaw(WatchProtocol.time())
    }

    private suspend fun pushConfig() {
        val s = settingsManager.watchSettingsFlow.first()
        pushSettings(s)
    }
    private fun pushBrightness(s: WatchSettings) {
        if (bleManager?.supportsBrightness == true) {
            val revision = brightnessRevision
            if (revision == null) bleManager?.sendRaw("BGET")
            else bleManager?.sendRaw("BRIGHT|$revision|${s.brightness}|${if (s.autoBrightness) 1 else 0}")
        }
    }
    private fun pushSettings(s: WatchSettings) {
        pushBrightness(s)
        bleManager?.sendRaw(WatchProtocol.config(s, managedBrightness = bleManager?.supportsBrightness == true))
    }

    /** Full local days, committed on the watch only after all window items arrive. */
    private suspend fun pushAgenda(force: Boolean = true, onlyDay: Int? = null) {
        val manager = bleManager ?: return
        if (!manager.isReady) return
        if (!manager.supportsAgenda) {
            if (CalendarSync.hasPermission(this)) CalendarSync.messages(this, settingsManager.calendarIdsFlow.first()).forEach(manager::sendRaw)
            return
        }
        agendaMutex.withLock {
            val selected = settingsManager.calendarIdsFlow.first()
            for (day in (if (onlyDay == null) listOf(0, 1) else listOf(onlyDay))) {
                val date = java.time.LocalDate.now().plusDays(day.toLong())
                val old = agendaCache[day]
                val dayChanged = old != null && (old.date != date || old.zone != java.time.ZoneId.systemDefault())
                if (dayChanged) agendaSelection[day] = AgendaSelection(if (day == 0) 65535 else 0)
                val data = if (force || old == null || dayChanged || old.status != 0 || !CalendarSync.hasPermission(this))
                    CalendarSync.loadDay(this, day, selected).also { agendaCache[day] = it } else old
                coroutineContext.ensureActive() // a superseded provider query must not enqueue an older snapshot
                val selection = agendaSelection[day]
                val id = agendaId.incrementAndGet() and 0x7fffffffL
                manager.sendAgendaWindow(day, data.messages(id, day, selection.cursor, selection.identity, selection.start))
            }
        }
    }

    /** The app just got calendar access: start watching and send it now. */
    fun syncAgenda() {
        registerCalendarObserver()
        serviceScope.launch { pushAgenda() }
    }

    private fun pushPhoneBattery() {
        val bm = getSystemService(BatteryManager::class.java) ?: return
        val pct = bm.getIntProperty(BatteryManager.BATTERY_PROPERTY_CAPACITY)
        if (pct in 0..100) bleManager?.sendRaw(WatchProtocol.phoneBattery(pct, bm.isCharging))
    }

    private suspend fun pushCachedWeather() {
        val msg = settingsManager.weatherCacheFlow.first()
        if (msg.isNotEmpty()) bleManager?.sendRaw(msg)
    }

    /**
     * Fetch weather for the saved location, cache it and push it to the watch.
     * Returns true if fresh weather was obtained.
     */
    suspend fun refreshWeather(force: Boolean): Boolean = weatherMutex.withLock {
        if (!force) {
            val age = System.currentTimeMillis() - settingsManager.weatherCacheTimeFlow.first()
            if (age < WEATHER_MAX_AGE_ON_CONNECT_MS) {
                pushCachedWeather()
                return@withLock true
            }
        }
        val s = settingsManager.watchSettingsFlow.first()
        val w = WeatherRepository.fetch(this, s.lat, s.lon)
        if (w == null) {
            pushCachedWeather()  // at least clear the watch's "Updating…"
            return@withLock false
        }
        val msg = w.toWatchMessage()
        settingsManager.setWeatherCache(msg, w.fetchedAtMs)
        bleManager?.sendRaw(msg)
        Log.d(TAG, "Weather pushed: $msg")
        true
    }

    /** "Sync all" button: re-send everything now. */
    fun fullSync() {
        if (bleManager?.isReady != true) return
        onWatchConnected()
    }

    /** Push settings to the watch whenever they change (debounced), and fetch
     *  new weather when the location changes. */
    private fun observeSettings() {
        serviceScope.launch {
            var lastSeen: WatchSettings? = null
            // collectLatest cancels the pending push when a newer value arrives,
            // so dragging a slider sends one CONFIG, not one per step.
            settingsManager.watchSettingsFlow.distinctUntilChanged().collectLatest { s ->
                val prev = lastSeen
                if (prev == null) {  // initial value — onWatchConnected pushes it
                    lastSeen = s
                    return@collectLatest
                }
                delay(CONFIG_DEBOUNCE_MS)
                lastSeen = s
                val locationChanged = prev.lat != s.lat || prev.lon != s.lon
                if (bleManager?.isReady == true) {
                    pushSettings(s)
                    if (locationChanged) refreshWeather(force = true)
                } else if (locationChanged) {
                    // Mark the cache stale so the next connect fetches the new place.
                    settingsManager.setWeatherCache(settingsManager.weatherCacheFlow.first(), 0L)
                }
            }
        }
    }

    private fun today(): String = SimpleDateFormat("yyyy-MM-dd", Locale.US).format(Date())

    // ---- Service plumbing -----------------------------------------------------

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_FORCE_RESCAN -> bleManager?.forceRescan()
            ACTION_CONNECT_BONDED -> bleManager?.connectToBonded()
            ACTION_STOP_RING -> PhoneRinger.stop(this)
        }
        return START_STICKY
    }

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onDestroy() {
        super.onDestroy()
        stopRssiPolling()
        periodicJob?.cancel()
        agendaPeriodicJob?.cancel()
        serviceScope.cancel()
        try { unregisterReceiver(batteryReceiver) } catch (_: Exception) { }
        try { unregisterReceiver(btStateReceiver) } catch (_: Exception) { }
        try { unregisterReceiver(timeReceiver) } catch (_: Exception) { }
        if (calendarObserverRegistered) {
            try { contentResolver.unregisterContentObserver(calendarObserver) } catch (_: Exception) { }
        }
        if (PhoneRinger.isRinging) PhoneRinger.stop(this)
        bleManager?.destroy()
        bleManager = null
        instance = null
        connectionStateCallback = null
        connectionDetailCallback = null
        rssiCallback = null
        lastNotifCallback = null
    }

    private fun startRssiPolling() {
        stopRssiPolling()
        // Signal strength is only shown in the app, so only poll while it's open.
        rssiJob = serviceScope.launch {
            while (isActive) {
                if (AppVisibility.isForeground) bleManager?.readRssi()
                delay(10_000L)
            }
        }
    }

    private fun stopRssiPolling() {
        rssiJob?.cancel()
        rssiJob = null
    }

    private fun createNotification(text: String): Notification {
        return NotificationCompat.Builder(this, CHANNEL_ID)
            .setContentTitle(getString(R.string.app_name))
            .setContentText(text)
            .setSmallIcon(android.R.drawable.stat_sys_data_bluetooth)
            .setPriority(NotificationCompat.PRIORITY_LOW)
            .setOngoing(true)
            .build()
    }

    private fun updateNotification(text: String) {
        try {
            val notificationManager = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
            notificationManager.notify(NOTIFICATION_ID, createNotification(text))
        } catch (_: Exception) { }
    }

    private fun createNotificationChannel() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val serviceChannel = NotificationChannel(
                CHANNEL_ID,
                "BLE Service",
                NotificationManager.IMPORTANCE_LOW
            ).apply {
                setShowBadge(false)
                enableVibration(false)
            }
            getSystemService(NotificationManager::class.java).createNotificationChannel(serviceChannel)
        }
    }
}

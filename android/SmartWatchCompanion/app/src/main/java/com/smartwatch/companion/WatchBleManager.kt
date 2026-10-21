package com.smartwatch.companion

import android.bluetooth.*
import android.bluetooth.le.*
import android.content.Context
import android.os.Build
import android.os.Handler
import android.os.Looper
import android.util.Log
import kotlinx.coroutines.*
import kotlinx.coroutines.channels.BufferOverflow
import kotlinx.coroutines.channels.Channel
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import java.util.UUID
import java.util.concurrent.atomic.AtomicInteger
import android.annotation.SuppressLint

private const val SERVICE_UUID = "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
private const val CHAR_UUID    = "beb5483e-36e1-4688-b7f5-ea07361b26a8"
private const val MEDIA_CHAR_UUID = "c0b8e722-1d54-47b2-859a-1dc4638794c4"
private const val OTA_CHAR_UUID = "b9f1c3a2-6e4d-4b8a-9f2c-1d3e5a7c9b01"
private const val CCCD_UUID = "00002902-0000-1000-8000-00805f9b34fb"
private const val DEVICE_NAME  = "Prabhav's Smartwatch"

private const val TAG = "WatchBLE"
private const val SCAN_TIMEOUT_MS = 20_000L
private const val SCAN_RESTART_DELAY_MS = 3_000L

// ---- Aggressive reconnect timings (earbuds-like) ----------------------------
// While the watch is away, one background (autoConnect) client waits for it
// the whole time, and a scan runs alongside: a hit connects directly.
// Phase 1: scan again every 10s for 2 minutes
// Phase 2: then every 30s, in low-power scan mode
private const val RECONNECT_PHASE1_INTERVAL_MS = 10_000L
private const val RECONNECT_PHASE1_DURATION_MS = 120_000L  // 2 minutes
private const val RECONNECT_PHASE2_INTERVAL_MS = 30_000L

// ---- Connection priority ----------------------------------------------------
// Both radios wake for every connection event, so the interval is the biggest
// Bluetooth cost on the watch. Bursts (the sync after connecting, a backlog of
// writes) go out at BALANCED (30-50 ms) and drop back to LOW_POWER after
// BURST_PRIORITY_HOLD_MS; once idle the watch asks for an even slower link
// itself (~0.8 s). A single notification doesn't need a faster link at all.
private const val BURST_PRIORITY_HOLD_MS = 10_000L
private const val BURST_QUEUE_DEPTH = 3

// Notifications that arrive while the watch is away or asleep (it deep-sleeps
// when not worn) are kept and sent when it reconnects. The watch keeps the
// last 5 for its Alerts page, so holding more would be wasted.
private const val HELD_NOTIF_MAX = 5
private const val HELD_NOTIF_MAX_AGE_MS = 6 * 60 * 60_000L

// autoConnect=true clients can hang forever without ever connecting, so they're
// renewed now and then; a direct connect that hangs is dropped sooner. There's
// only ever one client (connect() closes the old one first): Android caps the
// number per app, after which reconnect fails until restart. The background
// client is left alone otherwise — replacing it restarts Android's wait.
private const val AUTO_CONNECT_TIMEOUT_MS = 5 * 60_000L
private const val DIRECT_CONNECT_TIMEOUT_MS = 20_000L

// Link up → ready (MTU, services, subscribed) takes about a second. Android
// sometimes drops one of those requests without ever calling back; past this
// the link is dropped and set up again instead of waiting forever.
private const val SETUP_TIMEOUT_MS = 15_000L
private const val SETUP_RETRY_MS = 500L

// How long to wait for onCharacteristicWrite before giving up on a write.
private const val WRITE_ACK_TIMEOUT_MS = 1_500L
// Firmware update: a chunk can wait for a 4 KB flash erase; the final check
// reads the whole image back.
private const val OTA_WRITE_TIMEOUT_MS = 5_000L
private const val OTA_VERIFY_TIMEOUT_MS = 30_000L

// Serialized write queue depth — bursts beyond this drop the oldest payload.
private const val WRITE_QUEUE_CAPACITY = 32

interface BleStatusListener {
    fun onConnected(deviceName: String)
    fun onDisconnected()
    fun onScanning() {}
    fun onNotificationSent(appName: String, title: String)
    fun onRssiRead(rssi: Int)
}

/** Everything the watch sends back on the TX characteristic. */
interface WatchCommandListener {
    /** [cmd] is one of [WatchProtocol.Cmd]; [payload] is the full notification. */
    fun onWatchCommand(cmd: Int, payload: ByteArray)
}

@SuppressLint("MissingPermission")
class WatchBleManager(private val context: Context) {

    private val bluetoothAdapter: BluetoothAdapter? by lazy {
        (context.getSystemService(Context.BLUETOOTH_SERVICE) as BluetoothManager).adapter
    }

    private var scanner: BluetoothLeScanner? = null
    private var gatt: BluetoothGatt? = null
    private var writeChar: BluetoothGattCharacteristic? = null
    private var mediaChar: BluetoothGattCharacteristic? = null
    private var otaChar: BluetoothGattCharacteristic? = null   // null: firmware without OTA
    @Volatile private var negotiatedMtu = 23

    private var _isConnected = false
    val isConnected get() = _isConnected
    private var isScanning = false
    private var isAutoConnecting = false
    private var isDestroyed = false
    // Notifications that arrived while disconnected, oldest first, sent after
    // the reconnect sync (see sendHeldNotifications). Commands aren't queued:
    // the service re-pushes all state on every connect.
    private data class HeldNotification(val job: WriteJob, val atMs: Long)
    private val heldNotifications = ArrayDeque<HeldNotification>()
    private var currentDeviceAddress: String? = null
    private var lastRssi: Int? = null

    // ---- Serialized writes --------------------------------------------------
    // Only one GATT write may be in flight at a time. A single consumer coroutine
    // drains this queue so concurrent notifications can't race writeCharacteristic.
    // appName/title are set for notifications only (for the "last sent" card).
    private data class WriteJob(val payload: String, val appName: String? = null, val title: String? = null)
    private val writeQueue = Channel<WriteJob>(
        capacity = WRITE_QUEUE_CAPACITY,
        onBufferOverflow = BufferOverflow.DROP_OLDEST
    )
    private var writerJob: Job? = null
    private val queuedWrites = AtomicInteger(0)  // queued + in flight
    @Volatile private var inBurst = false

    // Completed by onCharacteristicWrite so the writer can serialize on the ack.
    @Volatile private var pendingWriteAck: CompletableDeferred<Boolean>? = null
    // One GATT write in flight, whoever writes: the message writer or a firmware update.
    private val gattWriteMutex = Mutex()
    // Firmware update: CCCD write ack and the watch's replies.
    @Volatile private var otaCccdAck: CompletableDeferred<Boolean>? = null
    @Volatile private var otaReplies: Channel<ByteArray>? = null
    @Volatile private var otaRunning = false

    // ---- Reconnect state ----------------------------------------------------
    private var disconnectTimeMs = 0L
    private var reconnectPhase = 0  // 0=not reconnecting, 1=phase1, 2=phase2

    var statusListener: BleStatusListener? = null
    var commandListener: WatchCommandListener? = null

    private val mainHandler = Handler(Looper.getMainLooper())
    private val scope = CoroutineScope(Dispatchers.IO + SupervisorJob())

    private val scanTimeoutRunnable = Runnable {
        if (isScanning) {
            Log.d(TAG, "Scan timeout reached — stopping then restarting")
            stopScanInternal()
            scheduleReconnect()
        }
    }

    // ---- Burst priority: back to low power after the burst -------------------
    private val dropPriorityRunnable = Runnable {
        inBurst = false
        if (_isConnected && gatt != null) {
            try {
                gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_LOW_POWER)
                Log.d(TAG, "Dropped to CONNECTION_PRIORITY_LOW_POWER")
            } catch (_: Exception) { }
        }
    }

    // ---- GATT client lifecycle ----------------------------------------------
    // Always close the previous client before opening a new one, and cancel any
    // pending auto-connect timeout.
    private fun closeGatt() {
        mainHandler.removeCallbacks(autoConnectTimeoutRunnable)
        mainHandler.removeCallbacks(setupTimeoutRunnable)
        try { gatt?.disconnect() } catch (_: Exception) { }
        try { gatt?.close() } catch (_: Exception) { }
        gatt = null
        writeChar = null
        mediaChar = null
        otaChar = null
    }

    private val autoConnectTimeoutRunnable = Runnable {
        if (!_isConnected && gatt != null) {
            Log.w(TAG, "Connect attempt timed out — renewing the client")
            closeGatt()
            attemptReconnect()
        }
    }

    // The link came up but setup never finished (a request Android dropped
    // without a callback). closeGatt() also drops the link, so the watch
    // advertises again; close() means no disconnect callback, so reconnect here.
    private val setupTimeoutRunnable = Runnable {
        if (!_isConnected && gatt != null) {
            Log.w(TAG, "Connection setup stalled — dropping the link and starting over")
            closeGatt()
            disconnectTimeMs = System.currentTimeMillis()
            reconnectPhase = 0
            mainHandler.removeCallbacks(reconnectRunnable)
            mainHandler.postDelayed(reconnectRunnable, 1_500L)
        }
    }

    /** Faster link for a burst of writes; drops back to LOW_POWER on its own. Main thread. */
    private fun requestBurstPriority() {
        if (!_isConnected || gatt == null) return
        if (!inBurst) {
            inBurst = true
            try {
                gatt?.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_BALANCED)
                Log.d(TAG, "Requested CONNECTION_PRIORITY_BALANCED for a burst")
            } catch (_: Exception) { }
        }
        mainHandler.removeCallbacks(dropPriorityRunnable)
        mainHandler.postDelayed(dropPriorityRunnable, BURST_PRIORITY_HOLD_MS)
    }

    // ---- Reconnect scheduler ------------------------------------------------

    private val reconnectRunnable = Runnable { attemptReconnect() }

    private fun scheduleReconnect() {
        if (isDestroyed || _isConnected) return

        val elapsed = System.currentTimeMillis() - disconnectTimeMs
        val delay: Long

        if (elapsed < RECONNECT_PHASE1_DURATION_MS) {
            // Phase 1: aggressive bonded reconnect every 10s
            reconnectPhase = 1
            delay = RECONNECT_PHASE1_INTERVAL_MS
            Log.d(TAG, "Reconnect Phase 1: scheduling retry in ${delay}ms (elapsed=${elapsed}ms)")
        } else {
            // Phase 2: periodic scan every 30s
            reconnectPhase = 2
            delay = RECONNECT_PHASE2_INTERVAL_MS
            Log.d(TAG, "Reconnect Phase 2: scheduling scan in ${delay}ms (elapsed=${elapsed}ms)")
        }

        mainHandler.removeCallbacks(reconnectRunnable)
        mainHandler.postDelayed(reconnectRunnable, delay)
    }

    private fun attemptReconnect() {
        if (isDestroyed || _isConnected) return

        val adapter = bluetoothAdapter
        if (adapter == null || !adapter.isEnabled) {
            Log.w(TAG, "attemptReconnect: BT adapter unavailable — will retry on BT state change")
            return
        }

        // A background client for the watch (bonded, or the address it last
        // had): Android connects it the moment the watch advertises. Once it's
        // waiting, leave it — autoConnectTimeoutRunnable renews it.
        try {
            val device = adapter.bondedDevices?.find { it.name == DEVICE_NAME }
                ?: currentDeviceAddress?.let { adapter.getRemoteDevice(it) }
            if (device != null && gatt == null) {
                Log.d(TAG, "Reconnect: waiting for ${device.address} in the background")
                currentDeviceAddress = device.address
                connect(device, true)
            }
        } catch (e: SecurityException) {
            Log.e(TAG, "Missing BLUETOOTH_CONNECT permission", e)
        } catch (e: Exception) {
            Log.e(TAG, "Error checking bonded devices", e)
        }

        // And scan: a hit connects directly, quicker than the background client.
        startScanInternal()
        scheduleReconnect()
    }

    // ---- Called by BluetoothStateReceiver when BT turns on -------------------
    fun onBluetoothEnabled() {
        if (isDestroyed || _isConnected) return
        Log.d(TAG, "Bluetooth enabled — triggering immediate reconnect")
        disconnectTimeMs = System.currentTimeMillis()  // Reset phase timer
        mainHandler.removeCallbacks(reconnectRunnable)
        mainHandler.postDelayed(reconnectRunnable, 1_500L)  // Small delay for adapter init
    }

    fun startScan() {
        if (isDestroyed) return
        val adapter = bluetoothAdapter
        if (adapter == null || !adapter.isEnabled) {
            Log.w(TAG, "startScan: BT adapter unavailable or disabled")
            return
        }
        if (isScanning || isConnected) return

        // Background client (if the watch is known) + scan, then the usual retries.
        disconnectTimeMs = System.currentTimeMillis()
        attemptReconnect()
    }

    private fun startScanInternal() {
        if (isScanning || _isConnected || isDestroyed) return

        val adapter = bluetoothAdapter
        if (adapter == null || !adapter.isEnabled) return

        scanner = adapter.bluetoothLeScanner
        if (scanner == null) {
            Log.e(TAG, "BLE scanner not available")
            return
        }

        // After the first two minutes the watch is probably asleep off-wrist
        // (it deep-sleeps when not worn), which can last all night: scan in
        // Android's low-power mode then. The watch advertises every 100 ms for
        // a minute after waking, so it's still found within seconds.
        val settings = ScanSettings.Builder()
            .setScanMode(
                if (reconnectPhase == 2) ScanSettings.SCAN_MODE_LOW_POWER
                else ScanSettings.SCAN_MODE_LOW_LATENCY
            )
            .build()
        // Filtered scans keep running with the screen off; unfiltered ones are
        // paused by Android 8.1+, which stalled reconnects in your pocket.
        val filters = listOf(
            ScanFilter.Builder().setServiceUuid(android.os.ParcelUuid(UUID.fromString(SERVICE_UUID))).build(),
            ScanFilter.Builder().setDeviceName(DEVICE_NAME).build()
        )

        Log.d(TAG, "Starting BLE scan for $DEVICE_NAME...")
        isScanning = true
        mainHandler.post { statusListener?.onScanning() }
        try {
            scanner?.startScan(filters, settings, scanCallback)
        } catch (e: SecurityException) {
            Log.e(TAG, "SecurityException starting scan", e)
            isScanning = false
            return
        } catch (e: Exception) {
            Log.e(TAG, "Exception starting scan", e)
            isScanning = false
            return
        }

        mainHandler.removeCallbacks(scanTimeoutRunnable)
        mainHandler.postDelayed(scanTimeoutRunnable, SCAN_TIMEOUT_MS)
    }

    fun forceRescan() {
        Log.d(TAG, "Force rescan requested")
        mainHandler.removeCallbacksAndMessages(null)
        if (isScanning) stopScanInternal()
        if (_isConnected) {
            closeGatt()
            _isConnected = false
            mainHandler.post { statusListener?.onDisconnected() }
        } else {
            closeGatt()
        }
        disconnectTimeMs = System.currentTimeMillis()
        reconnectPhase = 0
        mainHandler.postDelayed(reconnectRunnable, 500L)
    }

    /** The app's Connect button: start over now, background client + a fast scan. */
    fun connectToBonded() {
        val adapter = bluetoothAdapter
        if (adapter == null || !adapter.isEnabled) return
        Log.d(TAG, "Manual connect")
        forceRescan()
    }

    private fun stopScanInternal() {
        isScanning = false
        try {
            scanner?.stopScan(scanCallback)
        } catch (e: SecurityException) {
            Log.e(TAG, "SecurityException stopping scan", e)
        } catch (e: Exception) {
            Log.e(TAG, "Exception stopping scan", e)
        }
        mainHandler.removeCallbacks(scanTimeoutRunnable)
        Log.d(TAG, "BLE scan stopped")
    }

    fun stopScan() {
        stopScanInternal()
    }

    private val scanCallback = object : ScanCallback() {
        override fun onScanResult(callbackType: Int, result: ScanResult) {
            val name = result.device.name ?: ""
            val matchesName = name == DEVICE_NAME
            val matchesUuid = result.scanRecord?.serviceUuids
                ?.contains(android.os.ParcelUuid(UUID.fromString(SERVICE_UUID))) == true
            if (matchesName || matchesUuid) {
                Log.d(TAG, "Found watch: ${result.device.address} (rssi=${result.rssi})")
                lastRssi = result.rssi
                stopScanInternal()
                currentDeviceAddress = result.device.address
                connect(result.device, false)
            }
        }
        override fun onScanFailed(errorCode: Int) {
            Log.e(TAG, "Scan failed: $errorCode")
            isScanning = false
            scheduleReconnect()
        }
    }

    private fun connect(device: BluetoothDevice, autoConnect: Boolean) {
        Log.d(TAG, "Connecting to ${device.address} (autoConnect=$autoConnect)...")
        isAutoConnecting = autoConnect

        // Close any previous client first — leaking clients exhausts Android's
        // per-app GATT limit and permanently breaks reconnection.
        closeGatt()

        try {
            gatt = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
                device.connectGatt(context, autoConnect, gattCallback, BluetoothDevice.TRANSPORT_LE)
            } else {
                device.connectGatt(context, autoConnect, gattCallback)
            }
        } catch (e: SecurityException) {
            Log.e(TAG, "SecurityException during connect", e)
            scheduleReconnect()
            return
        } catch (e: Exception) {
            Log.e(TAG, "Exception during connect", e)
            scheduleReconnect()
            return
        }

        // Neither kind of attempt may linger forever; bound their lifetime.
        mainHandler.removeCallbacks(autoConnectTimeoutRunnable)
        mainHandler.postDelayed(
            autoConnectTimeoutRunnable,
            if (autoConnect) AUTO_CONNECT_TIMEOUT_MS else DIRECT_CONNECT_TIMEOUT_MS
        )
    }

    /** Ask for service discovery; Android refuses while busy, so retry once shortly. */
    private fun discoverServicesOrRetry(gatt: BluetoothGatt) {
        val started = try { gatt.discoverServices() } catch (e: Exception) {
            Log.e(TAG, "discoverServices failed", e)
            false
        }
        if (!started) {
            Log.w(TAG, "discoverServices refused — retrying")
            mainHandler.postDelayed({
                if (this.gatt === gatt && !_isConnected) {
                    try { gatt.discoverServices() } catch (_: Exception) { }  // else the setup timeout
                }
            }, SETUP_RETRY_MS)
        }
    }

    /** Subscribe to the watch's command characteristic; true if Android took the request. */
    private fun subscribeCommands(gatt: BluetoothGatt, mc: BluetoothGattCharacteristic): Boolean {
        gatt.setCharacteristicNotification(mc, true)
        val descriptor = mc.getDescriptor(UUID.fromString(CCCD_UUID)) ?: return false
        return if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            gatt.writeDescriptor(descriptor, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) ==
                BluetoothStatusCodes.SUCCESS
        } else {
            @Suppress("DEPRECATION")
            descriptor.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
            @Suppress("DEPRECATION")
            gatt.writeDescriptor(descriptor)
        }
    }

    private val gattCallback = object : BluetoothGattCallback() {
        override fun onConnectionStateChange(gatt: BluetoothGatt, status: Int, newState: Int) {
            when (newState) {
                BluetoothProfile.STATE_CONNECTED -> {
                    // Ignore callbacks from a client we've already superseded.
                    if (this@WatchBleManager.gatt !== gatt) {
                        Log.d(TAG, "Ignoring connect from stale GATT client")
                        try { gatt.close() } catch (_: Exception) { }
                        return
                    }
                    mainHandler.removeCallbacks(autoConnectTimeoutRunnable)
                    Log.d(TAG, "GATT connected (status=$status)")
                    if (status != BluetoothGatt.GATT_SUCCESS) {
                        Log.w(TAG, "Connected with non-success status $status, still proceeding")
                    }
                    // Cancel any pending reconnect attempts
                    mainHandler.removeCallbacks(reconnectRunnable)
                    reconnectPhase = 0
                    if (isScanning) stopScanInternal()
                    mainHandler.removeCallbacks(setupTimeoutRunnable)
                    mainHandler.postDelayed(setupTimeoutRunnable, SETUP_TIMEOUT_MS)

                    try {
                        val refreshMethod = gatt.javaClass.getMethod("refresh")
                        val success = refreshMethod.invoke(gatt) as Boolean
                        Log.d(TAG, "GATT cache refresh: $success")
                    } catch (_: Exception) { }
                    // Refused (busy) means no onMtuChanged either: go on without it.
                    val mtuRequested = try { gatt.requestMtu(247) } catch (e: Exception) {
                        Log.e(TAG, "requestMtu failed", e)
                        false
                    }
                    if (!mtuRequested) discoverServicesOrRetry(gatt)
                }
                BluetoothProfile.STATE_DISCONNECTED -> {
                    // A superseded client must not clear the field, cancel the new
                    // client's timers, or kick off a reconnect cycle.
                    if (this@WatchBleManager.gatt !== gatt) {
                        Log.d(TAG, "Ignoring disconnect from stale GATT client")
                        try { gatt.close() } catch (_: Exception) { }
                        return
                    }
                    Log.d(TAG, "GATT disconnected (status=$status)")
                    val wasConnected = _isConnected
                    _isConnected = false
                    writeChar = null
                    mediaChar = null
                    inBurst = false
                    queuedWrites.set(0)  // whatever is queued now fails fast
                    mainHandler.removeCallbacks(dropPriorityRunnable)
                    mainHandler.removeCallbacks(autoConnectTimeoutRunnable)
                    mainHandler.removeCallbacks(setupTimeoutRunnable)
                    // Fail any in-flight write that will never be acked.
                    pendingWriteAck?.complete(false)
                    pendingWriteAck = null

                    if (wasConnected) {
                        mainHandler.post { statusListener?.onDisconnected() }
                    }

                    try { gatt.close() } catch (_: Exception) { }
                    this@WatchBleManager.gatt = null

                    if (isDestroyed) return

                    // Start aggressive reconnect cycle
                    disconnectTimeMs = System.currentTimeMillis()
                    reconnectPhase = 0

                    // Immediate first attempt for bonded devices
                    val bondState = try { gatt.device.bondState } catch (_: Exception) { BluetoothDevice.BOND_NONE }
                    if (bondState == BluetoothDevice.BOND_BONDED) {
                        Log.d(TAG, "Bonded device disconnected — starting aggressive reconnect")
                        mainHandler.postDelayed(reconnectRunnable, 1_500L)
                    } else {
                        Log.d(TAG, "Unbonded disconnect — starting scan-based reconnect")
                        mainHandler.postDelayed(reconnectRunnable, SCAN_RESTART_DELAY_MS)
                    }
                }
            }
        }

        override fun onMtuChanged(gatt: BluetoothGatt, mtu: Int, status: Int) {
            Log.d(TAG, "MTU changed to $mtu (status=$status)")
            if (status == BluetoothGatt.GATT_SUCCESS) negotiatedMtu = mtu
            discoverServicesOrRetry(gatt)
        }

        override fun onServicesDiscovered(gatt: BluetoothGatt, status: Int) {
            if (status != BluetoothGatt.GATT_SUCCESS) {
                Log.e(TAG, "Service discovery failed: $status")
                gatt.disconnect()
                return
            }
            val service = gatt.getService(UUID.fromString(SERVICE_UUID))
            if (service == null) {
                Log.e(TAG, "Watch service UUID not found")
                gatt.disconnect()
                return
            }
            writeChar = service.getCharacteristic(UUID.fromString(CHAR_UUID))
            if (writeChar == null) {
                Log.e(TAG, "Write characteristic not found")
                gatt.disconnect()
                return
            }
            otaChar = service.getCharacteristic(UUID.fromString(OTA_CHAR_UUID))
            val mc = service.getCharacteristic(UUID.fromString(MEDIA_CHAR_UUID))
            mediaChar = mc
            if (mc != null && mc.getDescriptor(UUID.fromString(CCCD_UUID)) != null) {
                // Ready once the subscription is acked (onDescriptorWrite). A
                // request Android refuses gets one retry, then the setup timeout.
                val sent = try { subscribeCommands(gatt, mc) } catch (e: Exception) {
                    Log.e(TAG, "Error setting up media char", e)
                    false
                }
                if (!sent) {
                    Log.w(TAG, "Subscribe refused — retrying")
                    mainHandler.postDelayed({
                        if (this@WatchBleManager.gatt === gatt && !_isConnected) {
                            try { subscribeCommands(gatt, mc) } catch (_: Exception) { }
                        }
                    }, SETUP_RETRY_MS)
                }
                return
            }
            markConnectionReady(gatt)
        }

        override fun onDescriptorWrite(
            gatt: BluetoothGatt,
            descriptor: BluetoothGattDescriptor,
            status: Int
        ) {
            val cccdUuid = UUID.fromString(CCCD_UUID)
            if (descriptor.uuid != cccdUuid) return
            if (descriptor.characteristic.uuid == UUID.fromString(OTA_CHAR_UUID)) {
                otaCccdAck?.complete(status == BluetoothGatt.GATT_SUCCESS)  // firmware update
            } else {
                markConnectionReady(gatt)
            }
        }

        override fun onReadRemoteRssi(gatt: BluetoothGatt, rssi: Int, status: Int) {
            if (status == BluetoothGatt.GATT_SUCCESS) {
                lastRssi = rssi
                mainHandler.post { statusListener?.onRssiRead(rssi) }
            }
        }

        override fun onCharacteristicWrite(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            status: Int
        ) {
            val ack = pendingWriteAck
            pendingWriteAck = null
            if (status != BluetoothGatt.GATT_SUCCESS) {
                Log.w(TAG, "Write failed status=$status")
            }
            ack?.complete(status == BluetoothGatt.GATT_SUCCESS)
        }

        @Deprecated("Deprecated in Java")
        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic
        ) {
            handleCharacteristicChanged(characteristic, characteristic.value)
        }

        override fun onCharacteristicChanged(
            gatt: BluetoothGatt,
            characteristic: BluetoothGattCharacteristic,
            value: ByteArray
        ) {
            handleCharacteristicChanged(characteristic, value)
        }

        private fun handleCharacteristicChanged(characteristic: BluetoothGattCharacteristic, value: ByteArray) {
            if (characteristic.uuid == UUID.fromString(OTA_CHAR_UUID)) {
                otaReplies?.trySend(value.copyOf())
                return
            }
            if (characteristic.uuid == UUID.fromString(MEDIA_CHAR_UUID) && value.isNotEmpty()) {
                val cmd = value[0].toInt() and 0xFF
                val copy = value.copyOf()
                Log.d(TAG, "Watch command $cmd (${value.size} bytes)")
                mainHandler.post { commandListener?.onWatchCommand(cmd, copy) }
            }
        }
    }

    private fun markConnectionReady(gatt: BluetoothGatt) {
        if (this.gatt !== gatt || _isConnected) return   // stale client, or a repeated ack
        _isConnected = true
        mainHandler.removeCallbacks(autoConnectTimeoutRunnable)
        mainHandler.removeCallbacks(setupTimeoutRunnable)
        isAutoConnecting = try {
            gatt.device.bondState == BluetoothDevice.BOND_BONDED
        } catch (_: Exception) { isAutoConnecting }

        // Clear reconnect state
        reconnectPhase = 0
        mainHandler.removeCallbacks(reconnectRunnable)

        val deviceName = try { gatt.device.name } catch (_: Exception) { null }
            ?: currentDeviceAddress
            ?: "Watch"

        Log.d(TAG, "Watch ready: $deviceName")
        mainHandler.post { statusListener?.onConnected(deviceName) }

        // The service pushes time, settings, weather… right away: one burst.
        mainHandler.post { requestBurstPriority() }

        try { gatt.readRemoteRssi() } catch (_: Exception) { }
    }

    /** Deliver what arrived while the watch was away. Call after the connect
     *  sync, so the watch already has the time to stamp them with. */
    fun sendHeldNotifications() {
        if (!isReady) return
        val cutoff = System.currentTimeMillis() - HELD_NOTIF_MAX_AGE_MS
        val held = synchronized(heldNotifications) {
            heldNotifications.filter { it.atMs >= cutoff }.also { heldNotifications.clear() }
        }
        if (held.isNotEmpty()) Log.d(TAG, "Sending ${held.size} held notification(s)")
        held.forEach { enqueueWrite(it.job) }
    }

    fun readRssi() {
        if (_isConnected) {
            try { gatt?.readRemoteRssi() } catch (_: Exception) { }
        }
    }

    fun getLastRssi(): Int? = lastRssi

    val isReady: Boolean get() = _isConnected && writeChar != null && gatt != null

    /** A phone notification for the watch popup ("NOTIF|app|text"). Kept and
     *  delivered on reconnect if the watch is out of range. */
    fun sendNotification(appName: String, text: String) {
        val job = WriteJob(WatchProtocol.notification(appName, text), appName, text)
        if (!isReady) {
            Log.d(TAG, "Not connected — holding notification from $appName")
            synchronized(heldNotifications) {
                heldNotifications.addLast(HeldNotification(job, System.currentTimeMillis()))
                while (heldNotifications.size > HELD_NOTIF_MAX) heldNotifications.removeFirst()
            }
            return
        }
        enqueueWrite(job)
    }

    /** An incoming call. Unlike notifications it isn't held while the watch is
     *  away: a call is only worth showing while it rings. */
    fun sendCall(caller: String, app: String) = sendRaw(WatchProtocol.call(caller, app))

    fun sendCallEnded() = sendRaw(WatchProtocol.callEnded())

    /** A protocol command such as TIME, WX, CONFIG. Dropped while disconnected
     *  (the service re-sends everything on the next connect). */
    fun sendCommand(tag: String, body: String = "") {
        if (!isReady) return
        enqueueWrite(WriteJob(if (body.isEmpty()) "$tag|" else "$tag|$body"))
    }

    /** A complete, already-formatted message (see [WatchProtocol]). */
    fun sendRaw(message: String) {
        if (!isReady) return
        enqueueWrite(WriteJob(message))
    }

    // ---- Serialized writer --------------------------------------------------
    // A single consumer coroutine drains the queue so only one GATT write is in
    // flight at a time. A per-message coroutine previously raced
    // writeCharacteristic, and every loser silently dropped its payload.
    private fun enqueueWrite(job: WriteJob) {
        startWriterIfNeeded()
        if (writeQueue.trySend(job).isFailure) {
            Log.w(TAG, "Write queue rejected payload")
            return
        }
        // A backlog is building up: speed the link up until it's drained.
        if (queuedWrites.incrementAndGet() >= BURST_QUEUE_DEPTH) mainHandler.post { requestBurstPriority() }
    }

    private fun startWriterIfNeeded() {
        if (writerJob?.isActive == true) return
        writerJob = scope.launch {
            for (job in writeQueue) {
                try {
                    writePayload(job)
                } catch (e: CancellationException) {
                    throw e
                } catch (e: Exception) {
                    Log.e(TAG, "Writer loop error", e)
                } finally {
                    if (queuedWrites.decrementAndGet() < 0) queuedWrites.set(0)
                }
            }
        }
    }

    private suspend fun writePayload(job: WriteJob) = gattWriteMutex.withLock {
        val char = writeChar ?: return@withLock
        val g = gatt ?: return@withLock
        withContext(Dispatchers.Main) {
            // Byte-based cap: 200 Telugu/Hindi characters are ~600 bytes, which
            // the watch would reject outright.
            val bytes = WatchProtocol.truncateUtf8(job.payload).toByteArray(Charsets.UTF_8)
            val ack = CompletableDeferred<Boolean>()
            // Set the ack slot before initiating so onCharacteristicWrite can
            // always find it, even if it fires immediately.
            pendingWriteAck = ack
            try {
                val initiated: Boolean
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    val result = g.writeCharacteristic(
                        char, bytes, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                    )
                    initiated = (result == android.bluetooth.BluetoothStatusCodes.SUCCESS)
                } else {
                    @Suppress("DEPRECATION")
                    char.value = bytes
                    @Suppress("DEPRECATION")
                    char.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                    @Suppress("DEPRECATION")
                    initiated = g.writeCharacteristic(char)
                }
                if (!initiated) {
                    if (pendingWriteAck === ack) pendingWriteAck = null
                    Log.w(TAG, "writePayload could not be initiated")
                    return@withContext
                }

                // Wait for onCharacteristicWrite before releasing the writer, so
                // the next queued payload can't overlap this one in the stack.
                val confirmed = withTimeoutOrNull(WRITE_ACK_TIMEOUT_MS) { ack.await() } ?: false
                if (pendingWriteAck === ack) pendingWriteAck = null
                if (confirmed) {
                    if (job.appName != null) statusListener?.onNotificationSent(job.appName, job.title ?: "")
                } else {
                    Log.w(TAG, "writePayload not acknowledged (timeout or failure)")
                }
            } catch (e: SecurityException) {
                if (pendingWriteAck === ack) pendingWriteAck = null
                Log.e(TAG, "SecurityException in writePayload", e)
            } catch (e: Exception) {
                if (pendingWriteAck === ack) pendingWriteAck = null
                Log.e(TAG, "Exception in writePayload", e)
            }
        }
    }

    // ---- Firmware update over Bluetooth (ota.h on the watch) -------------------

    private class OtaFailure(message: String) : Exception(message)
    private fun otaFail(message: String): Nothing = throw OtaFailure(message)

    private fun le32(v: Int) = byteArrayOf(v.toByte(), (v shr 8).toByte(), (v shr 16).toByte(), (v shr 24).toByte())

    /** One write with response on the OTA characteristic; true once acknowledged. */
    private suspend fun otaWrite(g: BluetoothGatt, ch: BluetoothGattCharacteristic, bytes: ByteArray): Boolean =
        gattWriteMutex.withLock {
            withContext(Dispatchers.Main) {
                val ack = CompletableDeferred<Boolean>()
                pendingWriteAck = ack
                val initiated = try {
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        g.writeCharacteristic(ch, bytes, BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT) ==
                            android.bluetooth.BluetoothStatusCodes.SUCCESS
                    } else {
                        @Suppress("DEPRECATION")
                        ch.value = bytes
                        @Suppress("DEPRECATION")
                        ch.writeType = BluetoothGattCharacteristic.WRITE_TYPE_DEFAULT
                        @Suppress("DEPRECATION")
                        g.writeCharacteristic(ch)
                    }
                } catch (e: Exception) {
                    Log.e(TAG, "OTA write failed", e)
                    false
                }
                val ok = initiated && (withTimeoutOrNull(OTA_WRITE_TIMEOUT_MS) { ack.await() } ?: false)
                if (pendingWriteAck === ack) pendingWriteAck = null
                ok
            }
        }

    private suspend fun enableOtaNotifications(g: BluetoothGatt, ch: BluetoothGattCharacteristic): Boolean =
        gattWriteMutex.withLock {
            withContext(Dispatchers.Main) {
                val descriptor = ch.getDescriptor(UUID.fromString(CCCD_UUID)) ?: return@withContext false
                val ack = CompletableDeferred<Boolean>()
                otaCccdAck = ack
                val initiated = try {
                    g.setCharacteristicNotification(ch, true)
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                        g.writeDescriptor(descriptor, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) ==
                            android.bluetooth.BluetoothStatusCodes.SUCCESS
                    } else {
                        @Suppress("DEPRECATION")
                        descriptor.value = BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE
                        @Suppress("DEPRECATION")
                        g.writeDescriptor(descriptor)
                    }
                } catch (e: Exception) {
                    Log.e(TAG, "OTA notifications failed", e)
                    false
                }
                val ok = initiated && (withTimeoutOrNull(OTA_WRITE_TIMEOUT_MS) { ack.await() } ?: false)
                otaCccdAck = null
                ok
            }
        }

    /** Start sending [image] (firmware.bin) to the watch; progress in
     *  [WatchOta.state]. Runs in this manager's scope, so it carries on when the
     *  app goes to the background. False if one is already running. */
    fun startOta(image: ByteArray): Boolean {
        if (otaRunning) return false
        otaRunning = true
        scope.launch {
            try { runOta(image) } finally { otaRunning = false }
        }
        return true
    }

    private suspend fun runOta(image: ByteArray) {
        val g = gatt
        val ch = otaChar
        val replies = Channel<ByteArray>(Channel.UNLIMITED)
        try {
            WatchOta.check(image)?.let { otaFail(it) }
            if (!isReady || g == null) otaFail("The watch isn't connected")
            if (ch == null) otaFail("The watch's firmware is too old to update over Bluetooth — flash it over USB once")
            otaReplies = replies
            if (!enableOtaNotifications(g, ch)) otaFail("Couldn't talk to the watch's updater")
            withContext(Dispatchers.Main) {
                mainHandler.removeCallbacks(dropPriorityRunnable)
                inBurst = true
                g.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)
            }
            WatchOta.state.value = OtaState.Running(0, image.size)

            if (!otaWrite(g, ch, byteArrayOf(1) + le32(image.size))) otaFail("The watch didn't take the update")
            val start = withTimeoutOrNull(10_000L) { replies.receive() } ?: otaFail("No answer from the watch")
            if (start.size < 2 || start[1].toInt() != 0) otaFail(WatchOta.statusText(start.getOrElse(1) { -1 }.toInt()))

            val chunk = (negotiatedMtu - 3 - 5).coerceIn(20, 240)  // ATT header, then [2][offset]
            var off = 0
            while (off < image.size) {
                val n = minOf(chunk, image.size - off)
                if (!otaWrite(g, ch, byteArrayOf(2) + le32(off) + image.copyOfRange(off, off + n)))
                    otaFail("The transfer broke off at ${off * 100L / image.size}% — try again closer to the watch")
                replies.tryReceive().getOrNull()?.let { r ->  // only errors come back mid-transfer
                    if (r.size >= 2 && r[1].toInt() != 0) otaFail(WatchOta.statusText(r[1].toInt()))
                }
                off += n
                WatchOta.state.value = OtaState.Running(off, image.size)
            }

            WatchOta.state.value = OtaState.Verifying
            if (!otaWrite(g, ch, byteArrayOf(3))) otaFail("The watch didn't get the end of the update")
            val end = withTimeoutOrNull(OTA_VERIFY_TIMEOUT_MS) { replies.receive() }
                ?: otaFail("The watch didn't confirm the update")
            if (end.size < 2 || end[1].toInt() != 0) otaFail(WatchOta.statusText(end.getOrElse(1) { -1 }.toInt()))
            WatchOta.state.value = OtaState.Done  // the watch restarts into it now
            Log.d(TAG, "Firmware update done (${image.size} bytes)")
        } catch (e: OtaFailure) {
            Log.w(TAG, "Firmware update failed: ${e.message}")
            if (g != null && ch != null && isReady) {
                try { otaWrite(g, ch, byteArrayOf(4)) } catch (_: Exception) { }  // abort on the watch
            }
            WatchOta.state.value = OtaState.Failed(e.message ?: "Update failed")
        } finally {
            otaReplies = null
            mainHandler.post { requestBurstPriority() }  // back to low power after the hold
        }
    }

    fun destroy() {
        isDestroyed = true
        writeQueue.close()
        scope.cancel()
        mainHandler.removeCallbacksAndMessages(null)
        try { stopScanInternal() } catch (_: Exception) { }
        try { gatt?.disconnect() } catch (_: Exception) { }
        try { gatt?.close() } catch (_: Exception) { }
        gatt = null
    }
}

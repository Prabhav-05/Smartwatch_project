package com.smartwatch.companion

import android.content.Context
import android.content.pm.PackageManager
import android.os.Build
import android.os.OutcomeReceiver
import android.health.connect.HealthConnectManager
import android.health.connect.HealthConnectException
import android.health.connect.InsertRecordsResponse
import android.health.connect.datatypes.Device
import android.health.connect.datatypes.Metadata
import android.health.connect.datatypes.StepsRecord
import androidx.annotation.RequiresApi
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.suspendCancellableCoroutine
import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId
import kotlin.coroutines.resume
import kotlin.coroutines.resumeWithException

/** Export only this watch's daily total. Never reads other apps' health data. */
object HealthStepSync {
    const val PERMISSION = "android.permission.health.WRITE_STEPS"
    private val lock = Mutex()
    private val message = MutableStateFlow("")
    val status = message.asStateFlow()
    private fun prefs(context: Context) = context.getSharedPreferences("health_step_sync", Context.MODE_PRIVATE)
    fun enabled(context: Context) = prefs(context).getBoolean("enabled", false)
    fun setEnabled(context: Context, enabled: Boolean) {
        prefs(context).edit().putBoolean("enabled", enabled).apply()
        if (!enabled) message.value = "Sharing paused. Previously shared steps remain in Health Connect."
    }
    fun lastSync(context: Context) = prefs(context).getString("last_sync", null)
    fun permitted(context: Context) = Build.VERSION.SDK_INT >= 34 && context.checkSelfPermission(PERMISSION) == PackageManager.PERMISSION_GRANTED

    suspend fun sync(context: Context, force: Boolean = false) = lock.withLock {
        if (!enabled(context)) return@withLock
        if (Build.VERSION.SDK_INT < 34) { message.value = "Step sharing requires Android 14 or newer."; return@withLock }
        if (!permitted(context)) { message.value = "Step permission is needed. Connect again to continue."; return@withLock }
        try {
            val settings = SettingsManager(context)
            val day = settings.watchStepsDayFlow.first()
            val count = settings.watchStepsFlow.first()
            if (day != LocalDate.now().toString() || count <= 0) {
                message.value = "Waiting for today's watch steps. Reconnect your watch to sync."
                return@withLock
            }
            val store = prefs(context)
            val export = healthStepExport(day, count, store.getString("day", null), store.getInt("count", 0),
                store.getLong("version", 0), Instant.now(), ZoneId.systemDefault()) ?: return@withLock
            val total = export.count
            val version = export.version
            val start = export.start
            val end = export.end
            if (!force && store.getString("day", null) == day && store.getInt("count", 0) == total) {
                message.value = "$total steps shared · ${lastSync(context).orEmpty()}"
                return@withLock
            }
            message.value = "Syncing steps…"
            write(context, day, total, start, end, version)
            val label = java.time.ZonedDateTime.now().format(java.time.format.DateTimeFormatter.ofPattern("d MMM, HH:mm"))
            store.edit().putString("day", day).putInt("count", total).putLong("version", version).putString("last_sync", label).apply()
            message.value = "$total steps shared · $label"
        } catch (e: CancellationException) { throw e }
        catch (e: SecurityException) { message.value = "Step permission was removed. Connect again to continue." }
        catch (e: Exception) { message.value = "Could not sync steps. Try Sync now; your watch data is safe." }
    }

    @RequiresApi(34)
    private suspend fun write(context: Context, day: String, count: Int, start: Instant, end: Instant, version: Long) {
        val manager = context.getSystemService(HealthConnectManager::class.java)
            ?: error("Health Connect unavailable")
        val device = Device.Builder().setManufacturer("Prabhav").setModel("Smartwatch").setType(Device.DEVICE_TYPE_WATCH).build()
        val metadata = Metadata.Builder().setDevice(device).setClientRecordId("prabhav-watch-steps-$day")
            .setClientRecordVersion(version).setRecordingMethod(Metadata.RECORDING_METHOD_AUTOMATICALLY_RECORDED).build()
        val zone = ZoneId.systemDefault().rules
        val record = StepsRecord.Builder(metadata, start, end, count.toLong())
            .setStartZoneOffset(zone.getOffset(start)).setEndZoneOffset(zone.getOffset(end)).build()
        suspendCancellableCoroutine<Unit> { continuation ->
            manager.insertRecords(listOf(record), context.mainExecutor,
                object : OutcomeReceiver<InsertRecordsResponse, HealthConnectException> {
                    override fun onResult(result: InsertRecordsResponse) { if (continuation.isActive) continuation.resume(Unit) }
                    override fun onError(error: HealthConnectException) { if (continuation.isActive) continuation.resumeWithException(error) }
                })
        }
    }
}

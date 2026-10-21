package com.smartwatch.companion

import java.util.Locale
import java.util.TimeZone

/**
 * The BLE message format shared with the firmware (see
 * firmware/smartwatch/protocol_parse.h — keep both in sync).
 *
 * Phone → watch: UTF-8 text "TAG|field|field…" written to the RX characteristic.
 * Watch → phone: binary notifications on the TX characteristic, first byte is
 * one of the [Cmd] codes.
 */
object WatchProtocol {

    // ---- Phone → watch tags ----------------------------------------------------
    const val TAG_NOTIF = "NOTIF"
    const val TAG_TIME = "TIME"
    const val TAG_WEATHER = "WX"
    const val TAG_MEDIA = "MEDIA"
    const val TAG_BATTERY = "BATT"
    const val TAG_CONFIG = "CONFIG"
    const val TAG_CAMERA = "CAM"
    const val TAG_PHONE = "PHONE"
    const val TAG_CALL = "CALL"
    const val TAG_NAV = "NAV"
    const val TAG_AGENDA = "AGENDA"
    const val TAG_EVENT = "EVT"
    const val TAG_FIND = "FIND"
    const val TAG_VIBRATE = "VIB"
    const val TAG_STEPS_RESET = "STEPS_RESET"
    const val TAG_REQUEST = "REQ"

    /** Tags that are commands, not notifications (kept out of "Last notification"). */
    val COMMAND_TAGS = setOf(
        TAG_TIME, TAG_WEATHER, TAG_MEDIA, TAG_BATTERY, TAG_CONFIG, TAG_CAMERA, TAG_PHONE,
        TAG_FIND, TAG_VIBRATE, TAG_STEPS_RESET, TAG_REQUEST, "FINDBADGE", "WEATHER"
    )

    // ---- Watch → phone command bytes -------------------------------------------
    object Cmd {
        const val PLAY_PAUSE = 1
        const val NEXT_TRACK = 2
        const val SHUTTER = 3
        const val OPEN_CAMERA = 4
        const val RING_PHONE = 5
        const val STOP_RING = 6
        const val DECLINE_CALL = 7   // decline the ringing call
        const val BATTERY = 100      // [100, pct]
        const val STEPS = 101        // [101, steps LE uint32]
        const val SYNC_REQUEST = 102 // watch wants fresh time + weather
        const val WATCHFACE = 103    // [103, style] changed on the watch
    }

    // ---- Remote camera states ("CAM|n") ---------------------------------------
    object CamState {
        const val CLOSED = 0
        const val READY = 1
        const val SAVED = 2
        const val NEED_USER = 3
        const val BUSY = 4
    }

    /** Longest message we write. NimBLE caps an attribute at 512 bytes; staying
     *  under the 244-byte MTU payload also avoids slow "long writes". */
    const val MAX_PAYLOAD_BYTES = 240

    /** Free text can't contain the field separator. */
    fun clean(s: String): String = s.replace('|', '/').replace('\n', ' ').replace('\r', ' ').trim()

    fun message(tag: String, vararg fields: Any): String =
        if (fields.isEmpty()) "$tag|" else tag + "|" + fields.joinToString("|") { clean(it.toString()) }

    fun notification(app: String, text: String) = message(TAG_NOTIF, app, text)

    /** CALL|1|caller|app while a call rings, CALL|0 once it's over. */
    fun call(caller: String, app: String) = message(TAG_CALL, 1, caller, app)
    fun callEnded() = message(TAG_CALL, 0)

    /** NAV|1|distance|instruction|eta while Maps navigates, NAV|0 when it stops. */
    fun navigation(distance: String, instruction: String, eta: String) =
        message(TAG_NAV, 1, distance.take(22), instruction.take(94), eta.take(46))
    fun navigationEnded() = message(TAG_NAV, 0)

    /** AGENDA|count, then [event] for each (times in local epoch seconds). */
    fun agenda(count: Int) = message(TAG_AGENDA, count)
    fun event(index: Int, startLocal: Long, endLocal: Long, allDay: Boolean, title: String, place: String) =
        message(TAG_EVENT, index, startLocal, endLocal, if (allDay) 1 else 0, title.take(46), place.take(30))

    fun time(nowMs: Long = System.currentTimeMillis()): String {
        val offsetSec = TimeZone.getDefault().getOffset(nowMs) / 1000
        return message(TAG_TIME, nowMs / 1000, offsetSec)
    }

    fun media(artist: String, title: String, playing: Boolean) =
        message(TAG_MEDIA, artist, title, if (playing) 1 else 0)

    /** CONFIG|lat|lon|timeoutMs|stepGoal|vib|bright|dnd|HH:MM|HH:MM|units|watchface|aod */
    fun config(s: WatchSettings): String = message(
        TAG_CONFIG,
        s.lat, s.lon, s.screenTimeoutMs, s.stepGoal, s.vibration, s.brightness,
        if (s.dndEnabled) 1 else 0,
        String.format(Locale.US, "%02d:%02d", s.dndStartH, s.dndStartM),
        String.format(Locale.US, "%02d:%02d", s.dndEndH, s.dndEndM),
        if (s.unitsImperial) 1 else 0,
        s.watchface,
        s.aodMode
    )

    /** BATT|pct|charging */
    fun phoneBattery(pct: Int, charging: Boolean) = message(TAG_BATTERY, pct, if (charging) 1 else 0)

    /** Always-on display modes — must match AodMode in protocol_parse.h. */
    object Aod {
        const val OFF = 0
        const val SMART = 1
        const val ALWAYS = 2
    }

    /**
     * Cut [payload] to at most [maxBytes] UTF-8 bytes without splitting a
     * character (Telugu/Hindi letters are 3 bytes, emoji 4).
     */
    fun truncateUtf8(payload: String, maxBytes: Int = MAX_PAYLOAD_BYTES): String {
        val bytes = payload.toByteArray(Charsets.UTF_8)
        if (bytes.size <= maxBytes) return payload
        var end = maxBytes
        // Step back over continuation bytes (10xxxxxx) to a character boundary.
        while (end > 0 && (bytes[end].toInt() and 0xC0) == 0x80) end--
        return String(bytes, 0, end, Charsets.UTF_8)
    }

    /** Little-endian uint32 from a notify payload starting at [offset]. */
    fun readUInt32LE(data: ByteArray, offset: Int): Long {
        if (data.size < offset + 4) return -1
        return (data[offset].toLong() and 0xFF) or
            ((data[offset + 1].toLong() and 0xFF) shl 8) or
            ((data[offset + 2].toLong() and 0xFF) shl 16) or
            ((data[offset + 3].toLong() and 0xFF) shl 24)
    }
}

/** Snapshot of everything CONFIG carries. */
data class WatchSettings(
    val lat: Float,
    val lon: Float,
    val screenTimeoutMs: Int,
    val stepGoal: Int,
    val vibration: Int,
    val brightness: Int,
    val dndEnabled: Boolean,
    val dndStartH: Int,
    val dndStartM: Int,
    val dndEndH: Int,
    val dndEndM: Int,
    val unitsImperial: Boolean,
    val watchface: Int,
    val aodMode: Int = WatchProtocol.Aod.SMART
)

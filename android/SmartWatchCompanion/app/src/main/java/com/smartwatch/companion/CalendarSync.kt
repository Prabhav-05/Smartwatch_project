package com.smartwatch.companion

import android.Manifest
import android.content.ContentUris
import android.content.Context
import android.content.pm.PackageManager
import android.provider.CalendarContract
import android.util.Log
import androidx.core.content.ContextCompat
import java.util.TimeZone

/**
 * The next few calendar events for the watch's Agenda page. Read from the
 * phone's calendar provider (every account the Calendar app shows), skipping
 * events you've declined. Times go out as local epoch seconds — what the
 * watch's clock counts in.
 */
object CalendarSync {
    private const val TAG = "CalendarSync"
    private const val LOOKAHEAD_MS = 36 * 60 * 60_000L  // today and most of tomorrow
    const val MAX_EVENTS = 3                             // AGENDA_MAX on the watch

    data class Event(val startLocal: Long, val endLocal: Long, val allDay: Boolean, val title: String, val place: String)

    fun hasPermission(context: Context): Boolean =
        ContextCompat.checkSelfPermission(context, Manifest.permission.READ_CALENDAR) == PackageManager.PERMISSION_GRANTED

    fun upcoming(context: Context): List<Event> {
        if (!hasPermission(context)) return emptyList()
        val now = System.currentTimeMillis()
        val uri = CalendarContract.Instances.CONTENT_URI.buildUpon().also {
            ContentUris.appendId(it, now - LOOKAHEAD_MS)  // still running all-day / long events
            ContentUris.appendId(it, now + LOOKAHEAD_MS)
        }.build()
        val projection = arrayOf(
            CalendarContract.Instances.BEGIN,
            CalendarContract.Instances.END,
            CalendarContract.Instances.ALL_DAY,
            CalendarContract.Instances.TITLE,
            CalendarContract.Instances.EVENT_LOCATION,
            CalendarContract.Instances.SELF_ATTENDEE_STATUS
        )
        val tz = TimeZone.getDefault()
        val out = mutableListOf<Event>()
        try {
            context.contentResolver.query(
                uri, projection, null, null, "${CalendarContract.Instances.BEGIN} ASC"
            )?.use { c ->
                while (c.moveToNext() && out.size < MAX_EVENTS) {
                    val begin = c.getLong(0)
                    val end = c.getLong(1)
                    val allDay = c.getInt(2) != 0
                    if (c.getInt(5) == CalendarContract.Attendees.ATTENDEE_STATUS_DECLINED) continue
                    // All-day events are stored as UTC midnights: as local epoch
                    // they're the same numbers. Timed events get the zone offset.
                    val startLocal = if (allDay) begin / 1000 else (begin + tz.getOffset(begin)) / 1000
                    val endLocal = if (allDay) end / 1000 else (end + tz.getOffset(end)) / 1000
                    val nowLocal = (now + tz.getOffset(now)) / 1000
                    if (endLocal <= nowLocal) continue
                    out += Event(
                        startLocal, endLocal, allDay,
                        WatchProtocol.clean(c.getString(3).orEmpty()),
                        WatchProtocol.clean(c.getString(4).orEmpty())
                    )
                }
            }
        } catch (e: Exception) {
            Log.w(TAG, "Calendar query failed", e)
        }
        return out
    }

    /** AGENDA|n followed by one EVT| per event. */
    fun messages(context: Context): List<String> {
        val events = upcoming(context)
        return listOf(WatchProtocol.agenda(events.size)) + events.mapIndexed { i, e ->
            WatchProtocol.event(i, e.startLocal, e.endLocal, e.allDay, e.title, e.place)
        }
    }
}

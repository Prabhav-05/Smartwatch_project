package com.smartwatch.companion

import android.Manifest
import android.content.ContentUris
import android.content.Context
import android.content.pm.PackageManager
import android.provider.CalendarContract
import android.util.Log
import androidx.core.content.ContextCompat
import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId

object CalendarSync {
    data class CalendarInfo(val id: String, val name: String, val account: String)
    fun hasPermission(context: Context): Boolean = ContextCompat.checkSelfPermission(context,
        Manifest.permission.READ_CALENDAR) == PackageManager.PERMISSION_GRANTED

    fun calendars(context: Context): List<CalendarInfo> {
        if (!hasPermission(context)) return emptyList()
        val columns = arrayOf(CalendarContract.Calendars._ID, CalendarContract.Calendars.CALENDAR_DISPLAY_NAME, CalendarContract.Calendars.ACCOUNT_NAME)
        return context.contentResolver.query(CalendarContract.Calendars.CONTENT_URI, columns,
            "${CalendarContract.Calendars.VISIBLE}=1", null, "${CalendarContract.Calendars.CALENDAR_DISPLAY_NAME} ASC")?.use { c ->
            buildList { while (c.moveToNext()) add(CalendarInfo(c.getLong(0).toString(), c.getString(1).orEmpty(), c.getString(2).orEmpty())) }
        }.orEmpty()
    }

    internal fun loadDay(context: Context, day: Int, selected: Set<String>?): AgendaModel.Day {
        val zone = ZoneId.systemDefault()
        val date = LocalDate.now(zone).plusDays(day.toLong())
        if (!hasPermission(context)) return AgendaModel.Day(date, zone, emptyList(), 1)
        if (selected != null && selected.isEmpty()) return AgendaModel.Day(date, zone, emptyList())
        val begin = date.atStartOfDay(zone).toInstant().toEpochMilli()
        val end = date.plusDays(1).atStartOfDay(zone).toInstant().toEpochMilli()
        val uri = CalendarContract.Instances.CONTENT_URI.buildUpon().also {
            ContentUris.appendId(it, begin - 36 * 3600000L)
            ContentUris.appendId(it, end + 36 * 3600000L)
        }.build()
        val projection = arrayOf(CalendarContract.Instances.EVENT_ID, CalendarContract.Instances.CALENDAR_ID,
            CalendarContract.Instances.BEGIN, CalendarContract.Instances.END, CalendarContract.Instances.ALL_DAY,
            CalendarContract.Instances.TITLE, CalendarContract.Instances.EVENT_LOCATION,
            CalendarContract.Instances.SELF_ATTENDEE_STATUS, CalendarContract.Instances.STATUS,
            CalendarContract.Events.DELETED, CalendarContract.Instances.UID_2445)
        return try {
            val ids = selected?.mapNotNull { it.toLongOrNull() }?.filter { it >= 0 }
            if (ids != null && ids.isEmpty()) return AgendaModel.Day(date, zone, emptyList())
            val selection = "${CalendarContract.Instances.VISIBLE}=1" +
                if (ids != null) " AND ${CalendarContract.Instances.CALENDAR_ID} IN (${ids.joinToString(",")})" else ""
            val cursor = context.contentResolver.query(uri, projection, selection, null, "${CalendarContract.Instances.BEGIN} ASC")
                ?: return AgendaModel.Day(date, zone, emptyList(), 2)
            val raw = cursor.use { c -> buildList {
                while (c.moveToNext()) add(AgendaModel.Raw(c.getLong(1), c.getLong(0), c.getLong(2), c.getLong(3),
                    c.getInt(4) != 0, WatchProtocol.clean(c.getString(5).orEmpty()), WatchProtocol.clean(c.getString(6).orEmpty()),
                    c.getString(10), c.getInt(7) == CalendarContract.Attendees.ATTENDEE_STATUS_DECLINED,
                    c.getInt(8) == CalendarContract.Events.STATUS_CANCELED || c.getInt(9) != 0))
            } }
            val result = AgendaModel.day(raw, date, zone)
            if (result.events.size > 65535) result.copy(events = emptyList(), status = 2) else result
        } catch (e: SecurityException) {
            AgendaModel.Day(date, zone, emptyList(), 1)
        } catch (e: Exception) {
            Log.w("CalendarSync", "Calendar query failed", e)
            AgendaModel.Day(date, zone, emptyList(), 2)
        }
    }

    // Compatibility for protocol 2 firmware without atomic agenda capability.
    fun messages(context: Context, selected: Set<String>? = null): List<String> {
        val now = Instant.now().epochSecond
        val events = loadDay(context, 0, selected).events.filter { it.end > now }.take(3)
        return listOf(WatchProtocol.agenda(events.size)) + events.mapIndexed { i, e ->
            WatchProtocol.event(i, e.start + e.startOffset, e.end + e.endOffset, e.allDay, e.title, e.place)
        }
    }
}

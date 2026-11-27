package com.smartwatch.companion

import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId
import java.time.ZoneOffset
import java.util.zip.CRC32

/** Calendar identity and paging rules, independent of Android/provider callbacks. */
internal object AgendaModel {
    const val WINDOW = 32
    data class Raw(val calendar: Long, val event: Long, val begin: Long, val end: Long,
                   val allDay: Boolean, val title: String, val place: String, val uid: String? = null,
                   val declined: Boolean = false, val cancelled: Boolean = false)
    data class Event(val key: String, val start: Long, val end: Long, val allDay: Boolean,
                     val title: String, val place: String, val startOffset: Int, val endOffset: Int) {
        val identity: Long get() = CRC32().apply { update(key.toByteArray(Charsets.UTF_8)) }.value
    }
    data class Day(val date: LocalDate, val zone: ZoneId, val events: List<Event>, val status: Int = 0) {
        val localDateEpoch get() = date.toEpochDay() * 86400
        val utcStart get() = date.atStartOfDay(zone).toEpochSecond()
        val utcEnd get() = date.plusDays(1).atStartOfDay(zone).toEpochSecond()
        fun messages(id: Long, day: Int, cursor: Int, identity: Long = 0, start: Long = 0, now: Instant = Instant.now()): List<String> {
            if (status != 0) return listOf("ASTATE|$day|$status")
            require(events.size <= 65535)
            val found = if (identity != 0L) events.indexOfFirst { it.identity == identity && it.start == start } else -1
            val focus = if (cursor == 65535) events.indexOfFirst { !it.allDay && it.end > now.epochSecond }.let { if (it < 0) (events.size - 1).coerceAtLeast(0) else it } else cursor
            val index = (if (found >= 0) found else focus).coerceIn(0, (events.size - 1).coerceAtLeast(0))
            val offset = index / WINDOW * WINDOW
            val window = events.drop(offset).take(WINDOW)
            val utcOffset = zone.rules.getOffset(now).totalSeconds
            val begin = "ABEGIN|$id|$day|$localDateEpoch|$offset|${events.size}|${window.size}|${events.count { it.allDay }}|$utcStart|$utcEnd|$utcOffset"
            return listOf(begin) + window.mapIndexed { i, e ->
                WatchProtocol.message("AITEM", id, i, e.start, e.end, if (e.allDay) 1 else 0,
                    e.identity, e.startOffset, e.endOffset, e.title, e.place)
            } + "AEND|$id"
        }
    }
    fun day(raw: List<Raw>, date: LocalDate, zone: ZoneId): Day {
        val start = date.atStartOfDay(zone).toEpochSecond()
        val end = date.plusDays(1).atStartOfDay(zone).toEpochSecond()
        val events = raw.asSequence().filter { !it.declined && !it.cancelled && it.end > it.begin }.map { r ->
            // Provider all-day UTC midnights encode dates, not local clock times.
            val a = if (r.allDay) Instant.ofEpochMilli(r.begin).atZone(ZoneOffset.UTC).toLocalDate().atStartOfDay(zone).toInstant() else Instant.ofEpochMilli(r.begin)
            val b = if (r.allDay) Instant.ofEpochMilli(r.end).atZone(ZoneOffset.UTC).toLocalDate().atStartOfDay(zone).toInstant() else Instant.ofEpochMilli(r.end)
            val key = if (!r.uid.isNullOrBlank()) "uid:${r.uid}:${r.begin}" else "event:${r.calendar}:${r.event}:${r.begin}"
            Event(key, a.epochSecond, b.epochSecond, r.allDay, r.title, r.place,
                zone.rules.getOffset(a).totalSeconds, zone.rules.getOffset(b).totalSeconds)
        }.filter { it.end > start && it.start < end }.distinctBy { it.key }
            .sortedWith(compareByDescending<Event> { it.allDay }.thenBy { it.start }.thenBy { it.end }.thenBy { it.key }).toList()
        return Day(date, zone, events)
    }
}

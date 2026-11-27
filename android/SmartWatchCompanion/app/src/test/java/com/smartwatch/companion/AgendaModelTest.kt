package com.smartwatch.companion

import org.junit.Assert.*
import org.junit.Test
import java.time.*

class AgendaModelTest {
    private val date = LocalDate.of(2026, 10, 29)
    private val zone = ZoneId.of("Asia/Kolkata")
    private fun at(hour: Int) = date.atTime(hour, 0).atZone(zone).toInstant().toEpochMilli()
    private fun raw(id: Long, hour: Int = 10, title: String = "Meeting", calendar: Long = 1, uid: String? = null) =
        AgendaModel.Raw(calendar, id, at(hour), at(hour) + 3600000, false, title, "Office", uid)

    @Test fun fullDayIncludesEarlierEventsAndDoesNotStopAtThree() {
        for (count in listOf(0, 1, 3, 12, 32, 40, 100)) {
            val d = AgendaModel.day((1..count).map { raw(it.toLong(), (it % 20) + 1) }, date, zone)
            assertEquals(count, d.events.size)
            val messages = d.messages(1, 0, 0)
            assertEquals(minOf(count, 32) + 2, messages.size)
            assertEquals(count.toString(), messages.first().split('|')[5])
        }
    }
    @Test fun deduplicatesOccurrencesWithoutCollapsingLegitimateIdenticalTitles() {
        val input = listOf(raw(1), raw(1), raw(2), raw(3, uid = "invite"), raw(4, calendar = 2, uid = "invite"),
            raw(3, hour = 14, uid = "invite"))
        val d = AgendaModel.day(input, date, zone)
        assertEquals(4, d.events.size)
        assertEquals(4, d.events.map { it.key }.distinct().size)
    }
    @Test fun excludesDeclinedCancelledAndOutOfDayButKeepsOvernight() {
        val input = listOf(raw(1).copy(declined = true), raw(2).copy(cancelled = true),
            raw(3).copy(begin = at(0) - 3600000, end = at(1)), raw(4).copy(begin = at(0) - 7200000, end = at(0)),
            raw(5).copy(begin = at(23) + 3600000, end = at(23) + 7200000))
        assertEquals(listOf("event:1:3:${at(0) - 3600000}"), AgendaModel.day(input, date, zone).events.map { it.key })
    }
    @Test fun allDayDatesAreNotShiftedByTimezoneAndSortBeforeTimedEvents() {
        val utcStart = date.atStartOfDay(ZoneOffset.UTC).toInstant().toEpochMilli()
        val allDay = raw(2).copy(begin = utcStart, end = utcStart + 86400000, allDay = true)
        for (z in listOf(zone, ZoneId.of("America/Los_Angeles"))) {
            val d = AgendaModel.day(listOf(raw(1), allDay), date, z)
            assertTrue(d.events.first().allDay)
            assertEquals(date.atStartOfDay(z).toEpochSecond(), d.events.first().start)
            assertEquals(date.plusDays(1).atStartOfDay(z).toEpochSecond(), d.events.first().end)
        }
    }
    @Test fun dstDaysAndRepeatedHoursPreserveRealDurationAndBothWallTimes() {
        val z = ZoneId.of("America/New_York")
        for ((d, hours) in listOf(LocalDate.of(2026, 3, 8) to 23, LocalDate.of(2026, 11, 1) to 25)) {
            val day = AgendaModel.day(emptyList(), d, z)
            assertEquals(hours * 3600L, day.utcEnd - day.utcStart)
        }
        val a = Instant.parse("2026-11-01T05:45:00Z")
        val b = Instant.parse("2026-11-01T06:30:00Z")
        val e = AgendaModel.day(listOf(raw(1).copy(begin = a.toEpochMilli(), end = b.toEpochMilli())), LocalDate.of(2026, 11, 1), z).events.single()
        assertEquals(2700L, e.end - e.start)
        assertEquals(-14400, e.startOffset); assertEquals(-18000, e.endOffset)
    }
    @Test fun pagingRetainsFullCountsAndSelectedIdentityAfterInsertions() {
        val original = AgendaModel.day((1L..40).map { raw(it) }, date, zone)
        val selected = original.events[31]
        val changed = AgendaModel.day((1L..40).map { raw(it) } + (41L..45).map { raw(it, 9) }, date, zone)
        val messages = changed.messages(2, 0, 31, selected.identity, selected.start)
        val begin = messages.first().split('|')
        assertEquals("32", begin[4]); assertEquals("45", begin[5]); assertEquals("13", begin[6])
        assertTrue(messages.any { it.startsWith("AITEM|") && it.split('|')[6].toLong() == selected.identity })
        assertEquals("AEND|2", messages.last())
    }
    @Test fun wireFittingPreservesAllMetadataAndUtf8() {
        val e = raw(1).copy(title = "Réunion 🕒".repeat(30), place = "Hyderabad".repeat(20))
        val message = AgendaModel.day(listOf(e), date, zone).messages(123, 0, 0)[1]
        val fitted = WatchProtocol.fitPayload(message, 150)!!
        assertTrue(fitted.toByteArray().size <= 150)
        val before = message.split('|'); val after = fitted.split('|')
        assertEquals(11, after.size); assertEquals(before.take(9), after.take(9))
        assertFalse(fitted.contains('\uFFFD'))
        assertTrue(WatchProtocol.needsReceipt(fitted))
    }
    @Test fun managedBrightnessConfigCannotOverwriteTheWatchPendingEdit() {
        val s = WatchSettings(0f, 0f, 5000, 8000, 70, 60, false, 22, 0, 7, 0, false, 0)
        assertEquals("", WatchProtocol.config(s, managedBrightness = true).split('|')[6])
        assertEquals("60", WatchProtocol.config(s).split('|')[6])
        assertEquals("BRIGHT", WatchProtocol.stateKey("BRIGHT|2|60|1"))
        assertEquals("BGET", WatchProtocol.stateKey("BGET"))
        val capable = WatchProtocol.deviceInfo("INFO|2|12345678|63")!!
        assertTrue(capable.agendaSnapshots && capable.brightnessSync)
        assertFalse(WatchProtocol.deviceInfo("INFO|2|12345678|15")!!.agendaSnapshots)
    }
}

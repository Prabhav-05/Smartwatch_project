package com.smartwatch.companion

import java.time.Instant
import java.time.LocalDate
import java.time.ZoneId

internal data class HealthStepExport(val id: String, val count: Int, val start: Instant, val end: Instant, val version: Long)
internal fun healthStepExport(day: String, count: Int, previousDay: String?, previousCount: Int,
    previousVersion: Long, now: Instant, zone: ZoneId): HealthStepExport? {
    val today = now.atZone(zone).toLocalDate()
    if (day != today.toString() || count <= 0) return null
    val start = today.atStartOfDay(zone).toInstant()
    if (!now.isAfter(start)) return null
    return HealthStepExport("prabhav-watch-steps-$day", maxOf(count, if (previousDay == day) previousCount else 0),
        start, now, maxOf(now.toEpochMilli(), previousVersion + 1))
}

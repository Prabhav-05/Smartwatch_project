package com.smartwatch.companion

/**
 * Pure Do-Not-Disturb window math, extracted from [NotificationService] so it
 * can be unit-tested on the JVM without Android dependencies.
 *
 * A window is active when the current minute-of-day falls inside
 * `[startMinute, endMinute]` (inclusive). If the start is after the end — e.g.
 * 22:00 → 07:00 — the window wraps past midnight.
 */
object DndWindow {

    fun minutesOfDay(hour: Int, minute: Int): Int = hour * 60 + minute

    fun isActive(nowMinute: Int, startMinute: Int, endMinute: Int): Boolean =
        if (startMinute <= endMinute) {
            nowMinute in startMinute..endMinute
        } else {
            nowMinute >= startMinute || nowMinute <= endMinute
        }
}

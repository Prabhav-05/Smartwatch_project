package com.smartwatch.companion

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class DndWindowTest {

    @Test
    fun `daytime window is inclusive`() {
        val start = DndWindow.minutesOfDay(9, 0)   // 540
        val end = DndWindow.minutesOfDay(11, 0)    // 660
        assertTrue(DndWindow.isActive(600, start, end))    // 10:00 inside
        assertFalse(DndWindow.isActive(539, start, end))   // 08:59 before
        assertFalse(DndWindow.isActive(661, start, end))   // 11:01 after
        assertTrue(DndWindow.isActive(start, start, end))  // boundary start
        assertTrue(DndWindow.isActive(end, start, end))    // boundary end
    }

    @Test
    fun `overnight window wraps past midnight`() {
        val start = DndWindow.minutesOfDay(22, 0)  // 1320
        val end = DndWindow.minutesOfDay(7, 0)     // 420
        assertTrue(DndWindow.isActive(23 * 60, start, end))       // 23:00
        assertTrue(DndWindow.isActive(6 * 60 + 30, start, end))   // 06:30
        assertTrue(DndWindow.isActive(start, start, end))         // 22:00 boundary
        assertTrue(DndWindow.isActive(end, start, end))           // 07:00 boundary
        assertFalse(DndWindow.isActive(12 * 60, start, end))      // 12:00 outside
    }

    @Test
    fun `zero length window only matches its own minute`() {
        assertTrue(DndWindow.isActive(60, 60, 60))
        assertFalse(DndWindow.isActive(61, 60, 60))
        assertFalse(DndWindow.isActive(59, 60, 60))
    }
}

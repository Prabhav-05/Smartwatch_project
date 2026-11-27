package com.smartwatch.companion

import org.junit.Assert.*
import org.junit.Test
import java.time.Instant
import java.time.ZoneId

class HealthStepPolicyTest {
    private val zone = ZoneId.of("Asia/Kolkata")
    private val now = Instant.parse("2026-10-30T12:00:00Z")
    @Test fun retriesKeepIdentityAndVersionIncreases() {
        val a = healthStepExport("2026-10-30", 1200, null, 0, 0, now, zone)!!
        val b = healthStepExport("2026-10-30", 1400, "2026-10-30", 1200, a.version, now, zone)!!
        assertEquals(a.id,b.id); assertEquals(1400,b.count); assertTrue(b.version>a.version)
        assertEquals(Instant.parse("2026-10-29T18:30:00Z"),b.start)
    }
    @Test fun counterResetDoesNotRemoveExportedSteps() {
        assertEquals(4000,healthStepExport("2026-10-30",30,"2026-10-30",4000,0,now,zone)!!.count)
    }
    @Test fun newDayDoesNotInheritPreviousTotal() {
        assertEquals(30,healthStepExport("2026-10-30",30,"2026-10-29",4000,0,now,zone)!!.count)
    }
    @Test fun missingStaleAndZeroAreNotExported() {
        assertNull(healthStepExport("2026-10-29",4000,null,0,0,now,zone))
        assertNull(healthStepExport("2026-10-30",0,null,0,0,now,zone))
        assertNull(healthStepExport("",-1,null,0,0,now,zone))
    }
}

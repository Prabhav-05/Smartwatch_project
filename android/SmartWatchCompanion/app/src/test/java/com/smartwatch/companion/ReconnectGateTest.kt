package com.smartwatch.companion

import org.junit.Assert.*
import org.junit.Test

class ReconnectGateTest {
    @Test fun queuedScanResultsClaimOnlyOneDirectConnection() {
        val gate = ReconnectGate()
        gate.beginAttempt(background = true)
        val scan = gate.beginScan()!!
        assertTrue(gate.claimScan(scan))
        repeat(20) { assertFalse(gate.claimScan(scan)) }
        assertFalse(gate.isScanning())
        assertNull(gate.beginScan())
    }
    @Test fun scanCallbacksFromAnOldScanCannotReplaceAClient() {
        val gate = ReconnectGate()
        val old = gate.beginScan()!!
        gate.stopScan()
        val next = gate.beginScan()!!
        assertFalse(gate.claimScan(old))
        assertFalse(gate.failScan(old))
        assertTrue(gate.isCurrentScan(next))
        assertTrue(gate.claimScan(next))
    }
    @Test fun directConnectionAndLinkSetupBlockScheduledRescans() {
        val gate = ReconnectGate()
        gate.beginAttempt(background = false)
        assertNull(gate.beginScan())
        gate.connected()
        assertNull(gate.beginScan())
        gate.closed()
        assertNotNull(gate.beginScan())
    }
    @Test fun backgroundConnectionWinningTheRaceInvalidatesPendingScanResults() {
        val gate = ReconnectGate()
        gate.beginAttempt(background = true)
        val scan = gate.beginScan()!!
        gate.connected()
        assertFalse(gate.claimScan(scan))
        gate.stopScan()
        assertFalse(gate.isScanning())
    }
}

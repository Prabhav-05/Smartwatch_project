package com.smartwatch.companion

import org.junit.Assert.*
import org.junit.Test

class TransportRegressionTest {
    @Test fun structuredTextKeepsFlagsAndNumericFieldsAtEveryUsableBudget() {
        val text = "అ😀".repeat(100)
        val messages = listOf(
            WatchProtocol.media(text, text, true) to listOf(3),
            WatchProtocol.navigation(text, text, text) to listOf(1),
            WatchProtocol.event(3, 1760000000, 1760003600, true, text, text) to listOf(1, 2, 3, 4),
            "WX|31|2|1|35|24|62|$text|$text" to listOf(1, 2, 3, 4, 5, 6)
        )
        for ((message, required) in messages) for (budget in 20..244) {
            val fitted = WatchProtocol.fitPayload(message, budget) ?: continue
            assertTrue(fitted.toByteArray().size <= minOf(240, budget))
            assertFalse(fitted.contains('\uFFFD'))
            val before = message.split('|'); val after = fitted.split('|')
            assertEquals(before.size, after.size)
            required.forEach { assertEquals(before[it], after[it]) }
        }
    }

    @Test fun sequenceEnvelopeIsIncludedAndFixedMessagesAreNeverClipped() {
        val original = "SEQ|4294967295|" + WatchProtocol.media("😀".repeat(100), "అ".repeat(100), false)
        val fitted = WatchProtocol.fitPayload(original, 40)!!
        assertTrue(fitted.startsWith("SEQ|4294967295|MEDIA|"))
        assertTrue(fitted.endsWith("|0"))
        assertTrue(fitted.toByteArray().size <= 40)
        val config = WatchProtocol.config(WatchSettings(-17.3f, 78.6f, 8000, 10000, 70, 0, true, 22, 0, 7, 30, false, 2))
        assertNull(WatchProtocol.fitPayload(config, 20))
        assertEquals(config, WatchProtocol.fitPayload(config, 240))
        assertNull(WatchProtocol.fitPayload("SEQ|1|CALL|0", 8))
    }

    @Test fun ownerInfoIsVersionedAndBuildIdentityIsStrict() {
        assertNull(WatchProtocol.deviceInfo("INFO|1|12345678|15"))
        assertNull(WatchProtocol.deviceInfo("INFO|2|1234567|15"))
        assertNull(WatchProtocol.deviceInfo("INFO|2|12345678|-1"))
        val info = WatchProtocol.deviceInfo("INFO|2|89ABCDEF|15")!!
        assertEquals("89abcdef", info.build)
        assertTrue(info.receipts && info.ownerBoundOta && info.healthy && info.authorizedOwner)
        assertFalse(WatchProtocol.deviceInfo("INFO|2|89abcdef|11")!!.healthy)
    }

    @Test fun saturationPreservesLatestCallEndAndCountsOnlyQueuedItems() {
        val queue = OutboundQueue<String>(4)
        repeat(4) { assertTrue(queue.offer("notification$it", null, 0)) }
        assertTrue(queue.offer("CALL|1|Name|Phone", "CALL", 100))
        assertTrue(queue.offer("CALL|0", "CALL", 100))
        assertEquals(4, queue.size())
        repeat(50) { assertFalse(queue.offer("overflow", null, 0)) }
        assertEquals("CALL|0", queue.poll())
        repeat(3) { assertNotNull(queue.poll()) }
        assertNull(queue.poll())
        assertEquals(0, queue.size())
    }

    @Test fun coalescingAndAgendaReplacementStayBoundedAndOrdered() {
        val queue = OutboundQueue<String>(4)
        repeat(1000) { queue.offer("MEDIA$it", "MEDIA", 20) }
        assertEquals(1, queue.size())
        queue.offer("old event", "EVT:0", 40)
        queue.removePrefix("EVT:")
        queue.offer("reset", "AGENDA", 40)
        queue.offer("new event", "EVT:0", 40)
        assertEquals("reset", queue.poll())
        assertEquals("new event", queue.poll())
        assertEquals("MEDIA999", queue.poll())
        assertEquals(0, queue.size())
    }

    @Test fun lateGattCallbacksCannotCompleteAnotherConnectionOrAttribute() {
        val gate = GattSessionGate<Any>(); val first = Any(); val second = Any()
        gate.attach(first)
        val firstToken = gate.begin(first, "RX")!!
        assertNull(gate.complete(first, "OTA"))
        assertNull(gate.begin(first, "OTA")) // One stack operation only.
        gate.attach(second)
        val secondToken = gate.begin(second, "RX")!!
        assertNull(gate.complete(first, "RX"))
        gate.finish(firstToken)
        assertEquals(secondToken, gate.complete(second, "RX"))
        assertNull(gate.complete(second, "RX"))
    }

    @Test fun timedOutGattClientMustBeReplacedBeforeMoreWrites() {
        val gate = GattSessionGate<Any>(); val old = Any(); val next = Any()
        gate.attach(old); gate.begin(old, "RX")
        gate.retire(old)
        assertFalse(gate.isCurrent(old))
        assertNull(gate.complete(old, "RX"))
        assertNull(gate.begin(old, "RX"))
        gate.attach(next)
        assertTrue(gate.isCurrent(next))
        assertNotNull(gate.begin(next, "RX"))
        gate.retire(old)
        assertTrue(gate.isCurrent(next))
    }

    @Test fun removalReplacementAndKeyReuseInvalidateOldNotificationDelivery() {
        val revisions = NotificationRevisions()
        val old = revisions.posted("chat")
        val latest = revisions.posted("chat")
        assertFalse(revisions.isCurrent("chat", old))
        assertTrue(revisions.isCurrent("chat", latest))
        revisions.removed("chat")
        val recreated = revisions.posted("chat")
        assertFalse(revisions.isCurrent("chat", latest))
        assertTrue(revisions.isCurrent("chat", recreated))
        revisions.clear()
        assertFalse(revisions.isCurrent("chat", recreated))
        val unchanged = revisions.posted("same", "message")
        assertEquals(unchanged, revisions.posted("same", "message"))
        assertTrue(revisions.isCurrent("same", unchanged))
        revisions.posted("same", "changed message")
        assertFalse(revisions.isCurrent("same", unchanged))
    }
}

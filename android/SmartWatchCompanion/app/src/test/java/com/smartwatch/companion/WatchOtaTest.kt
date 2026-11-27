package com.smartwatch.companion

import org.junit.Assert.*
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.InputStream

class WatchOtaTest {
    private fun image(): ByteArray = ByteArray(64 * 1024).also {
        it[0] = 0xE9.toByte(); it[12] = 5
        byteArrayOf(0x32, 0x54, 0xCD.toByte(), 0xAB.toByte()).copyInto(it, 32)
        byteArrayOf(0x89.toByte(), 0xAB.toByte(), 0xCD.toByte(), 0xEF.toByte()).copyInto(it, 176)
    }

    @Test fun validImageIdentityComesFromAppElfSha() {
        val firmware = image()
        assertNull(WatchOta.check(firmware))
        assertArrayEquals(firmware, WatchOta.readImage(ByteArrayInputStream(firmware)))
        assertEquals("89abcdef", WatchOta.buildId(firmware))
        assertNotNull(WatchOta.check(firmware.copyOf(100)))
        firmware[12] = 0
        assertNotNull(WatchOta.check(firmware))
        assertNull(WatchOta.buildId(firmware))
    }
    @Test fun oversizedProviderStopsAtOneSlotPlusOneByte() {
        val slot = 1280 * 1024
        var consumed = 0
        val provider = object : InputStream() {
            override fun read(): Int { consumed++; return 0 }
            override fun read(b: ByteArray, off: Int, len: Int): Int { consumed += len; return len }
        }
        try { WatchOta.readImage(provider); fail("Oversized input accepted") }
        catch (_: IllegalArgumentException) { assertEquals(slot + 1, consumed) }
    }
    @Test fun zeroLengthProviderReadDoesNotSpinForever() {
        val expected = image(); val bytes = ByteArrayInputStream(expected)
        var initial = true
        val provider = object : InputStream() {
            override fun read(): Int = bytes.read()
            override fun read(b: ByteArray, off: Int, len: Int): Int =
                if (initial) { initial = false; 0 } else bytes.read(b, off, len)
        }
        assertArrayEquals(expected, WatchOta.readImage(provider))
    }
    @Test fun malformedFactoryAndConflictingUpdaterErrorsRemainExplicit() {
        val factory = image().also { it[32] = 0 }
        assertTrue(WatchOta.check(factory)!!.contains("factory"))
        assertTrue(WatchOta.statusText(8).contains("different"))
        assertTrue(WatchOta.statusText(9).contains("already"))
    }
}

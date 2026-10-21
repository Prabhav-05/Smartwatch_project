package com.smartwatch.companion

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class WatchProtocolTest {

    @Test
    fun `notification is tagged and pipes in text are neutralised`() {
        assertEquals("NOTIF|WhatsApp|Mom: on my way", WatchProtocol.notification("WhatsApp", "Mom: on my way"))
        // An app named like a command can no longer be mistaken for one.
        assertEquals("NOTIF|FIND|hi", WatchProtocol.notification("FIND", "hi"))
        assertEquals("NOTIF|A/B|x/y z", WatchProtocol.notification("A|B", "x|y\nz"))
    }

    @Test
    fun `config has the 12 fields the firmware expects`() {
        val s = WatchSettings(17.385f, 78.4867f, 8000, 10000, 70, 80, true, 22, 0, 7, 30, false, 2)
        val msg = WatchProtocol.config(s)
        assertEquals("CONFIG|17.385|78.4867|8000|10000|70|80|1|22:00|07:30|0|2|1", msg)
        assertEquals(13, msg.split('|').size)  // tag + 12 fields, AOD mode last
        val off = WatchProtocol.config(s.copy(aodMode = WatchProtocol.Aod.OFF))
        assertTrue(off.endsWith("|0"))
    }

    @Test
    fun `phone battery carries the charging flag`() {
        assertEquals("BATT|82|1", WatchProtocol.phoneBattery(82, true))
        assertEquals("BATT|7|0", WatchProtocol.phoneBattery(7, false))
    }

    @Test
    fun `time carries utc seconds and a sane offset`() {
        val msg = WatchProtocol.time(1_760_689_000_000L)
        val f = msg.split('|')
        assertEquals("TIME", f[0])
        assertEquals("1760689000", f[1])
        val offset = f[2].toInt()
        assertTrue(offset in -14 * 3600..14 * 3600)
    }

    @Test
    fun `media flag and empty command bodies`() {
        assertEquals("MEDIA|Arijit|Kesariya|1", WatchProtocol.media("Arijit", "Kesariya", true))
        assertEquals("REQ|", WatchProtocol.message(WatchProtocol.TAG_REQUEST))
    }

    @Test
    fun `utf8 truncation never splits a character`() {
        val ascii = "a".repeat(300)
        assertEquals(240, WatchProtocol.truncateUtf8(ascii).toByteArray(Charsets.UTF_8).size)

        // Telugu letters are 3 bytes each: 100 of them = 300 bytes.
        val telugu = "అ".repeat(100)
        val cut = WatchProtocol.truncateUtf8(telugu)
        val bytes = cut.toByteArray(Charsets.UTF_8)
        assertTrue(bytes.size <= 240)
        assertEquals(0, bytes.size % 3)
        assertTrue(cut.all { it == 'అ' })

        // Emoji are 4 bytes (a surrogate pair in Java strings).
        val emoji = "x" + "😀".repeat(80)
        val cutEmoji = WatchProtocol.truncateUtf8(emoji)
        assertTrue(cutEmoji.toByteArray(Charsets.UTF_8).size <= 240)
        assertTrue(!cutEmoji.contains('�'))

        assertEquals("short", WatchProtocol.truncateUtf8("short"))
    }

    @Test
    fun `steps are read little-endian`() {
        val payload = byteArrayOf(101, 0x60, 0x18, 0x00, 0x00)  // 0x1860 = 6240
        assertEquals(6240L, WatchProtocol.readUInt32LE(payload, 1))
        assertEquals(-1L, WatchProtocol.readUInt32LE(byteArrayOf(101, 1), 1))
        val big = byteArrayOf(101, 0xFF.toByte(), 0xFF.toByte(), 0xFF.toByte(), 0x7F)
        assertEquals(0x7FFFFFFFL, WatchProtocol.readUInt32LE(big, 1))
    }

    @Test
    fun `weather codes map onto watch icons`() {
        assertEquals(WeatherRepository.WX_CLEAR, WeatherRepository.iconFor(0))
        assertEquals(WeatherRepository.WX_PARTLY, WeatherRepository.iconFor(2))
        assertEquals(WeatherRepository.WX_FOG, WeatherRepository.iconFor(45))
        assertEquals(WeatherRepository.WX_RAIN, WeatherRepository.iconFor(81))
        assertEquals(WeatherRepository.WX_THUNDER, WeatherRepository.iconFor(95))
        assertEquals(WeatherRepository.WX_CLOUDY, WeatherRepository.iconFor(1234))
        // Every description must fit the watch's 23-char field.
        for (code in listOf(0, 1, 2, 3, 45, 51, 53, 55, 56, 61, 63, 65, 66, 71, 73, 75, 77, 80, 81, 82, 85, 95, 96)) {
            assertTrue(WeatherRepository.describe(code).length <= 23)
        }
    }

    @Test
    fun `weather message round trips through the cache`() {
        val w = WeatherRepository.Weather(31, 1, true, 33, 24, 62, "Partly cloudy", "Hyderabad", 1000L)
        val msg = w.toWatchMessage()
        assertEquals("WX|31|1|1|33|24|62|Partly cloudy|Hyderabad", msg)
        val back = WeatherRepository.fromWatchMessage(msg, 1000L)
        assertNotNull(back)
        assertEquals(w, back)
        assertNull(WeatherRepository.fromWatchMessage("garbage", 0L))
    }
}

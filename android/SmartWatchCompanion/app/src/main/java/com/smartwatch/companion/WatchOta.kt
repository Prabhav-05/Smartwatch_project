package com.smartwatch.companion

import kotlinx.coroutines.flow.MutableStateFlow
import java.io.InputStream

/** Progress of a firmware update over Bluetooth (see ota.h on the watch). */
sealed class OtaState {
    object Idle : OtaState()
    data class Running(val sent: Int, val total: Int) : OtaState()
    object Verifying : OtaState()
    object Rebooting : OtaState()
    object Done : OtaState()
    data class Failed(val reason: String) : OtaState()
}

object WatchOta {
    val state = MutableStateFlow<OtaState>(OtaState.Idle)

    private const val APP_SLOT_BYTES = 1280 * 1024  // app0 / app1 in the watch's partition table
    private const val ESP_CHIP_ID_ESP32C3 = 5
    private const val APP_DESC_OFFSET = 32           // esp_app_desc_t after the image + segment headers
    private const val APP_DESC_MAGIC = 0xABCD5432L

    /** Read at most one application slot plus a sentinel byte; never readBytes() on a provider. */
    fun readImage(input: InputStream): ByteArray {
        val output = java.io.ByteArrayOutputStream()
        val buffer = ByteArray(8192)
        var total = 0
        while (true) {
            val count = input.read(buffer, 0, minOf(buffer.size, APP_SLOT_BYTES + 1 - total))
            if (count < 0) break
            if (count == 0) { // Defend against providers that return zero without EOF.
                val next = input.read()
                if (next < 0) break
                total++
                require(total <= APP_SLOT_BYTES) { "The selected file is larger than the watch's firmware slot" }
                output.write(next)
                continue
            }
            total += count
            require(total <= APP_SLOT_BYTES) { "The selected file is larger than the watch's firmware slot" }
            output.write(buffer, 0, count)
        }
        return output.toByteArray()
    }

    fun buildId(image: ByteArray): String? {
        if (check(image) != null) return null
        return image.copyOfRange(176, 180).joinToString("") { "%02x".format(it.toInt() and 255) }
    }

    /** Null if [image] is watch firmware (an ESP32-C3 *app* image), else why not.
     *  firmware.factory.bin starts with the bootloader instead and must not go
     *  into the app slot. */
    fun check(image: ByteArray): String? {
        if (image.size < 64 * 1024 || image.size > APP_SLOT_BYTES) return "That's not a watch firmware file (wrong size)"
        if (image[0] != 0xE9.toByte()) return "That's not an ESP32 firmware image"
        val chip = (image[12].toInt() and 0xFF) or ((image[13].toInt() and 0xFF) shl 8)
        if (chip != ESP_CHIP_ID_ESP32C3) return "That firmware is for a different ESP32 chip"
        if (WatchProtocol.readUInt32LE(image, APP_DESC_OFFSET) != APP_DESC_MAGIC)
            return "Pick firmware.bin, not firmware.factory.bin"
        return null
    }

    /** "Oct 21 2026 14:03:11" from the image's app description, or null. */
    fun buildStamp(image: ByteArray): String? {
        if (check(image) != null) return null
        fun field(offset: Int, len: Int): String =
            String(image, offset, len, Charsets.US_ASCII).substringBefore('\u0000').trim()
        val time = field(APP_DESC_OFFSET + 80, 16)   // esp_app_desc_t.time
        val date = field(APP_DESC_OFFSET + 96, 16)   // esp_app_desc_t.date
        return "$date $time".trim().ifEmpty { null }
    }

    fun statusText(status: Int): String = when (status) {
        1 -> "The watch lost track of the update"
        2 -> "The firmware doesn't fit the watch"
        3 -> "The watch couldn't start the update"
        4 -> "A piece of the firmware got lost — try again closer to the watch"
        5 -> "The watch couldn't write the firmware"
        6 -> "The firmware failed the watch's check — nothing was changed"
        7 -> "The transfer stalled"
        8 -> "The updater belongs to a different connected device"
        9 -> "The watch is already receiving an update; wait for it to finish"
        else -> "Update failed (error $status)"
    }
}

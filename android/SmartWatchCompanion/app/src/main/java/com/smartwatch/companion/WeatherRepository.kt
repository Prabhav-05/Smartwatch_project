package com.smartwatch.companion

import android.content.Context
import android.location.Geocoder
import android.util.Log
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale
import kotlin.math.roundToInt

/**
 * Fetches current weather on the phone (Open-Meteo, HTTPS, no API key) and
 * turns it into the watch's "WX|…" message. The watch has no WiFi — the phone
 * does all the networking and pushes the finished result over BLE.
 */
object WeatherRepository {
    private const val TAG = "Weather"

    // Icon ids — must match WeatherIcon in firmware/smartwatch/protocol_parse.h
    const val WX_CLEAR = 0
    const val WX_PARTLY = 1
    const val WX_CLOUDY = 2
    const val WX_FOG = 3
    const val WX_DRIZZLE = 4
    const val WX_RAIN = 5
    const val WX_SNOW = 6
    const val WX_THUNDER = 7

    data class Weather(
        val tempC: Int,
        val icon: Int,
        val isDay: Boolean,
        val hiC: Int,
        val loC: Int,
        val humidity: Int,
        val condition: String,
        val place: String,
        val fetchedAtMs: Long
    ) {
        fun toWatchMessage(): String = WatchProtocol.message(
            WatchProtocol.TAG_WEATHER,
            tempC, icon, if (isDay) 1 else 0, hiC, loC, humidity,
            condition.take(23), place.take(23)
        )
    }

    /** Fetch weather for [lat]/[lon]. Returns null on any network/parse error. */
    suspend fun fetch(context: Context, lat: Float, lon: Float): Weather? = withContext(Dispatchers.IO) {
        val url = String.format(
            Locale.US,
            "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f" +
                "&current=temperature_2m,relative_humidity_2m,weather_code,is_day" +
                "&daily=temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=1",
            lat, lon
        )
        try {
            val conn = (URL(url).openConnection() as HttpURLConnection).apply {
                connectTimeout = 10_000
                readTimeout = 10_000
                setRequestProperty("User-Agent", "SmartWatchCompanion/1.0")
            }
            val body = try {
                if (conn.responseCode != 200) {
                    Log.w(TAG, "HTTP ${conn.responseCode}")
                    return@withContext null
                }
                conn.inputStream.bufferedReader().use { it.readText() }
            } finally {
                conn.disconnect()
            }

            val json = JSONObject(body)
            val current = json.getJSONObject("current")
            val daily = json.getJSONObject("daily")
            val code = current.getInt("weather_code")
            Weather(
                tempC = current.getDouble("temperature_2m").roundToInt(),
                icon = iconFor(code),
                isDay = current.optInt("is_day", 1) == 1,
                hiC = daily.getJSONArray("temperature_2m_max").getDouble(0).roundToInt(),
                loC = daily.getJSONArray("temperature_2m_min").getDouble(0).roundToInt(),
                humidity = current.optInt("relative_humidity_2m", -1),
                condition = describe(code),
                place = placeName(context, lat, lon),
                fetchedAtMs = System.currentTimeMillis()
            )
        } catch (e: Exception) {
            Log.w(TAG, "Weather fetch failed: ${e.message}")
            null
        }
    }

    /** City name for the coordinates, in English so the watch font can show it. */
    @Suppress("DEPRECATION")
    private fun placeName(context: Context, lat: Float, lon: Float): String = try {
        if (!Geocoder.isPresent()) "" else {
            val a = Geocoder(context, Locale.ENGLISH).getFromLocation(lat.toDouble(), lon.toDouble(), 1)?.firstOrNull()
            (a?.locality ?: a?.subAdminArea ?: a?.adminArea ?: "").trim()
        }
    } catch (e: Exception) {
        ""
    }

    /** WMO weather code → watch icon. */
    fun iconFor(code: Int): Int = when (code) {
        0, 1 -> WX_CLEAR
        2 -> WX_PARTLY
        3 -> WX_CLOUDY
        45, 48 -> WX_FOG
        51, 53, 55, 56, 57 -> WX_DRIZZLE
        61, 63, 65, 66, 67, 80, 81, 82 -> WX_RAIN
        71, 73, 75, 77, 85, 86 -> WX_SNOW
        95, 96, 99 -> WX_THUNDER
        else -> WX_CLOUDY
    }

    /** WMO weather code → short English text (fits the watch's 23 chars). */
    fun describe(code: Int): String = when (code) {
        0 -> "Clear"
        1 -> "Mostly clear"
        2 -> "Partly cloudy"
        3 -> "Overcast"
        45, 48 -> "Fog"
        51 -> "Light drizzle"
        53 -> "Drizzle"
        55 -> "Heavy drizzle"
        56, 57 -> "Freezing drizzle"
        61 -> "Light rain"
        63 -> "Rain"
        65 -> "Heavy rain"
        66, 67 -> "Freezing rain"
        71 -> "Light snow"
        73 -> "Snow"
        75 -> "Heavy snow"
        77 -> "Snow grains"
        80 -> "Light showers"
        81 -> "Showers"
        82 -> "Heavy showers"
        85, 86 -> "Snow showers"
        95 -> "Thunderstorm"
        96, 99 -> "Storm with hail"
        else -> "Cloudy"
    }

    /** Parse a cached "WX|…" message back into fields for the dashboard. */
    fun fromWatchMessage(msg: String, fetchedAtMs: Long): Weather? {
        val f = msg.split('|')
        if (f.size < 9 || f[0] != WatchProtocol.TAG_WEATHER) return null
        return try {
            Weather(
                tempC = f[1].toInt(), icon = f[2].toInt(), isDay = f[3] == "1",
                hiC = f[4].toInt(), loC = f[5].toInt(), humidity = f[6].toInt(),
                condition = f[7], place = f[8], fetchedAtMs = fetchedAtMs
            )
        } catch (e: NumberFormatException) {
            null
        }
    }
}

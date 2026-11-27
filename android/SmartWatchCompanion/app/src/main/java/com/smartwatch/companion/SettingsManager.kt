package com.smartwatch.companion

import android.content.Context
import androidx.datastore.core.DataStore
import androidx.datastore.preferences.core.*
import androidx.datastore.preferences.preferencesDataStore
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map

val Context.dataStore: DataStore<Preferences> by preferencesDataStore(name = "settings")

class SettingsManager(private val context: Context) {

    companion object {
        val ALLOWED_APPS = stringSetPreferencesKey("allowed_apps")
        val WATCH_BATTERY = intPreferencesKey("watch_battery")
        val PHONE_BATTERY = intPreferencesKey("phone_battery")
        val LAST_RSSI = intPreferencesKey("last_rssi")
        val LAST_NOTIF_APP = stringPreferencesKey("last_notif_app")
        val LAST_NOTIF_TEXT = stringPreferencesKey("last_notif_text")

        val WEATHER_LAT = floatPreferencesKey("weather_lat")
        val WEATHER_LON = floatPreferencesKey("weather_lon")
        val SCREEN_TIMEOUT = intPreferencesKey("screen_timeout")

        val STEP_GOAL = intPreferencesKey("step_goal")
        val VIBRATION_STRENGTH = intPreferencesKey("vibration_strength")
        val AUTO_BRIGHTNESS = booleanPreferencesKey("auto_brightness")
        val CALENDAR_IDS = stringSetPreferencesKey("calendar_ids")
        val CALENDARS_CHOSEN = booleanPreferencesKey("calendars_chosen")
        val BRIGHTNESS = intPreferencesKey("brightness")
        // App-only presentation preferences. Excluded from watchSettingsFlow.
        val APP_THEME = intPreferencesKey("app_theme")
        val DYNAMIC_COLORS = booleanPreferencesKey("dynamic_colors")
        val DND_ENABLED = booleanPreferencesKey("dnd_enabled")
        val DND_START_HOUR = intPreferencesKey("dnd_start_hour")
        val DND_START_MIN = intPreferencesKey("dnd_start_min")
        val DND_END_HOUR = intPreferencesKey("dnd_end_hour")
        val DND_END_MIN = intPreferencesKey("dnd_end_min")
        val UNITS_IMPERIAL = booleanPreferencesKey("units_imperial")
        val WATCHFACE_STYLE = intPreferencesKey("watchface_style")
        val AOD_MODE = intPreferencesKey("aod_mode")
        val WATCH_CHARGING = booleanPreferencesKey("watch_charging")

        // Weather the phone fetched and pushed to the watch ("WX|…" message)
        val WEATHER_CACHE = stringPreferencesKey("weather_cache")
        val WEATHER_CACHE_TIME = longPreferencesKey("weather_cache_time")
        val AUTO_LOCATION = booleanPreferencesKey("auto_location")

        // Steps reported by the watch, tagged with the day they belong to
        val WATCH_STEPS = intPreferencesKey("watch_steps")
        val WATCH_STEPS_DAY = stringPreferencesKey("watch_steps_day")

        // History for the app's charts: "yyyy-MM-dd=steps;…" (30 days) and
        // "epochMinutes=pct;…" (7 days of watch battery readings)
        val STEP_HISTORY = stringPreferencesKey("step_history")
        val BATTERY_HISTORY = stringPreferencesKey("battery_history")
        private const val STEP_HISTORY_DAYS = 30
        private const val BATTERY_HISTORY_MS = 7 * 24 * 60 * 60_000L
        private const val BATTERY_SAMPLE_MS = 10 * 60_000L

        private fun parsePairs(s: String?): List<Pair<String, Int>> =
            s.orEmpty().split(';').mapNotNull { e ->
                val i = e.indexOf('=')
                if (i <= 0) null else e.substring(i + 1).toIntOrNull()?.let { e.substring(0, i) to it }
            }

        private fun encodePairs(list: List<Pair<String, Int>>): String =
            list.joinToString(";") { "${it.first}=${it.second}" }

        // The OLED is the watch's biggest load while lit: its current scales
        // with brightness and with how long it stays bright.
        const val DEFAULT_SCREEN_TIMEOUT_MS = 5000
        const val DEFAULT_BRIGHTNESS = 70

        val defaultAllowedApps = setOf(
            "com.whatsapp",
            "com.whatsapp.w4b",
            "com.google.android.apps.messaging",
            "com.samsung.android.messaging",
            "com.android.messaging",
            "com.google.android.gm",
            "com.microsoft.office.outlook",
            "com.google.android.dialer",
            "com.samsung.android.incallui",
            "com.instagram.android",
            "com.twitter.android",
            "com.facebook.katana",
            "com.facebook.orca",
            "org.telegram.messenger",
            "com.spotify.music",
            "com.google.android.youtube",
            "com.android.chrome",
            "com.google.android.apps.maps"
        )
    }

    val allowedAppsFlow: Flow<Set<String>> = context.dataStore.data
        .map { it[ALLOWED_APPS] ?: defaultAllowedApps }

    private val accentKey = intPreferencesKey("app_accent")
    val appAccentFlow = context.dataStore.data.map { (it[accentKey] ?: 0).coerceIn(0, AppAccent.values().lastIndex) }
    suspend fun setAppAccent(value: Int) = context.dataStore.edit { it[accentKey] = value.coerceIn(0, AppAccent.values().lastIndex); it[DYNAMIC_COLORS] = false }

    val appThemeFlow = context.dataStore.data.map { (it[APP_THEME] ?: 0).coerceIn(0, 2) }
    val dynamicColorsFlow = context.dataStore.data.map { it[DYNAMIC_COLORS] ?: false }
    suspend fun setAppTheme(value: Int) = context.dataStore.edit { it[APP_THEME] = value.coerceIn(0, 2) }
    suspend fun setDynamicColors(value: Boolean) = context.dataStore.edit { it[DYNAMIC_COLORS] = value }

    suspend fun setAllowedApps(apps: Set<String>) {
        context.dataStore.edit { it[ALLOWED_APPS] = apps }
    }

    val weatherLatFlow: Flow<Float> = context.dataStore.data.map { it[WEATHER_LAT] ?: 17.3850f }
    val weatherLonFlow: Flow<Float> = context.dataStore.data.map { it[WEATHER_LON] ?: 78.4867f }
    val screenTimeoutFlow: Flow<Int> = context.dataStore.data.map { it[SCREEN_TIMEOUT] ?: DEFAULT_SCREEN_TIMEOUT_MS }

    suspend fun setWeatherCoords(lat: Float, lon: Float) {
        context.dataStore.edit { p -> p[WEATHER_LAT] = lat; p[WEATHER_LON] = lon }
    }
    suspend fun setScreenTimeout(timeout: Int) {
        context.dataStore.edit { it[SCREEN_TIMEOUT] = timeout }
    }

    val stepGoalFlow: Flow<Int> = context.dataStore.data.map { it[STEP_GOAL] ?: 8000 }
    val vibrationStrengthFlow: Flow<Int> = context.dataStore.data.map { it[VIBRATION_STRENGTH] ?: 70 }
    val autoBrightnessFlow: Flow<Boolean> = context.dataStore.data.map { it[AUTO_BRIGHTNESS] ?: true }
    val calendarIdsFlow: Flow<Set<String>?> = context.dataStore.data.map { if (it[CALENDARS_CHOSEN] == true) it[CALENDAR_IDS].orEmpty() else null }
    suspend fun setCalendarIds(ids: Set<String>) = context.dataStore.edit { it[CALENDAR_IDS] = ids; it[CALENDARS_CHOSEN] = true }
    suspend fun setAutoBrightness(v: Boolean) = context.dataStore.edit { it[AUTO_BRIGHTNESS] = v }
    suspend fun acceptWatchBrightness(base: Int, automatic: Boolean) = context.dataStore.edit { it[BRIGHTNESS] = base.coerceIn(0,100); it[AUTO_BRIGHTNESS] = automatic }
    val brightnessFlow: Flow<Int> = context.dataStore.data.map { it[BRIGHTNESS] ?: DEFAULT_BRIGHTNESS }
    val dndEnabledFlow: Flow<Boolean> = context.dataStore.data.map { it[DND_ENABLED] ?: false }
    val dndStartHourFlow: Flow<Int> = context.dataStore.data.map { it[DND_START_HOUR] ?: 22 }
    val dndStartMinFlow: Flow<Int> = context.dataStore.data.map { it[DND_START_MIN] ?: 0 }
    val dndEndHourFlow: Flow<Int> = context.dataStore.data.map { it[DND_END_HOUR] ?: 7 }
    val dndEndMinFlow: Flow<Int> = context.dataStore.data.map { it[DND_END_MIN] ?: 0 }
    val unitsImperialFlow: Flow<Boolean> = context.dataStore.data.map { it[UNITS_IMPERIAL] ?: false }
    val watchfaceStyleFlow: Flow<Int> = context.dataStore.data.map { it[WATCHFACE_STYLE] ?: 0 }

    suspend fun setStepGoal(v: Int) = context.dataStore.edit { it[STEP_GOAL] = v }
    suspend fun setVibrationStrength(v: Int) = context.dataStore.edit { it[VIBRATION_STRENGTH] = v }
    suspend fun setBrightness(v: Int) = context.dataStore.edit { it[BRIGHTNESS] = v }
    suspend fun setDndEnabled(v: Boolean) = context.dataStore.edit { it[DND_ENABLED] = v }
    suspend fun setDndStart(h: Int, m: Int) = context.dataStore.edit { p -> p[DND_START_HOUR] = h; p[DND_START_MIN] = m }
    suspend fun setDndEnd(h: Int, m: Int) = context.dataStore.edit { p -> p[DND_END_HOUR] = h; p[DND_END_MIN] = m }
    suspend fun setUnitsImperial(v: Boolean) = context.dataStore.edit { it[UNITS_IMPERIAL] = v }
    suspend fun setWatchfaceStyle(v: Int) = context.dataStore.edit { it[WATCHFACE_STYLE] = v }

    val aodModeFlow: Flow<Int> = context.dataStore.data.map { it[AOD_MODE] ?: WatchProtocol.Aod.SMART }
    suspend fun setAodMode(v: Int) = context.dataStore.edit { it[AOD_MODE] = v }

    val watchChargingFlow: Flow<Boolean> = context.dataStore.data.map { it[WATCH_CHARGING] ?: false }
    suspend fun setWatchBattery(pct: Int, charging: Boolean) = context.dataStore.edit { p ->
        p[WATCH_BATTERY] = pct; p[WATCH_CHARGING] = charging
    }

    val watchBatteryFlow: Flow<Int> = context.dataStore.data.map { it[WATCH_BATTERY] ?: -1 }
    val phoneBatteryFlow: Flow<Int> = context.dataStore.data.map { it[PHONE_BATTERY] ?: -1 }
    val lastRssiFlow: Flow<Int> = context.dataStore.data.map { it[LAST_RSSI] ?: 0 }

    suspend fun setWatchBattery(v: Int) = context.dataStore.edit { it[WATCH_BATTERY] = v }
    suspend fun setPhoneBattery(v: Int) = context.dataStore.edit { it[PHONE_BATTERY] = v }
    suspend fun setLastRssi(v: Int) = context.dataStore.edit { it[LAST_RSSI] = v }

    val lastNotifAppFlow: Flow<String> = context.dataStore.data.map { it[LAST_NOTIF_APP] ?: "" }
    val lastNotifTextFlow: Flow<String> = context.dataStore.data.map { it[LAST_NOTIF_TEXT] ?: "" }
    suspend fun setLastNotif(app: String, text: String) = context.dataStore.edit { p ->
        p[LAST_NOTIF_APP] = app; p[LAST_NOTIF_TEXT] = text
    }

    // ---- Weather cache -----------------------------------------------------
    val weatherCacheFlow: Flow<String> = context.dataStore.data.map { it[WEATHER_CACHE] ?: "" }
    val weatherCacheTimeFlow: Flow<Long> = context.dataStore.data.map { it[WEATHER_CACHE_TIME] ?: 0L }
    suspend fun setWeatherCache(message: String, timeMs: Long) = context.dataStore.edit { p ->
        p[WEATHER_CACHE] = message; p[WEATHER_CACHE_TIME] = timeMs
    }

    val autoLocationFlow: Flow<Boolean> = context.dataStore.data.map { it[AUTO_LOCATION] ?: true }
    suspend fun setAutoLocation(v: Boolean) = context.dataStore.edit { it[AUTO_LOCATION] = v }

    // ---- Steps from the watch ----------------------------------------------
    val watchStepsFlow: Flow<Int> = context.dataStore.data.map { it[WATCH_STEPS] ?: -1 }
    val watchStepsDayFlow: Flow<String> = context.dataStore.data.map { it[WATCH_STEPS_DAY] ?: "" }
    suspend fun setWatchSteps(steps: Int, day: String) = context.dataStore.edit { p ->
        p[WATCH_STEPS] = steps; p[WATCH_STEPS_DAY] = day
        // The watch counts up through the day and starts over at midnight, so
        // the last report of a day is that day's total.
        val days = parsePairs(p[STEP_HISTORY]).filter { it.first != day } + (day to steps)
        p[STEP_HISTORY] = encodePairs(days.sortedBy { it.first }.takeLast(STEP_HISTORY_DAYS))
    }

    // ---- History for the charts ----------------------------------------------
    /** (yyyy-MM-dd, steps), oldest first. */
    val stepHistoryFlow: Flow<List<Pair<String, Int>>> =
        context.dataStore.data.map { parsePairs(it[STEP_HISTORY]) }

    /** (epoch ms, watch battery %), oldest first. */
    val batteryHistoryFlow: Flow<List<Pair<Long, Int>>> = context.dataStore.data.map { p ->
        parsePairs(p[BATTERY_HISTORY]).mapNotNull { (min, pct) -> min.toLongOrNull()?.let { it * 60_000L to pct } }
    }

    suspend fun recordWatchBattery(pct: Int, nowMs: Long) = context.dataStore.edit { p ->
        if (pct !in 0..100) return@edit
        val samples = parsePairs(p[BATTERY_HISTORY])
        val last = samples.lastOrNull()
        val lastMs = (last?.first?.toLongOrNull() ?: 0L) * 60_000L
        if (last != null && last.second == pct && nowMs - lastMs < BATTERY_SAMPLE_MS) return@edit
        val cutoff = (nowMs - BATTERY_HISTORY_MS) / 60_000L
        val kept = samples.filter { (it.first.toLongOrNull() ?: 0L) >= cutoff }
        p[BATTERY_HISTORY] = encodePairs(kept + ((nowMs / 60_000L).toString() to pct))
    }

    /** Everything CONFIG carries, as one flow (emits on any change). */
    val watchSettingsFlow: Flow<WatchSettings> = context.dataStore.data.map { p ->
        WatchSettings(
            lat = p[WEATHER_LAT] ?: 17.3850f,
            lon = p[WEATHER_LON] ?: 78.4867f,
            screenTimeoutMs = p[SCREEN_TIMEOUT] ?: DEFAULT_SCREEN_TIMEOUT_MS,
            stepGoal = p[STEP_GOAL] ?: 8000,
            vibration = p[VIBRATION_STRENGTH] ?: 70,
            brightness = p[BRIGHTNESS] ?: DEFAULT_BRIGHTNESS,
            dndEnabled = p[DND_ENABLED] ?: false,
            dndStartH = p[DND_START_HOUR] ?: 22,
            dndStartM = p[DND_START_MIN] ?: 0,
            dndEndH = p[DND_END_HOUR] ?: 7,
            dndEndM = p[DND_END_MIN] ?: 0,
            unitsImperial = p[UNITS_IMPERIAL] ?: false,
            watchface = p[WATCHFACE_STYLE] ?: 0,
            aodMode = p[AOD_MODE] ?: WatchProtocol.Aod.SMART,
            autoBrightness = p[AUTO_BRIGHTNESS] ?: true
        )
    }
}

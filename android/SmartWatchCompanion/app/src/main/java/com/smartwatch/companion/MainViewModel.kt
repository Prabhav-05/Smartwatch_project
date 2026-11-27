package com.smartwatch.companion

import android.Manifest
import android.annotation.SuppressLint
import android.app.Application
import android.content.pm.PackageManager
import android.location.Location
import androidx.core.content.ContextCompat
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.google.android.gms.location.LocationServices
import com.google.android.gms.location.Priority
import com.google.android.gms.tasks.CancellationTokenSource
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.*
import kotlinx.coroutines.launch
import kotlinx.coroutines.tasks.await

class MainViewModel(application: Application) : AndroidViewModel(application) {
    private val settingsManager = SettingsManager(application)
    val appAccent = settingsManager.appAccentFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 0)
    fun setAppAccent(value: Int) = viewModelScope.launch { settingsManager.setAppAccent(value) }
    val appTheme = settingsManager.appThemeFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 0)
    val dynamicColors = settingsManager.dynamicColorsFlow.stateIn(viewModelScope, SharingStarted.Eagerly, false)
    fun setAppTheme(value: Int) = viewModelScope.launch { settingsManager.setAppTheme(value) }
    fun setDynamicColors(value: Boolean) = viewModelScope.launch { settingsManager.setDynamicColors(value) }

    val allowedApps = settingsManager.allowedAppsFlow.stateIn(viewModelScope, SharingStarted.Eagerly, SettingsManager.defaultAllowedApps)
    val weatherLat = settingsManager.weatherLatFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 17.3850f)
    val weatherLon = settingsManager.weatherLonFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 78.4867f)
    val screenTimeout = settingsManager.screenTimeoutFlow.stateIn(viewModelScope, SharingStarted.Eagerly, SettingsManager.DEFAULT_SCREEN_TIMEOUT_MS)

    val stepGoal = settingsManager.stepGoalFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 8000)
    val vibrationStrength = settingsManager.vibrationStrengthFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 70)
    val autoBrightness = settingsManager.autoBrightnessFlow.stateIn(viewModelScope, SharingStarted.Eagerly, true)
    fun setAutoBrightness(v: Boolean) { viewModelScope.launch { settingsManager.setAutoBrightness(v) } }
    val brightness = settingsManager.brightnessFlow.stateIn(viewModelScope, SharingStarted.Eagerly, SettingsManager.DEFAULT_BRIGHTNESS)
    val dndEnabled = settingsManager.dndEnabledFlow.stateIn(viewModelScope, SharingStarted.Eagerly, false)
    val dndStartHour = settingsManager.dndStartHourFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 22)
    val dndStartMin = settingsManager.dndStartMinFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 0)
    val dndEndHour = settingsManager.dndEndHourFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 7)
    val dndEndMin = settingsManager.dndEndMinFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 0)
    val unitsImperial = settingsManager.unitsImperialFlow.stateIn(viewModelScope, SharingStarted.Eagerly, false)
    val watchfaceStyle = settingsManager.watchfaceStyleFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 0)

    val watchBattery = settingsManager.watchBatteryFlow.stateIn(viewModelScope, SharingStarted.Eagerly, -1)
    val watchCharging = settingsManager.watchChargingFlow.stateIn(viewModelScope, SharingStarted.Eagerly, false)
    val aodMode = settingsManager.aodModeFlow.stateIn(viewModelScope, SharingStarted.Eagerly, WatchProtocol.Aod.SMART)
    val phoneBattery = settingsManager.phoneBatteryFlow.stateIn(viewModelScope, SharingStarted.Eagerly, -1)
    val rssi = settingsManager.lastRssiFlow.stateIn(viewModelScope, SharingStarted.Eagerly, 0)

    val lastNotifApp = settingsManager.lastNotifAppFlow.stateIn(viewModelScope, SharingStarted.Eagerly, "")
    val lastNotifText = settingsManager.lastNotifTextFlow.stateIn(viewModelScope, SharingStarted.Eagerly, "")

    val stepHistory = settingsManager.stepHistoryFlow.stateIn(viewModelScope, SharingStarted.Eagerly, emptyList())
    val batteryHistory = settingsManager.batteryHistoryFlow.stateIn(viewModelScope, SharingStarted.Eagerly, emptyList())

    /** Firmware update over Bluetooth (runs in the BLE service, not here). */
    val otaState: StateFlow<OtaState> = WatchOta.state

    /** Null once the update has started, else why it can't. */
    fun startOta(image: ByteArray): String? {
        val mgr = BleForegroundService.bleManager ?: return "The Bluetooth service isn't running"
        if (!mgr.isReady) return "Connect the watch first"
        return if (mgr.startOta(image)) null else "An update is already running"
    }

    val watchSteps = settingsManager.watchStepsFlow.stateIn(viewModelScope, SharingStarted.Eagerly, -1)
    val watchStepsDay = settingsManager.watchStepsDayFlow.stateIn(viewModelScope, SharingStarted.Eagerly, "")
    val autoLocation = settingsManager.autoLocationFlow.stateIn(viewModelScope, SharingStarted.Eagerly, true)

    /** Last weather pushed to the watch (null until the first fetch). */
    val weather: StateFlow<WeatherRepository.Weather?> =
        combine(settingsManager.weatherCacheFlow, settingsManager.weatherCacheTimeFlow) { msg, time ->
            if (msg.isEmpty()) null else WeatherRepository.fromWatchMessage(msg, time)
        }.stateIn(viewModelScope, SharingStarted.Eagerly, null)

    private val _weatherRefreshing = MutableStateFlow(false)
    val weatherRefreshing: StateFlow<Boolean> = _weatherRefreshing.asStateFlow()

    private val _connectionState = MutableStateFlow("Disconnected")
    val connectionState: StateFlow<String> = _connectionState.asStateFlow()

    private val _connectionDetail = MutableStateFlow("")
    val connectionDetail: StateFlow<String> = _connectionDetail.asStateFlow()

    fun setConnectionState(state: String) { _connectionState.value = state }
    fun setConnectionDetail(detail: String) { _connectionDetail.value = detail }
    fun setLastRssi(v: Int) { viewModelScope.launch { settingsManager.setLastRssi(v) } }

    fun setLastNotification(appName: String, title: String) {
        viewModelScope.launch { settingsManager.setLastNotif(appName, title) }
    }

    fun toggleApp(app: String) {
        viewModelScope.launch {
            val current = allowedApps.value.toMutableSet()
            if (current.contains(app)) current.remove(app) else current.add(app)
            settingsManager.setAllowedApps(current)
        }
    }

    // Every setter below is picked up by BleForegroundService and synced to the
    // watch automatically (debounced) — no "Sync" tap needed.
    fun setWeatherCoords(lat: Float, lon: Float) = viewModelScope.launch { settingsManager.setWeatherCoords(lat, lon) }
    fun setScreenTimeoutSec(sec: Int) = viewModelScope.launch { settingsManager.setScreenTimeout(sec * 1000) }

    fun setStepGoal(v: Int) = viewModelScope.launch { settingsManager.setStepGoal(v) }
    fun setVibration(v: Int) = viewModelScope.launch { settingsManager.setVibrationStrength(v) }
    fun setBrightness(v: Int) = viewModelScope.launch { settingsManager.setBrightness(v) }
    fun setDndEnabled(v: Boolean) = viewModelScope.launch { settingsManager.setDndEnabled(v) }
    fun setDndStart(h: Int, m: Int) = viewModelScope.launch { settingsManager.setDndStart(h, m) }
    fun setDndEnd(h: Int, m: Int) = viewModelScope.launch { settingsManager.setDndEnd(h, m) }
    fun setUnitsImperial(v: Boolean) = viewModelScope.launch { settingsManager.setUnitsImperial(v) }
    fun setWatchfaceStyle(v: Int) = viewModelScope.launch { settingsManager.setWatchfaceStyle(v) }
    fun setAutoLocation(v: Boolean) = viewModelScope.launch { settingsManager.setAutoLocation(v) }
    fun setAodMode(v: Int) = viewModelScope.launch { settingsManager.setAodMode(v) }

    /** Re-send time, settings, weather and media to the watch now. */
    fun syncAllConfig() {
        BleForegroundService.instance?.fullSync()
    }

    fun resetWatchSteps() {
        BleForegroundService.bleManager?.sendCommand(WatchProtocol.TAG_STEPS_RESET)
    }

    /** Fetch fresh weather (and push it if the watch is connected). */
    fun refreshWeather() {
        if (_weatherRefreshing.value) return
        _weatherRefreshing.value = true
        viewModelScope.launch(Dispatchers.IO) {
            try {
                val svc = BleForegroundService.instance
                if (svc != null) {
                    svc.refreshWeather(force = true)
                } else {
                    val w = WeatherRepository.fetch(getApplication(), weatherLat.value, weatherLon.value)
                    if (w != null) settingsManager.setWeatherCache(w.toWatchMessage(), w.fetchedAtMs)
                }
            } finally {
                _weatherRefreshing.value = false
            }
        }
    }

    fun hasLocationPermission(): Boolean {
        val ctx = getApplication<Application>()
        return ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_COARSE_LOCATION) == PackageManager.PERMISSION_GRANTED ||
            ContextCompat.checkSelfPermission(ctx, Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
    }

    /**
     * Read the phone's location and save it for weather. With [onlyIfMoved],
     * coordinates are only updated after moving more than ~2 km (used when the
     * app opens, so we don't refetch weather for GPS jitter).
     * Returns the location, or null if unavailable.
     */
    @SuppressLint("MissingPermission")
    suspend fun updateLocation(onlyIfMoved: Boolean): Location? {
        if (!hasLocationPermission()) return null
        return try {
            val client = LocationServices.getFusedLocationProviderClient(getApplication<Application>())
            val loc = client.getCurrentLocation(Priority.PRIORITY_BALANCED_POWER_ACCURACY, CancellationTokenSource().token).await()
                ?: return null
            if (onlyIfMoved) {
                val saved = Location("saved").apply {
                    latitude = weatherLat.value.toDouble()
                    longitude = weatherLon.value.toDouble()
                }
                if (saved.distanceTo(loc) < 2_000f) return loc
            }
            settingsManager.setWeatherCoords(loc.latitude.toFloat(), loc.longitude.toFloat())
            loc
        } catch (e: Exception) {
            null
        }
    }

    fun setPhoneBattery(v: Int) = viewModelScope.launch { settingsManager.setPhoneBattery(v) }
    fun setWatchBattery(v: Int) = viewModelScope.launch { settingsManager.setWatchBattery(v) }
}

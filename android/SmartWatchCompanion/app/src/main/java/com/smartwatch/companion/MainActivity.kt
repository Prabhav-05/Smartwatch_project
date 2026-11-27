package com.smartwatch.companion

import android.Manifest
import android.annotation.SuppressLint
import android.content.Intent
import android.content.pm.ApplicationInfo
import android.content.pm.PackageManager
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.drawable.Drawable
import android.location.Location
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.Settings
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.compose.animation.*
import androidx.compose.foundation.*
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.selection.selectable
import java.util.Locale
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.semantics.*
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.app.ActivityCompat
import androidx.core.content.ContextCompat
import androidx.lifecycle.lifecycleScope
import com.google.android.gms.location.LocationServices
import com.google.android.gms.location.Priority
import com.google.android.gms.tasks.CancellationTokenSource
import kotlinx.coroutines.*
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.tasks.await

class MainActivity : ComponentActivity() {
    private val viewModel: MainViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        checkPermissionsAndStart()

        setContent {
            val accent by viewModel.appAccent.collectAsState()
            val appTheme by viewModel.appTheme.collectAsState()
            val dynamicColors by viewModel.dynamicColors.collectAsState()
            val dark = when (appTheme) { 1 -> false; 2 -> true; else -> isSystemInDarkTheme() }
            SmartWatchTheme(darkTheme = dark, useDynamicColor = dynamicColors, accent = AppAccent.values()[accent]) {
                Surface(
                    modifier = Modifier.fillMaxSize(),
                    color = MaterialTheme.colorScheme.background
                ) {
                    DashboardScreen(
                        viewModel = viewModel,
                        onEnableNotificationAccess = {
                            startActivity(Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))
                        },
                        onOpenBluetoothSettings = {
                            startActivity(Intent(Settings.ACTION_BLUETOOTH_SETTINGS))
                        },
                        onOpenAppInfo = {
                            val intent = Intent(Settings.ACTION_APPLICATION_DETAILS_SETTINGS)
                                .setData(Uri.fromParts("package", packageName, null))
                            startActivity(intent)
                        },
                        onForceRescan = { requestConnection(BleForegroundService.ACTION_FORCE_RESCAN) },
                        onConnectBonded = { requestConnection(BleForegroundService.ACTION_CONNECT_BONDED) }
                    )
                }
            }
        }
    }

    override fun onStart() {
        super.onStart()
        AppVisibility.onActivityStarted()
        lifecycleScope.launch { HealthStepSync.sync(applicationContext) }
    }

    override fun onStop() {
        super.onStop()
        AppVisibility.onActivityStopped()
    }

    override fun onResume() {
        super.onResume()
        NotificationService.instance?.pushCallState()
        // Keep weather local: refresh the saved coordinates when the app opens
        // (only saved if you've moved > 2 km; no background location needed).
        if (viewModel.autoLocation.value && viewModel.hasLocationPermission()) {
            lifecycleScope.launch { viewModel.updateLocation(onlyIfMoved = true) }
        }
        BleForegroundService.connectionStateCallback = { state ->
            viewModel.setConnectionState(state)
        }
        BleForegroundService.connectionDetailCallback = { detail ->
            viewModel.setConnectionDetail(detail)
        }
        BleForegroundService.rssiCallback = { rssi ->
            viewModel.setLastRssi(rssi)
        }
        BleForegroundService.lastNotifCallback = { app, text ->
            viewModel.setLastNotification(app, text)
        }
        val mgr = BleForegroundService.bleManager
        if (mgr != null) {
            viewModel.setConnectionState(if (mgr.isConnected) "Connected" else "Disconnected")
            mgr.getLastRssi()?.let { viewModel.setLastRssi(it) }
        } else {
            viewModel.setConnectionState("Disconnected")
        }
    }

    override fun onPause() {
        super.onPause()
        BleForegroundService.connectionStateCallback = null
        BleForegroundService.connectionDetailCallback = null
        BleForegroundService.rssiCallback = null
        BleForegroundService.lastNotifCallback = null
    }

    private fun missingConnectionPermissions(): List<String> {
        val required = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S)
            listOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        else listOf(Manifest.permission.ACCESS_FINE_LOCATION)
        return required.filter { ContextCompat.checkSelfPermission(this, it) != PackageManager.PERMISSION_GRANTED }
    }

    private fun requestConnection(action: String) {
        val missing = missingConnectionPermissions()
        if (missing.isEmpty()) onPermissionsGranted(action)
        else ActivityCompat.requestPermissions(this, missing.toTypedArray(),
            if (action == BleForegroundService.ACTION_FORCE_RESCAN) 102 else 103)
    }

    private fun checkPermissionsAndStart() {
        val needed = missingConnectionPermissions().toMutableList()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            if (ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) needed.add(Manifest.permission.POST_NOTIFICATIONS)
        }
        // Optional: lets the phone fetch weather for where you are.
        for (permission in listOf(Manifest.permission.READ_CONTACTS, Manifest.permission.READ_PHONE_STATE)) {
            if (ContextCompat.checkSelfPermission(this, permission) != PackageManager.PERMISSION_GRANTED) needed.add(permission)
        }
        if (!viewModel.hasLocationPermission()) {
            needed.add(Manifest.permission.ACCESS_COARSE_LOCATION)
            needed.add(Manifest.permission.ACCESS_FINE_LOCATION)
        }
        if (needed.isNotEmpty()) {
            ActivityCompat.requestPermissions(this, needed.distinct().toTypedArray(), 101)
        } else {
            onPermissionsGranted()
        }
    }

    override fun onRequestPermissionsResult(requestCode: Int, permissions: Array<out String>, grantResults: IntArray) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults)
        if (requestCode !in 101..103) return
        NotificationService.instance?.pushCallState()
        if (missingConnectionPermissions().isNotEmpty()) {
            Toast.makeText(this, "Allow Bluetooth access in app permissions to connect the watch", Toast.LENGTH_LONG).show()
        } else if (requestCode == 102 || requestCode == 103) {
            onPermissionsGranted(if (requestCode == 102) BleForegroundService.ACTION_FORCE_RESCAN else BleForegroundService.ACTION_CONNECT_BONDED)
        } else {
            onPermissionsGranted()
            if (viewModel.hasLocationPermission()) {
                lifecycleScope.launch { viewModel.updateLocation(onlyIfMoved = false) }
            }
        }
    }

    private fun onPermissionsGranted(action: String? = null) {
        val serviceIntent = Intent(this, BleForegroundService::class.java).setAction(action)
        try {
            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                startForegroundService(serviceIntent)
            } else {
                startService(serviceIntent)
            }
        } catch (e: Exception) {
            Toast.makeText(this, "Failed to start BLE service: ${e.message}", Toast.LENGTH_LONG).show()
        }
    }
}

// =============================================================================
// Dashboard Screen
// =============================================================================

@Composable
fun DashboardScreen(
    viewModel: MainViewModel,
    onEnableNotificationAccess: () -> Unit,
    onOpenBluetoothSettings: () -> Unit,
    onOpenAppInfo: () -> Unit,
    onForceRescan: () -> Unit,
    onConnectBonded: () -> Unit
) = CompanionApp(viewModel, onEnableNotificationAccess, onOpenBluetoothSettings,
    onOpenAppInfo, onForceRescan, onConnectBonded)

// =============================================================================
// Shared Components
// =============================================================================

@Composable
fun SectionTitle(text: String, icon: ImageVector? = null, modifier: Modifier = Modifier) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = modifier.padding(bottom = 12.dp).semantics { heading() }
    ) {
        if (icon != null) {
            Icon(
                icon,
                contentDescription = null,
                tint = AccentGreen,
                modifier = Modifier.size(18.dp)
            )
            Spacer(Modifier.width(8.dp))
        }
        Text(
            text = text,
            fontWeight = FontWeight.SemiBold,
            fontSize = 17.sp,
            color = TextPrimary,
            letterSpacing = 0.3.sp
        )
    }
}

@Composable
fun CleanCard(content: @Composable ColumnScope.() -> Unit) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(28.dp),
        color = BgCard,
        contentColor = TextPrimary,
        tonalElevation = 0.dp,
        shadowElevation = 0.dp
    ) {
        Column(
            Modifier
                .fillMaxWidth()
                .padding(20.dp),
            content = content
        )
    }
}

// =============================================================================
// Notification Warning
// =============================================================================

@Composable
fun NotificationWarningCard(onClick: () -> Unit) {
    Surface(
        modifier = Modifier
            .fillMaxWidth()
            .clickable { onClick() },
        shape = RoundedCornerShape(16.dp),
        color = MaterialTheme.colorScheme.errorContainer,
        border = BorderStroke(1.dp, StatusError.copy(alpha = 0.3f))
    ) {
        Row(
            modifier = Modifier.padding(14.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier
                    .size(36.dp)
                    .clip(CircleShape)
                    .background(StatusError.copy(alpha = 0.15f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    Icons.Default.NotificationsActive,
                    contentDescription = null,
                    tint = StatusError,
                    modifier = Modifier.size(18.dp)
                )
            }
            Spacer(Modifier.width(12.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = "Notification Access Required",
                    fontWeight = FontWeight.SemiBold,
                    fontSize = 14.sp,
                    color = StatusError
                )
                Text(
                    text = "Tap to enable in Settings",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextSecondary
                )
            }
            Icon(
                Icons.Default.ChevronRight,
                contentDescription = null,
                tint = TextTertiary,
                modifier = Modifier.size(20.dp)
            )
        }
    }
}

// =============================================================================
// Connection Card
// =============================================================================

@Composable
fun ConnectionCard(viewModel: MainViewModel, onRescan: () -> Unit, onConnectBonded: () -> Unit, onOpenBt: () -> Unit) {
    val state by viewModel.connectionState.collectAsState()
    val detail by viewModel.connectionDetail.collectAsState()
    val rssi by viewModel.rssi.collectAsState()
    val connected = state.startsWith("Connected")
    val scanning = state.contains("Scanning", ignoreCase = true)
    val accent = if (connected) AccentGreen else if (scanning) StatusScanning else TextSecondary
    CleanCard {
        Icon(if (connected) Icons.Default.BluetoothConnected else Icons.Default.BluetoothSearching,
            null, tint = accent, modifier = Modifier.size(32.dp))
        Spacer(Modifier.height(16.dp))
        Text(if (connected) "Connected" else if (scanning) "Looking for your watch" else "Not connected",
            style = MaterialTheme.typography.headlineSmall, color = TextPrimary)
        Text(detail.ifEmpty { if (connected) "Prabhav's Smartwatch" else "Keep your watch nearby, then retry." },
            style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        Spacer(Modifier.height(12.dp))
        Text(if (connected && rssi != 0) "Signal $rssi dBm" else "Signal is available when connected",
            style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        Spacer(Modifier.height(24.dp))
        Button(onClick = onRescan, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp)) {
            Icon(Icons.Default.Refresh, null); Spacer(Modifier.width(10.dp)); Text("Retry")
        }
        Spacer(Modifier.height(8.dp))
        FilledTonalButton(onClick = onConnectBonded, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp)) {
            Icon(Icons.Default.Devices, null); Spacer(Modifier.width(10.dp)); Text("Connect paired watch")
        }
        Spacer(Modifier.height(8.dp))
        OutlinedButton(onClick = onOpenBt, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp)) {
            Icon(Icons.Default.Settings, null); Spacer(Modifier.width(10.dp)); Text("Bluetooth settings")
        }
    }
}

// =============================================================================
// Quick Stats Tiles
// =============================================================================

@Composable
fun QuickStatsTiles(viewModel: MainViewModel) {
    val rssi by viewModel.rssi.collectAsState()
    val watchBattery by viewModel.watchBattery.collectAsState()
    val watchSteps by viewModel.watchSteps.collectAsState()
    val watchStepsDay by viewModel.watchStepsDay.collectAsState()
    val stepGoal by viewModel.stepGoal.collectAsState()
    val connectionState by viewModel.connectionState.collectAsState()
    val isConnected = connectionState.startsWith("Connected")
    val today = remember { java.text.SimpleDateFormat("yyyy-MM-dd", java.util.Locale.US).format(java.util.Date()) }
    val stepsToday = if (watchStepsDay == today) watchSteps else -1

    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        StatTile(
            modifier = Modifier.weight(1f),
            icon = Icons.Default.SignalCellular4Bar,
            label = "Signal",
            value = if (isConnected && rssi != 0) "${rssi}dBm" else "—",
            tint = if (isConnected) AccentGreen else TextTertiary
        )
        StatTile(
            modifier = Modifier.weight(1f),
            icon = Icons.Default.DirectionsWalk,
            label = if (stepsToday >= 0) "of ${String.format(java.util.Locale.US, "%,d", stepGoal)} steps" else "Steps",
            value = if (stepsToday >= 0) String.format(java.util.Locale.US, "%,d", stepsToday) else "—",
            tint = when {
                stepsToday >= stepGoal -> AccentGreen
                stepsToday >= 0 -> AccentBlue
                else -> TextTertiary
            }
        )
        if (watchBattery >= 0) {
            val charging by viewModel.watchCharging.collectAsState()
            StatTile(
                modifier = Modifier.weight(1f),
                icon = if (charging) Icons.Default.BatteryChargingFull else Icons.Default.Watch,
                label = if (charging) "Watch · charging" else "Watch Batt",
                value = "$watchBattery%",
                tint = when {
                    charging || watchBattery >= 30 -> AccentGreen
                    watchBattery > 15 -> StatusWarning
                    else -> StatusError
                }
            )
        }
    }
}

// =============================================================================
// Weather (fetched by the phone, pushed to the watch)
// =============================================================================

@Composable
fun WeatherCard(viewModel: MainViewModel) {
    val weather by viewModel.weather.collectAsState()
    val refreshing by viewModel.weatherRefreshing.collectAsState()
    val imperial by viewModel.unitsImperial.collectAsState()
    var now by remember { mutableStateOf(System.currentTimeMillis()) }
    LaunchedEffect(Unit) { while (true) { delay(30_000L); now = System.currentTimeMillis() } }
    fun temp(c: Int) = if (imperial) "${(c * 9 + 2) / 5 + 32}°F" else "$c°C"
    val largeText = LocalDensity.current.fontScale > 1.3f
    CleanCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            SectionTitle("Weather on watch", Icons.Default.CloudQueue, modifier = Modifier.weight(1f))
            IconButton(onClick = { viewModel.refreshWeather() }, enabled = !refreshing) {
                if (refreshing) CircularProgressIndicator(strokeWidth = 2.dp, modifier = Modifier.size(20.dp))
                else Icon(Icons.Default.Refresh, "Refresh weather", tint = AccentGreen)
            }
        }
        val w = weather
        if (w == null) {
            Text("Refresh for current conditions. They'll sync to your watch when connected.",
                style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        } else {
            val conditions: @Composable () -> Unit = {
                Column {
                    Text(w.condition, style = MaterialTheme.typography.titleMedium, color = TextPrimary)
                    Text("H ${temp(w.hiC)} · L ${temp(w.loC)}",
                        style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
                }
            }
            if (largeText) Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Text(temp(w.tempC), style = MaterialTheme.typography.displayMedium, color = TextPrimary)
                conditions()
            } else Row(verticalAlignment = Alignment.CenterVertically) {
                Text(temp(w.tempC), style = MaterialTheme.typography.displayMedium, color = TextPrimary)
                Spacer(Modifier.width(20.dp)); Box(Modifier.weight(1f)) { conditions() }
            }
            if (w.humidity in 0..100) Text("${w.humidity}% humidity", style = MaterialTheme.typography.bodyMedium,
                color = TextSecondary, modifier = Modifier.padding(top = 12.dp))
            val minutes = ((now - w.fetchedAtMs) / 60_000L).coerceAtLeast(0)
            val age = when {
                w.fetchedAtMs == 0L -> "Location changed · refresh pending"
                minutes < 1 -> "Updated just now"
                minutes < 60 -> "Updated $minutes min ago"
                else -> "Updated ${minutes / 60} h ago"
            }
            HorizontalDivider(color = DividerColor, modifier = Modifier.padding(vertical = 16.dp))
            Text(listOf(w.place, age).filter { it.isNotEmpty() }.joinToString(" · "),
                style = MaterialTheme.typography.bodySmall, color = TextSecondary)
        }
    }
}

// =============================================================================
// Remote camera
// =============================================================================

@Composable
fun CameraCard() {
    val context = LocalContext.current
    var hasCamera by remember {
        mutableStateOf(ContextCompat.checkSelfPermission(context, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED)
    }
    var canOverlay by remember { mutableStateOf(Settings.canDrawOverlays(context)) }
    val cameraLauncher = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { hasCamera = it }
    // Re-check when returning from system settings.
    LaunchedEffect(Unit) {
        while (true) {
            canOverlay = Settings.canDrawOverlays(context)
            hasCamera = ContextCompat.checkSelfPermission(context, Manifest.permission.CAMERA) == PackageManager.PERMISSION_GRANTED
            delay(2_000L)
        }
    }

    CleanCard {
        SectionTitle("Remote Camera", Icons.Default.PhotoCamera)
        Text(
            "Open the Camera page on the watch, then hold the button to take a photo. Photos save to Pictures/Smartwatch.",
            style = MaterialTheme.typography.bodySmall,
            color = TextSecondary
        )
        Spacer(Modifier.height(10.dp))
        PermissionRow(
            title = "Camera access",
            granted = hasCamera,
            actionLabel = "Allow",
            onAction = { cameraLauncher.launch(Manifest.permission.CAMERA) }
        )
        Spacer(Modifier.height(6.dp))
        PermissionRow(
            title = "Open from watch",
            subtitle = "\"Display over other apps\" lets the watch open the camera by itself",
            granted = canOverlay,
            actionLabel = "Enable",
            onAction = {
                context.startActivity(
                    Intent(Settings.ACTION_MANAGE_OVERLAY_PERMISSION, Uri.parse("package:${context.packageName}"))
                )
            }
        )
        Spacer(Modifier.height(10.dp))
        OutlinedButton(
            onClick = { context.startActivity(Intent(context, CameraActivity::class.java)) },
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(12.dp),
            border = BorderStroke(1.dp, CardBorder)
        ) {
            Icon(Icons.Default.PhotoCamera, contentDescription = null, modifier = Modifier.size(16.dp), tint = AccentGreen)
            Spacer(Modifier.width(6.dp))
            Text("Open camera now", color = TextSecondary)
        }
    }
}

@Composable
fun PermissionRow(title: String, granted: Boolean, actionLabel: String, onAction: () -> Unit, subtitle: String? = null) {
    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp)
        .semantics(mergeDescendants = true) { stateDescription = if (granted) "Allowed" else "Permission needed" }) {
        Icon(
            if (granted) Icons.Default.CheckCircle else Icons.Default.ErrorOutline,
            contentDescription = null,
            tint = if (granted) AccentGreen else StatusWarning,
            modifier = Modifier.size(18.dp)
        )
        Spacer(Modifier.width(10.dp))
        Column(modifier = Modifier.weight(1f)) {
            Text(title, fontWeight = FontWeight.Medium, fontSize = 14.sp, color = TextPrimary)
            if (subtitle != null) {
                Text(subtitle, style = MaterialTheme.typography.bodySmall, color = TextTertiary, fontSize = 12.sp)
            }
        }
        if (!granted) {
            TextButton(onClick = onAction, modifier = Modifier.semantics { contentDescription = "$actionLabel $title" }) {
                Text(actionLabel, color = AccentGreen)
            }
        }
    }
}

@Composable
fun StatTile(
    modifier: Modifier = Modifier,
    icon: ImageVector,
    label: String,
    value: String,
    tint: Color
) {
    Surface(
        modifier = modifier,
        shape = RoundedCornerShape(14.dp),
        color = BgCard,
        border = BorderStroke(1.dp, CardBorder)
    ) {
        Column(
            modifier = Modifier
                .fillMaxWidth()
                .padding(12.dp),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Icon(
                icon,
                contentDescription = null,
                tint = tint,
                modifier = Modifier.size(20.dp)
            )
            Spacer(Modifier.height(6.dp))
            Text(
                text = value,
                fontWeight = FontWeight.SemiBold,
                fontSize = 15.sp,
                color = TextPrimary
            )
            Text(
                text = label,
                fontSize = 12.sp,
                color = TextTertiary
            )
        }
    }
}

// =============================================================================
// Last Notification Card
// =============================================================================

@Composable
fun LastNotificationCard(viewModel: MainViewModel) {
    val lastApp by viewModel.lastNotifApp.collectAsState()
    val lastText by viewModel.lastNotifText.collectAsState()
    val hasNotif = lastApp.isNotEmpty() || lastText.isNotEmpty()

    CleanCard {
        SectionTitle("Last Notification", Icons.Default.ChatBubbleOutline)
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(
                modifier = Modifier
                    .size(36.dp)
                    .clip(RoundedCornerShape(10.dp))
                    .background(AccentGreen.copy(alpha = 0.1f)),
                contentAlignment = Alignment.Center
            ) {
                Icon(
                    Icons.Default.Notifications,
                    contentDescription = null,
                    tint = AccentGreen,
                    modifier = Modifier.size(18.dp)
                )
            }
            Spacer(Modifier.width(12.dp))
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    text = if (hasNotif) lastApp.ifEmpty { "System" } else "No notifications yet",
                    fontWeight = FontWeight.Medium,
                    fontSize = 14.sp,
                    color = TextPrimary,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                Text(
                    text = if (hasNotif) lastText.ifEmpty { "—" } else "Allowed app notifications appear here",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextSecondary,
                    maxLines = 2,
                    overflow = TextOverflow.Ellipsis
                )
            }
        }
    }
}

// =============================================================================
// Watch Controls (Settings)
// =============================================================================

@SuppressLint("MissingPermission")
@Composable
fun WatchControlsCard(viewModel: MainViewModel) {
    val lat by viewModel.weatherLat.collectAsState()
    val lon by viewModel.weatherLon.collectAsState()
    val autoLocation by viewModel.autoLocation.collectAsState()
    val context = LocalContext.current
    var locationLoading by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()

    // Text the user is typing; only valid numbers are saved.
    var latText by rememberSaveable { mutableStateOf("") }
    var lonText by rememberSaveable { mutableStateOf("") }
    LaunchedEffect(lat) { if (latText.toFloatOrNull() != lat) latText = lat.toString() }
    LaunchedEffect(lon) { if (lonText.toFloatOrNull() != lon) lonText = lon.toString() }

    fun fetchLocation() {
        locationLoading = true
        scope.launch {
            try {
                val loc = viewModel.updateLocation(onlyIfMoved = false)
                Toast.makeText(
                    context,
                    if (loc != null) "Location updated — fetching weather" else "Couldn't get location — try again",
                    Toast.LENGTH_SHORT
                ).show()
            } finally {
                locationLoading = false
            }
        }
    }
    val locationPermissionLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestMultiplePermissions()
    ) { result ->
        if (result.values.any { it }) fetchLocation()
        else Toast.makeText(context, "Location permission denied", Toast.LENGTH_SHORT).show()
    }

    CleanCard {
        SectionTitle("Weather location", Icons.Default.Place)
        Text("Use your current location, or enter coordinates for another place.",
            style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        Spacer(Modifier.height(20.dp))
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text("Follow my location", style = MaterialTheme.typography.titleMedium, color = TextPrimary)
                Text("Refresh the location when you open the app.",
                    style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
            }
            Switch(checked = autoLocation, onCheckedChange = viewModel::setAutoLocation,
                modifier = Modifier.semantics { contentDescription = "Follow my location" })
        }
        Spacer(Modifier.height(16.dp))
        FilledTonalButton(onClick = {
            if (viewModel.hasLocationPermission()) fetchLocation()
            else locationPermissionLauncher.launch(arrayOf(Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.ACCESS_FINE_LOCATION))
        }, enabled = !locationLoading, modifier = Modifier.fillMaxWidth().heightIn(min = 52.dp)) {
            if (locationLoading) CircularProgressIndicator(Modifier.size(20.dp), strokeWidth = 2.dp)
            else Icon(Icons.Default.MyLocation, null)
            Spacer(Modifier.width(10.dp)); Text(if (locationLoading) "Getting location…" else "Use current location")
        }
        HorizontalDivider(color = DividerColor, modifier = Modifier.padding(vertical = 24.dp))
        Text("Saved coordinates", style = MaterialTheme.typography.titleMedium, color = TextPrimary)
        Spacer(Modifier.height(12.dp))
        CompactTextField("Latitude", latText, { value ->
            latText = value
            value.toFloatOrNull()?.takeIf { it in -90f..90f }?.let { viewModel.setWeatherCoords(it, lon) }
        }, Icons.Default.Place,
            if (latText.isNotBlank() && latText.toFloatOrNull()?.let { it in -90f..90f } != true) "Use a number from −90 to 90." else null)
        Spacer(Modifier.height(12.dp))
        CompactTextField("Longitude", lonText, { value ->
            lonText = value
            value.toFloatOrNull()?.takeIf { it in -180f..180f }?.let { viewModel.setWeatherCoords(lat, it) }
        }, Icons.Default.Place,
            if (lonText.isNotBlank() && lonText.toFloatOrNull()?.let { it in -180f..180f } != true) "Use a number from −180 to 180." else null)
        Spacer(Modifier.height(16.dp))
        Text("Valid changes save and sync automatically.", style = MaterialTheme.typography.bodySmall, color = TextSecondary)
        TextButton(onClick = viewModel::syncAllConfig) { Text("Re-sync everything now") }
    }
}

@Composable
fun CompactTextField(
    label: String,
    value: String,
    onValueChange: (String) -> Unit,
    icon: ImageVector? = null,
    error: String? = null
) {
    OutlinedTextField(
        value = value,
        onValueChange = onValueChange,
        modifier = Modifier.fillMaxWidth(),
        label = { Text(label, color = TextTertiary) },
        leadingIcon = if (icon != null) {
            { Icon(icon, contentDescription = null, tint = TextTertiary, modifier = Modifier.size(18.dp)) }
        } else null,
        singleLine = true,
        isError = error != null,
        supportingText = if (error != null) { { Text(error) } } else null,
        colors = OutlinedTextFieldDefaults.colors(
            focusedBorderColor = AccentGreen,
            unfocusedBorderColor = CardBorder,
            unfocusedContainerColor = Bg2.copy(alpha = 0.5f),
            focusedContainerColor = Bg2.copy(alpha = 0.7f),
            cursorColor = AccentGreen,
            focusedLabelColor = AccentGreen
        ),
        shape = RoundedCornerShape(12.dp)
    )
}

// =============================================================================
// Display & Vibration Settings
// =============================================================================

@Composable
fun DisplaySettingsCard(viewModel: MainViewModel, initiallyExpanded: Boolean = false) {
    val connection by viewModel.connectionState.collectAsState()
    val autoBrightness by viewModel.autoBrightness.collectAsState()
    val brightness by viewModel.brightness.collectAsState()
    val vibration by viewModel.vibrationStrength.collectAsState()
    val watchface by viewModel.watchfaceStyle.collectAsState()
    val aodMode by viewModel.aodMode.collectAsState()
    var expanded by rememberSaveable { mutableStateOf(initiallyExpanded) }

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable(role = Role.Button) { expanded = !expanded }.semantics { stateDescription = if (expanded) "Expanded" else "Collapsed" },
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionTitle("Display & Vibration", Icons.Default.DisplaySettings, modifier = Modifier.weight(1f))
            Icon(
                if (expanded) Icons.Default.ExpandLess else Icons.Default.ExpandMore,
                contentDescription = null,
                tint = TextTertiary,
                modifier = Modifier.size(20.dp)
            )
        }

        AnimatedVisibility(visible = expanded) {
            Column {
                Spacer(Modifier.height(8.dp))

                if (connection == "Connected" && BleForegroundService.bleManager?.supportsBrightness == false) {
                    Text("Update watch firmware to enable its brightness page and daily schedule.", color = TextSecondary)
                }
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Text("Time-based brightness", modifier = Modifier.weight(1f), color = TextPrimary)
                    Switch(checked = autoBrightness, onCheckedChange = viewModel::setAutoBrightness, modifier = Modifier.semantics { contentDescription = "Time-based brightness" })
                }
                // Brightness
                SettingSlider(
                    label = "Brightness",
                    value = brightness,
                    onValueChange = { viewModel.setBrightness(it) },
                    range = 0f..100f
                )
                Text(
                    "Base brightness: also adjustable on the watch’s last page. Auto adds 15% at noon and lowers it 20% after 7 pm. DND and battery saver can cap it; AOD stays dim.",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextTertiary
                )
                Spacer(Modifier.height(8.dp))

                // Vibration
                SettingSlider(
                    label = "Vibration",
                    value = vibration,
                    onValueChange = { viewModel.setVibration(it) },
                    range = 0f..100f
                )

                Spacer(Modifier.height(12.dp))
                Divider(color = DividerColor)
                Spacer(Modifier.height(12.dp))

                // Watchface selector
                Text(
                    "Watchface",
                    style = MaterialTheme.typography.labelMedium,
                    color = TextSecondary
                )
                Spacer(Modifier.height(8.dp))
                ChoiceOptions(listOf("Digital", "Minimal", "Classic", "Bold"), watchface, viewModel::setWatchfaceStyle)

                Spacer(Modifier.height(12.dp))
                Divider(color = DividerColor)
                Spacer(Modifier.height(12.dp))

                // Always-on display mode
                Text("Always-on Display", style = MaterialTheme.typography.labelMedium, color = TextSecondary)
                Spacer(Modifier.height(8.dp))
                ChoiceOptions(listOf("Off", "Smart", "Always"), aodMode, viewModel::setAodMode)
                Spacer(Modifier.height(6.dp))
                Text(
                    when (aodMode) {
                        WatchProtocol.Aod.OFF -> "Screen turns off when idle — raise your wrist or press the button. Best battery life."
                        WatchProtocol.Aod.ALWAYS -> "Dim clock when idle; turns off after 10 minutes without movement. Uses the most battery."
                        else -> "Dim clock while you wear it; off during your DND hours and after 10 minutes without movement."
                    },
                    style = MaterialTheme.typography.bodySmall,
                    color = TextTertiary
                )
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun ChoiceOptions(labels: List<String>, selected: Int, onSelect: (Int) -> Unit) {
    val columns = if (labels.size > 3 || LocalDensity.current.fontScale > 1.3f) 2 else 3
    FlowRow(maxItemsInEachRow = columns, horizontalArrangement = Arrangement.spacedBy(8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
        labels.forEachIndexed { index, label ->
            ChoiceChip(label, selected == index, Modifier.weight(1f)) { onSelect(index) }
        }
    }
}

@Composable
fun ChoiceChip(label: String, selected: Boolean, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Surface(
        modifier = modifier
            .clip(RoundedCornerShape(10.dp))
            .heightIn(min = 48.dp)
            .selectable(selected = selected, role = Role.RadioButton, onClick = onClick),
        shape = RoundedCornerShape(10.dp),
        color = if (selected) AccentGreen.copy(alpha = 0.15f) else Bg2,
            border = BorderStroke(1.dp, if (selected) AccentGreen else CardBorder)
    ) {
        Text(
            text = label,
            modifier = Modifier.padding(vertical = 8.dp, horizontal = 4.dp),
            textAlign = androidx.compose.ui.text.style.TextAlign.Center,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            fontSize = 12.sp,
            color = if (selected) AccentGreen else TextSecondary,
            softWrap = true
        )
    }
}

@Composable
fun SettingSlider(label: String, value: Int, onValueChange: (Int) -> Unit, range: ClosedFloatingPointRange<Float>) {
    Column(Modifier.fillMaxWidth()) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(label, style = MaterialTheme.typography.titleMedium, color = TextPrimary, modifier = Modifier.weight(1f))
            Text("$value%", style = MaterialTheme.typography.titleMedium, color = AccentGreen)
        }
        Slider(value = value.toFloat().coerceIn(range), onValueChange = { onValueChange(it.toInt()) }, valueRange = range,
            modifier = Modifier.fillMaxWidth().semantics { contentDescription = label })
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceBetween) {
            OutlinedIconButton(onClick = { onValueChange((value - 5).coerceIn(range.start.toInt(), range.endInclusive.toInt())) },
                enabled = value > range.start, modifier = Modifier.size(48.dp)) {
                Icon(Icons.Default.Remove, "Decrease ${label.lowercase()}")
            }
            OutlinedIconButton(onClick = { onValueChange((value + 5).coerceIn(range.start.toInt(), range.endInclusive.toInt())) },
                enabled = value < range.endInclusive, modifier = Modifier.size(48.dp)) {
                Icon(Icons.Default.Add, "Increase ${label.lowercase()}")
            }
        }
    }
}

// =============================================================================
// Health & Fitness
// =============================================================================

@Composable
fun HealthSettingsCard(viewModel: MainViewModel, initiallyExpanded: Boolean = false) {
    val stepGoal by viewModel.stepGoal.collectAsState()
    val unitsImperial by viewModel.unitsImperial.collectAsState()
    var expanded by rememberSaveable { mutableStateOf(initiallyExpanded) }

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable(role = Role.Button) { expanded = !expanded }.semantics { stateDescription = if (expanded) "Expanded" else "Collapsed" },
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionTitle("Health & Fitness", Icons.Default.FitnessCenter, modifier = Modifier.weight(1f))
            Icon(
                if (expanded) Icons.Default.ExpandLess else Icons.Default.ExpandMore,
                contentDescription = null,
                tint = TextTertiary,
                modifier = Modifier.size(20.dp)
            )
        }

        AnimatedVisibility(visible = expanded) {
            Column {
                Spacer(Modifier.height(8.dp))

                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Text(
                        "Daily Step Goal",
                        style = MaterialTheme.typography.labelMedium,
                        color = TextSecondary,
                        modifier = Modifier.weight(1f)
                    )
                    Text(
                        String.format("%,d", stepGoal),
                        fontWeight = FontWeight.SemiBold,
                        fontSize = 14.sp,
                        color = AccentGreen
                    )
                }
                Slider(
                    value = stepGoal.toFloat(),
                    onValueChange = { viewModel.setStepGoal(it.toInt()) },
                    valueRange = 1000f..30000f,
                    steps = 57,
                    modifier = Modifier.fillMaxWidth().semantics { contentDescription = "Daily step goal" },
                    colors = SliderDefaults.colors(
                        thumbColor = AccentGreen,
                        activeTrackColor = AccentGreen,
                        inactiveTrackColor = Bg3
                    )
                )
                Spacer(Modifier.height(4.dp))

                ChoiceOptions(listOf("5,000", "8,000", "10,000", "15,000"), listOf(5000, 8000, 10000, 15000).indexOf(stepGoal)) { index ->
                    viewModel.setStepGoal(listOf(5000, 8000, 10000, 15000)[index])
                }

                Spacer(Modifier.height(12.dp))
                Divider(color = DividerColor)
                Spacer(Modifier.height(10.dp))

                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text(
                            "Imperial Units",
                            fontWeight = FontWeight.Medium,
                            fontSize = 14.sp,
                            color = TextPrimary
                        )
                        Text(
                            "Use °F & miles instead of °C & km",
                            style = MaterialTheme.typography.bodySmall,
                            color = TextSecondary
                        )
                    }
                    Switch(
                        checked = unitsImperial,
                        modifier = Modifier.semantics { contentDescription = "Imperial units" },
                        onCheckedChange = { viewModel.setUnitsImperial(it) },
                        colors = SwitchDefaults.colors(
                            checkedThumbColor = OnAccent,
                            checkedTrackColor = AccentGreen,
                            uncheckedThumbColor = TextSecondary,
                            uncheckedTrackColor = Bg3,
                            uncheckedBorderColor = CardBorder
                        )
                    )
                }
            }
        }
    }
}

// =============================================================================
// Do Not Disturb
// =============================================================================

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun DndSettingsCard(viewModel: MainViewModel) {
    val enabled by viewModel.dndEnabled.collectAsState()
    val startH by viewModel.dndStartHour.collectAsState()
    val startM by viewModel.dndStartMin.collectAsState()
    val endH by viewModel.dndEndHour.collectAsState()
    val endM by viewModel.dndEndMin.collectAsState()
    var pickingStart by rememberSaveable { mutableStateOf<Boolean?>(null) }
    val is24Hour = android.text.format.DateFormat.is24HourFormat(LocalContext.current)
    fun time(hour: Int, minute: Int) = String.format(Locale.getDefault(), "%02d:%02d", hour, minute)
    CleanCard {
        SectionTitle("Quiet hours", Icons.Default.DoNotDisturbOn)
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text("Scheduled DND", style = MaterialTheme.typography.titleMedium, color = TextPrimary)
                Text("Silence watch notifications during your quiet hours.",
                    style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
            }
            Switch(enabled, onCheckedChange = viewModel::setDndEnabled,
                modifier = Modifier.semantics { contentDescription = "Scheduled do not disturb" })
        }
        AnimatedVisibility(enabled) {
            Column {
                HorizontalDivider(color = DividerColor, modifier = Modifier.padding(vertical = 20.dp))
                Text("Starts", style = MaterialTheme.typography.labelLarge, color = TextSecondary)
                OutlinedButton(onClick = { pickingStart = true }, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp)
                    .semantics { contentDescription = "Set quiet hours start" }) {
                    Icon(Icons.Default.Bedtime, null); Spacer(Modifier.width(12.dp)); Text(time(startH, startM))
                }
                Spacer(Modifier.height(16.dp))
                Text("Ends", style = MaterialTheme.typography.labelLarge, color = TextSecondary)
                OutlinedButton(onClick = { pickingStart = false }, modifier = Modifier.fillMaxWidth().heightIn(min = 56.dp)
                    .semantics { contentDescription = "Set quiet hours end" }) {
                    Icon(Icons.Default.WbSunny, null); Spacer(Modifier.width(12.dp)); Text(time(endH, endM))
                }
            }
        }
    }
    pickingStart?.let { start ->
        val state = rememberTimePickerState(initialHour = if (start) startH else endH,
            initialMinute = if (start) startM else endM, is24Hour = is24Hour)
        AlertDialog(onDismissRequest = { pickingStart = null },
            title = { Text(if (start) "Quiet hours start" else "Quiet hours end") },
            text = { TimeInput(state) },
            confirmButton = { TextButton(onClick = {
                if (start) viewModel.setDndStart(state.hour, state.minute) else viewModel.setDndEnd(state.hour, state.minute)
                pickingStart = null
            }) { Text("Save") } },
            dismissButton = { TextButton(onClick = { pickingStart = null }) { Text("Cancel") } })
    }
}

// =============================================================================
// Actions & Tests
// =============================================================================

@OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)
@Composable
fun TestActionsCard(viewModel: MainViewModel, initiallyExpanded: Boolean = false) {
    val context = LocalContext.current
    var message by rememberSaveable { mutableStateOf("Hello from Smartwatch!") }
    var appName by rememberSaveable { mutableStateOf("Custom") }
    var expanded by remember { mutableStateOf(false) }
    var sectionExpanded by rememberSaveable { mutableStateOf(initiallyExpanded) }

    val quickApps = listOf(
        "Custom", "WhatsApp", "Gmail", "Messages", "Instagram", "Telegram", "Phone", "Spotify", "System"
    )

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable(role = Role.Button) { sectionExpanded = !sectionExpanded }.semantics { stateDescription = if (sectionExpanded) "Expanded" else "Collapsed" },
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionTitle("Actions & Tests", Icons.Default.PlayArrow, modifier = Modifier.weight(1f))
            Icon(
                if (sectionExpanded) Icons.Default.ExpandLess else Icons.Default.ExpandMore,
                contentDescription = null,
                tint = TextTertiary,
                modifier = Modifier.size(20.dp)
            )
        }

        AnimatedVisibility(visible = sectionExpanded) {
            Column {
                Spacer(Modifier.height(8.dp))

                ExposedDropdownMenuBox(
                    expanded = expanded,
                    onExpandedChange = { expanded = it }
                ) {
                    OutlinedTextField(
                        value = appName,
                        onValueChange = { appName = it },
                        label = { Text("App Name", color = TextTertiary) },
                        trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(expanded = expanded) },
                        modifier = Modifier
                            .fillMaxWidth()
                            .menuAnchor(),
                        shape = RoundedCornerShape(12.dp),
                        colors = OutlinedTextFieldDefaults.colors(
                            unfocusedContainerColor = Bg2.copy(alpha = 0.5f),
                            unfocusedBorderColor = CardBorder,
                            focusedBorderColor = AccentGreen,
                            cursorColor = AccentGreen,
                            focusedLabelColor = AccentGreen
                        )
                    )
                    ExposedDropdownMenu(
                        expanded = expanded,
                        onDismissRequest = { expanded = false }
                    ) {
                        quickApps.forEach { name ->
                            DropdownMenuItem(
                                text = { Text(name) },
                                onClick = { appName = name; expanded = false }
                            )
                        }
                    }
                }
                Spacer(Modifier.height(8.dp))
                OutlinedTextField(
                    value = message,
                    onValueChange = { message = it },
                    label = { Text("Message", color = TextTertiary) },
                    modifier = Modifier.fillMaxWidth(),
                    shape = RoundedCornerShape(12.dp),
                    colors = OutlinedTextFieldDefaults.colors(
                        unfocusedContainerColor = Bg2.copy(alpha = 0.5f),
                        unfocusedBorderColor = CardBorder,
                        focusedBorderColor = AccentGreen,
                        cursorColor = AccentGreen,
                        focusedLabelColor = AccentGreen
                    ),
                    minLines = 2
                )
                Spacer(Modifier.height(10.dp))
                Button(
                    onClick = {
                        if (message.isNotEmpty() && appName.isNotEmpty()) {
                            BleForegroundService.bleManager?.sendNotification(appName, message)
                            Toast.makeText(context, "Sent to watch", Toast.LENGTH_SHORT).show()
                        }
                    },
                    modifier = Modifier.fillMaxWidth(),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = AccentGreen,
                        contentColor = OnAccent
                    ),
                    shape = RoundedCornerShape(12.dp),
                    contentPadding = PaddingValues(vertical = 12.dp)
                ) {
                    Icon(Icons.Default.Send, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(6.dp))
                    Text("Send to Watch", fontWeight = FontWeight.Medium)
                }

                Spacer(Modifier.height(12.dp))
                Divider(color = DividerColor)
                Spacer(Modifier.height(12.dp))

                Text(
                    "Quick Actions",
                    style = MaterialTheme.typography.labelMedium,
                    color = TextSecondary
                )
                Spacer(Modifier.height(8.dp))
                FlowRow(
                    maxItemsInEachRow = if (LocalDensity.current.fontScale > 1.3f) 1 else 3,
                    verticalArrangement = Arrangement.spacedBy(8.dp),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    OutlinedButton(
                        onClick = { BleForegroundService.bleManager?.sendCommand(WatchProtocol.TAG_FIND, "1") },
                        modifier = Modifier.weight(1f),
                        shape = RoundedCornerShape(10.dp),
                        border = BorderStroke(1.dp, CardBorder),
                        contentPadding = PaddingValues(vertical = 10.dp)
                    ) {
                        Icon(Icons.Default.NotificationsActive, contentDescription = null, modifier = Modifier.size(14.dp), tint = AccentGreen)
                        Spacer(Modifier.width(4.dp))
                        Text("Find", fontSize = 12.sp, color = TextSecondary)
                    }
                    OutlinedButton(
                        // Firmware: "VIB|<ms>" — send 500ms duration for a proper buzz
                        onClick = { BleForegroundService.bleManager?.sendCommand(WatchProtocol.TAG_VIBRATE, "500") },
                        modifier = Modifier.weight(1f),
                        shape = RoundedCornerShape(10.dp),
                        border = BorderStroke(1.dp, CardBorder),
                        contentPadding = PaddingValues(vertical = 10.dp)
                    ) {
                        Icon(Icons.Default.Vibration, contentDescription = null, modifier = Modifier.size(14.dp), tint = AccentGreen)
                        Spacer(Modifier.width(4.dp))
                        Text("Vib", fontSize = 12.sp, color = TextSecondary)
                    }
                    OutlinedButton(
                        onClick = {
                            viewModel.resetWatchSteps()
                            Toast.makeText(context, "Watch steps reset", Toast.LENGTH_SHORT).show()
                        },
                        modifier = Modifier.weight(1f),
                        shape = RoundedCornerShape(10.dp),
                        border = BorderStroke(1.dp, CardBorder),
                        contentPadding = PaddingValues(vertical = 10.dp)
                    ) {
                        Icon(Icons.Default.DirectionsRun, contentDescription = null, modifier = Modifier.size(14.dp), tint = AccentGreen)
                        Spacer(Modifier.width(4.dp))
                        Text("Reset", fontSize = 12.sp, color = TextSecondary)
                    }
                }
            }
        }
    }
}

// =============================================================================
// Notification Filters (App List)
// =============================================================================

data class AppInfo(val pkg: String, val label: String, val icon: Drawable)

@SuppressLint("QueryPermissionsNeeded")
@Composable
fun AppsFilterCard(viewModel: MainViewModel, initiallyExpanded: Boolean = false) {
    val context = LocalContext.current
    val coroutineScope = rememberCoroutineScope()
    val allowed by viewModel.allowedApps.collectAsState()
    var query by rememberSaveable { mutableStateOf("") }
    var onlyAllowed by rememberSaveable { mutableStateOf(false) }
    var sectionExpanded by rememberSaveable { mutableStateOf(initiallyExpanded) }

    // Load apps asynchronously to avoid blocking UI
    var installedApps by remember { mutableStateOf<List<AppInfo>>(emptyList()) }
    var isLoadingApps by remember { mutableStateOf(true) }

    LaunchedEffect(Unit) {
        withContext(Dispatchers.Default) {
            val pm = context.packageManager
            val main = Intent(Intent.ACTION_MAIN, null).addCategory(Intent.CATEGORY_LAUNCHER)
            val apps = pm.queryIntentActivities(main, 0)
                .map { it.activityInfo.packageName }
                .distinct()
                .mapNotNull { pkg ->
                    runCatching {
                        val appInfo = pm.getApplicationInfo(pkg, 0)
                        val label = pm.getApplicationLabel(appInfo).toString()
                        AppInfo(pkg, label, appInfo.loadIcon(pm))
                    }.getOrNull()
                }
                .sortedBy { it.label.lowercase() }
            installedApps = apps
            isLoadingApps = false
        }
    }

    val defaultAllowed = SettingsManager.defaultAllowedApps
    val prioritized = remember(installedApps, defaultAllowed) {
        val inDefault = installedApps.filter { it.pkg in defaultAllowed }
        val others = installedApps.filter { it.pkg !in defaultAllowed }
        inDefault + others
    }
    val filtered = remember(prioritized, query, onlyAllowed, allowed) {
        val q = query.trim().lowercase()
        prioritized.filter {
            val matchQ = q.isEmpty() || it.label.lowercase().contains(q) || it.pkg.lowercase().contains(q)
            val matchA = !onlyAllowed || (it.pkg in allowed)
            matchQ && matchA
        }
    }
    val enabledInstalled = remember(installedApps, allowed) { installedApps.count { it.pkg in allowed } }

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable(role = Role.Button) { sectionExpanded = !sectionExpanded }.semantics { stateDescription = if (sectionExpanded) "Expanded" else "Collapsed" },
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionTitle("Notification Filters", Icons.Default.Apps, modifier = Modifier.weight(1f))
            Text(
                "$enabledInstalled",
                fontSize = 12.sp,
                fontWeight = FontWeight.SemiBold,
                color = AccentGreen,
                modifier = Modifier
                    .clip(RoundedCornerShape(8.dp))
                    .background(AccentGreen.copy(alpha = 0.1f))
                    .padding(horizontal = 8.dp, vertical = 2.dp)
            )
            Spacer(Modifier.width(8.dp))
            Icon(
                if (sectionExpanded) Icons.Default.ExpandLess else Icons.Default.ExpandMore,
                contentDescription = null,
                tint = TextTertiary,
                modifier = Modifier.size(20.dp)
            )
        }

        AnimatedVisibility(visible = sectionExpanded) {
            Column {
                Spacer(Modifier.height(8.dp))

                if (isLoadingApps) {
                    Box(
                        modifier = Modifier
                            .fillMaxWidth()
                            .padding(vertical = 24.dp),
                        contentAlignment = Alignment.Center
                    ) {
                        CircularProgressIndicator(
                            color = AccentGreen,
                            strokeWidth = 2.dp,
                            modifier = Modifier.size(24.dp)
                        )
                    }
                } else {
                    Text(
                        "$enabledInstalled of ${installedApps.size} apps enabled",
                        style = MaterialTheme.typography.bodySmall,
                        color = TextTertiary,
                        modifier = Modifier.padding(bottom = 8.dp)
                    )
                    OutlinedTextField(
                        value = query,
                        onValueChange = { query = it },
                        modifier = Modifier.fillMaxWidth(),
                        label = { Text("Search apps") },
                        placeholder = { Text("App name or package") },
                        leadingIcon = { Icon(Icons.Default.Search, contentDescription = null, tint = TextTertiary) },
                        trailingIcon = if (query.isNotEmpty()) {
                            { IconButton(onClick = { query = "" }) { Icon(Icons.Default.Close, "Clear search") } }
                        } else null,
                        colors = OutlinedTextFieldDefaults.colors(
                            unfocusedContainerColor = Bg2.copy(alpha = 0.5f),
                            focusedContainerColor = Bg2.copy(alpha = 0.7f),
                            unfocusedBorderColor = CardBorder,
                            focusedBorderColor = AccentGreen,
                            cursorColor = AccentGreen
                        ),
                        shape = RoundedCornerShape(12.dp),
                        singleLine = true
                    )
                    Spacer(Modifier.height(8.dp))
                    Row(
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.fillMaxWidth()
                    ) {
                        FilterChip(
                            selected = onlyAllowed,
                            onClick = { onlyAllowed = !onlyAllowed },
                            label = { Text("Enabled Only", fontSize = 12.sp) },
                            leadingIcon = if (onlyAllowed) {
                                { Icon(Icons.Default.Check, contentDescription = null, modifier = Modifier.size(14.dp)) }
                            } else null,
                            colors = FilterChipDefaults.filterChipColors(
                                selectedContainerColor = AccentGreen.copy(alpha = 0.15f),
                                selectedLabelColor = AccentGreen,
                                selectedLeadingIconColor = AccentGreen
                            ),
                            border = FilterChipDefaults.filterChipBorder(
                                borderColor = CardBorder,
                                selectedBorderColor = AccentGreen.copy(alpha = 0.4f),
                                enabled = true,
                                selected = onlyAllowed
                            )
                        )
                        Spacer(Modifier.weight(1f))
                        TextButton(
                            onClick = {
                                val pm = context.packageManager
                                val inDefaultOnly = SettingsManager.defaultAllowedApps.filter { pkg ->
                                    runCatching { pm.getApplicationInfo(pkg, 0) }.isSuccess
                                }.toSet()
                                val merged = (inDefaultOnly + allowed).toSet()
                                coroutineScope.launch { SettingsManager(context).setAllowedApps(merged) }
                            }
                        ) { Text("Enable Defaults", color = AccentGreen, fontSize = 12.sp) }
                    }
                    Spacer(Modifier.height(4.dp))
                    Divider(color = DividerColor)
                    Spacer(Modifier.height(4.dp))

                    // Use LazyColumn-like rendering with key for performance
                    Column {
                        filtered.take(80).forEach { app ->
                            key(app.pkg) {
                                Row(
                                    modifier = Modifier
                                        .fillMaxWidth()
                                        .toggleable(value = app.pkg in allowed, role = Role.Checkbox, onValueChange = { viewModel.toggleApp(app.pkg) })
                                        .heightIn(min = 64.dp)
                                        .padding(vertical = 5.dp),
                                    verticalAlignment = Alignment.CenterVertically
                                ) {
                                    AppIcon(drawable = app.icon, size = 34.dp)
                                    Spacer(Modifier.width(10.dp))
                                    Column(modifier = Modifier.weight(1f)) {
                                        Text(
                                            text = app.label,
                                            fontWeight = FontWeight.Medium,
                                            fontSize = 14.sp,
                                            color = TextPrimary,
                                            maxLines = 1,
                                            overflow = TextOverflow.Ellipsis
                                        )
                                        Text(
                                            text = app.pkg,
                                            fontSize = 12.sp,
                                            color = TextTertiary,
                                            maxLines = 1,
                                            overflow = TextOverflow.Ellipsis
                                        )
                                    }
                                    Checkbox(
                                        checked = app.pkg in allowed,
                                        onCheckedChange = null,
                                        colors = CheckboxDefaults.colors(
                                            checkedColor = AccentGreen,
                                            uncheckedColor = TextTertiary,
                                            checkmarkColor = OnAccent
                                        )
                                    )
                                }
                            }
                        }
                        if (filtered.isEmpty()) {
                            Box(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(vertical = 24.dp),
                                contentAlignment = Alignment.Center
                            ) {
                                Text(
                                    "No matching apps",
                                    color = TextTertiary,
                                    style = MaterialTheme.typography.bodyMedium
                                )
                            }
                        } else if (filtered.size > 80) {
                            Box(
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .padding(vertical = 8.dp),
                                contentAlignment = Alignment.Center
                            ) {
                                Text(
                                    "… and ${filtered.size - 80} more. Use search to narrow down.",
                                    style = MaterialTheme.typography.bodySmall,
                                    color = TextTertiary
                                )
                            }
                        }
                    }
                }
            }
        }
    }
}

@Composable
fun AppIcon(drawable: Drawable, size: Dp) {
    val bitmap = remember(drawable) { drawableToBitmap(drawable, size) }
    if (bitmap != null) {
        Image(
            bitmap = bitmap.asImageBitmap(),
            contentDescription = null,
            modifier = Modifier
                .size(size)
                .clip(RoundedCornerShape(8.dp))
        )
    } else {
        Box(
            modifier = Modifier
                .size(size)
                .clip(RoundedCornerShape(8.dp))
                .background(Bg2),
            contentAlignment = Alignment.Center
        ) {
            Icon(Icons.Default.Android, contentDescription = null, tint = TextTertiary, modifier = Modifier.size(size * 0.5f))
        }
    }
}

private fun drawableToBitmap(drawable: Drawable, size: Dp): Bitmap? {
    return try {
        val s = size.value.toInt() * 3
        val width = if (drawable.intrinsicWidth <= 0) s else drawable.intrinsicWidth
        val height = if (drawable.intrinsicHeight <= 0) s else drawable.intrinsicHeight
        val bitmap = Bitmap.createBitmap(width, height, Bitmap.Config.ARGB_8888)
        val canvas = Canvas(bitmap)
        drawable.setBounds(0, 0, canvas.width, canvas.height)
        drawable.draw(canvas)
        bitmap
    } catch (_: Exception) { null }
}

// =============================================================================
// Troubleshooting
// =============================================================================

@Composable
fun TroubleshootCard(
    onOpenBt: () -> Unit,
    onEnableNotif: () -> Unit,
    onOpenAppInfo: () -> Unit
) {
    var expanded by remember { mutableStateOf(false) }

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable(role = Role.Button) { expanded = !expanded }.semantics { stateDescription = if (expanded) "Expanded" else "Collapsed" },
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionTitle("Troubleshooting", Icons.Default.Build, modifier = Modifier.weight(1f))
            Icon(
                if (expanded) Icons.Default.ExpandLess else Icons.Default.ExpandMore,
                contentDescription = null,
                tint = TextTertiary,
                modifier = Modifier.size(20.dp)
            )
        }

        AnimatedVisibility(visible = expanded) {
            Column {
                Spacer(Modifier.height(8.dp))
                TroubleshootStep(
                    step = "1",
                    title = "Pair the watch",
                    body = "Open Bluetooth Settings and pair with \"Prabhav's Smartwatch\"."
                ) { TextButton(onClick = onOpenBt) { Text("Open BT →", color = AccentGreen, fontSize = 12.sp) } }
                Divider(color = DividerColor, modifier = Modifier.padding(vertical = 6.dp))
                TroubleshootStep(
                    step = "2",
                    title = "Grant Notification Access",
                    body = "Required for WhatsApp, Gmail, SMS, etc."
                ) { TextButton(onClick = onEnableNotif) { Text("Enable →", color = AccentGreen, fontSize = 12.sp) } }
                Divider(color = DividerColor, modifier = Modifier.padding(vertical = 6.dp))
                TroubleshootStep(
                    step = "3",
                    title = "Check Permissions",
                    body = "Verify Bluetooth & Notification permissions."
                ) { TextButton(onClick = onOpenAppInfo) { Text("Permissions →", color = AccentGreen, fontSize = 12.sp) } }
            }
        }
    }
}

@Composable
fun TroubleshootStep(
    step: String,
    title: String,
    body: String,
    action: @Composable () -> Unit
) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        Box(
            modifier = Modifier
                .size(26.dp)
                .clip(CircleShape)
                .background(AccentGreen.copy(alpha = 0.1f)),
            contentAlignment = Alignment.Center
        ) {
            Text(
                step,
                fontWeight = FontWeight.SemiBold,
                fontSize = 12.sp,
                color = AccentGreen
            )
        }
        Spacer(Modifier.width(10.dp))
        Column(modifier = Modifier.weight(1f)) {
            Text(title, fontWeight = FontWeight.Medium, fontSize = 14.sp, color = TextPrimary)
            Text(body, style = MaterialTheme.typography.bodySmall, color = TextSecondary, fontSize = 12.sp)
        }
        action()
    }
}

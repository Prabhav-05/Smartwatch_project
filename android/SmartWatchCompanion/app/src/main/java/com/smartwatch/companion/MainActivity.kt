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
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.graphics.vector.ImageVector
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
            SmartWatchTheme(darkTheme = true) {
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
                        onForceRescan = {
                            BleForegroundService.bleManager?.forceRescan()
                                ?: run {
                                    val svcIntent = Intent(this, BleForegroundService::class.java)
                                        .setAction("ACTION_FORCE_RESCAN")
                                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) startForegroundService(svcIntent)
                                    else startService(svcIntent)
                                }
                        },
                        onConnectBonded = {
                            BleForegroundService.bleManager?.connectToBonded()
                                ?: run {
                                    val svcIntent = Intent(this, BleForegroundService::class.java)
                                        .setAction("ACTION_CONNECT_BONDED")
                                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) startForegroundService(svcIntent)
                                    else startService(svcIntent)
                                }
                        }
                    )
                }
            }
        }
    }

    override fun onStart() {
        super.onStart()
        AppVisibility.onActivityStarted()
    }

    override fun onStop() {
        super.onStop()
        AppVisibility.onActivityStopped()
    }

    override fun onResume() {
        super.onResume()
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

    private fun checkPermissionsAndStart() {
        val needed = mutableListOf<String>()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            if (ContextCompat.checkSelfPermission(this, Manifest.permission.BLUETOOTH_SCAN) != PackageManager.PERMISSION_GRANTED) needed.add(Manifest.permission.BLUETOOTH_SCAN)
            if (ContextCompat.checkSelfPermission(this, Manifest.permission.BLUETOOTH_CONNECT) != PackageManager.PERMISSION_GRANTED) needed.add(Manifest.permission.BLUETOOTH_CONNECT)
        } else {
            if (ContextCompat.checkSelfPermission(this, Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED) needed.add(Manifest.permission.ACCESS_FINE_LOCATION)
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
            if (ContextCompat.checkSelfPermission(this, Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) needed.add(Manifest.permission.POST_NOTIFICATIONS)
        }
        // Optional: lets the phone fetch weather for where you are.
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
        if (requestCode != 101) return
        // Only Bluetooth is required to run; location and notifications are extras.
        val required = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S)
            setOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
        else
            setOf(Manifest.permission.ACCESS_FINE_LOCATION)
        val denied = permissions.indices
            .filter { grantResults.getOrNull(it) != PackageManager.PERMISSION_GRANTED }
            .map { permissions[it] }
        if (denied.any { it in required }) {
            Toast.makeText(this, "Bluetooth permission is required to talk to the watch", Toast.LENGTH_LONG).show()
        } else {
            onPermissionsGranted()
            if (viewModel.hasLocationPermission()) {
                lifecycleScope.launch { viewModel.updateLocation(onlyIfMoved = false) }
            }
        }
    }

    private fun onPermissionsGranted() {
        val serviceIntent = Intent(this, BleForegroundService::class.java)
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

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun DashboardScreen(
    viewModel: MainViewModel,
    onEnableNotificationAccess: () -> Unit,
    onOpenBluetoothSettings: () -> Unit,
    onOpenAppInfo: () -> Unit,
    onForceRescan: () -> Unit,
    onConnectBonded: () -> Unit
) {
    val context = LocalContext.current
    var isNotificationAccessGranted by remember { mutableStateOf(NotificationService.isEnabled(context)) }

    LaunchedEffect(Unit) {
        while (true) {
            isNotificationAccessGranted = NotificationService.isEnabled(context)
            delay(5000L) // Reduced from 2.5s to 5s for performance
        }
    }

    Scaffold(
        topBar = {
            TopAppBar(
                title = {
                    Text(
                        text = "Prabhav's Smartwatch",
                        fontWeight = FontWeight.SemiBold,
                        fontSize = 20.sp,
                        color = MaterialTheme.colorScheme.onBackground
                    )
                },
                actions = {
                    IconButton(onClick = onOpenAppInfo) {
                        Icon(
                            Icons.Default.MoreVert,
                            contentDescription = "App Info",
                            tint = TextSecondary
                        )
                    }
                },
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = Color.Transparent,
                    titleContentColor = MaterialTheme.colorScheme.onBackground
                )
            )
        }
    ) { padding ->
        LazyColumn(
            modifier = Modifier
                .fillMaxSize()
                .padding(padding)
                .padding(horizontal = 16.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp),
            contentPadding = PaddingValues(vertical = 8.dp)
        ) {
            // Notification access warning
            item {
                AnimatedVisibility(visible = !isNotificationAccessGranted) {
                    NotificationWarningCard(onEnableNotificationAccess)
                }
            }

            // Connection status
            item { ConnectionCard(viewModel, onForceRescan, onConnectBonded, onOpenBluetoothSettings) }

            // Quick stats tiles
            item { QuickStatsTiles(viewModel) }

            // Steps this week and the watch's battery over two days
            item { HistoryCard(viewModel) }

            // Troubleshooting steps — shown near top so they're easy to find
            item { TroubleshootCard(onOpenBluetoothSettings, onEnableNotificationAccess, onOpenAppInfo) }

            // Weather the phone is feeding the watch
            item { WeatherCard(viewModel) }

            // Last notification
            item { LastNotificationCard(viewModel) }

            // Remote camera setup
            item { CameraCard() }

            // Agenda permission and what the watch does with the phone
            item { WatchFeaturesCard() }

            // Settings sections (expandable)
            item { WatchControlsCard(viewModel) }
            item { DisplaySettingsCard(viewModel) }
            item { HealthSettingsCard(viewModel) }
            item { DndSettingsCard(viewModel) }
            item { FirmwareCard(viewModel) }
            item { TestActionsCard(viewModel) }
            item { AppsFilterCard(viewModel) }
            item { Spacer(modifier = Modifier.height(20.dp)) }
        }
    }
}

// =============================================================================
// Shared Components
// =============================================================================

@Composable
fun SectionTitle(text: String, icon: ImageVector? = null, modifier: Modifier = Modifier) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = modifier.padding(bottom = 8.dp)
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
            fontSize = 15.sp,
            color = TextPrimary,
            letterSpacing = 0.3.sp
        )
    }
}

@Composable
fun CleanCard(content: @Composable ColumnScope.() -> Unit) {
    Surface(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(16.dp),
        color = BgCard,
        border = BorderStroke(1.dp, CardBorder),
        tonalElevation = 0.dp,
        shadowElevation = 0.dp
    ) {
        Column(
            Modifier
                .fillMaxWidth()
                .padding(16.dp),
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
        color = Color(0xFF1A1111),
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
fun ConnectionCard(
    viewModel: MainViewModel,
    onRescan: () -> Unit,
    onConnectBonded: () -> Unit,
    onOpenBt: () -> Unit
) {
    val connectionState by viewModel.connectionState.collectAsState()
    val connectionDetail by viewModel.connectionDetail.collectAsState()
    val rssi by viewModel.rssi.collectAsState()

    val isConnected = connectionState.startsWith("Connected")
    val isScanning = connectionState.contains("Scanning", ignoreCase = true)

    val statusColor = when {
        isConnected -> StatusConnected
        isScanning -> StatusScanning
        else -> StatusDisconnected
    }
    val statusText = when {
        isConnected -> "Connected"
        isScanning -> "Scanning…"
        else -> "Disconnected"
    }

    CleanCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            // Status indicator
            Box(
                modifier = Modifier
                    .size(48.dp)
                    .clip(RoundedCornerShape(14.dp))
                    .background(statusColor.copy(alpha = 0.1f)),
                contentAlignment = Alignment.Center
            ) {
                if (isScanning) {
                    var pulse by remember { mutableStateOf(false) }
                    LaunchedEffect(Unit) {
                        while (true) { pulse = !pulse; delay(600L) }
                    }
                    Icon(
                        Icons.Default.BluetoothSearching,
                        contentDescription = null,
                        modifier = Modifier
                            .size(24.dp)
                            .alpha(if (pulse) 1f else 0.4f),
                        tint = StatusScanning
                    )
                } else {
                    Icon(
                        if (isConnected) Icons.Default.Bluetooth else Icons.Default.BluetoothDisabled,
                        contentDescription = null,
                        modifier = Modifier.size(24.dp),
                        tint = statusColor
                    )
                }
            }

            Spacer(Modifier.width(14.dp))

            Column(modifier = Modifier.weight(1f)) {
                Row(verticalAlignment = Alignment.CenterVertically) {
                    Box(
                        modifier = Modifier
                            .size(8.dp)
                            .clip(CircleShape)
                            .background(statusColor)
                    )
                    Spacer(Modifier.width(8.dp))
                    Text(
                        text = statusText,
                        fontWeight = FontWeight.SemiBold,
                        fontSize = 16.sp,
                        color = TextPrimary
                    )
                }
                Spacer(Modifier.height(2.dp))
                Text(
                    text = connectionDetail.ifEmpty {
                        when {
                            isConnected -> "Prabhav's Smartwatch"
                            isScanning -> "Looking for Prabhav's Smartwatch…"
                            else -> "Tap Retry to reconnect"
                        }
                    },
                    style = MaterialTheme.typography.bodySmall,
                    color = TextSecondary,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
        }

        Spacer(Modifier.height(12.dp))

        // Action buttons row
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            Button(
                onClick = onRescan,
                modifier = Modifier.weight(1f),
                colors = ButtonDefaults.buttonColors(
                    containerColor = AccentGreen,
                    contentColor = Color.White
                ),
                shape = RoundedCornerShape(12.dp),
                contentPadding = PaddingValues(vertical = 10.dp)
            ) {
                Icon(Icons.Default.Refresh, contentDescription = null, modifier = Modifier.size(16.dp))
                Spacer(Modifier.width(6.dp))
                Text("Retry", fontWeight = FontWeight.Medium, fontSize = 13.sp)
            }
            OutlinedButton(
                onClick = onConnectBonded,
                modifier = Modifier.weight(1f),
                shape = RoundedCornerShape(12.dp),
                border = BorderStroke(1.dp, CardBorder),
                contentPadding = PaddingValues(vertical = 10.dp)
            ) {
                Icon(Icons.Default.Devices, contentDescription = null, modifier = Modifier.size(16.dp), tint = TextSecondary)
                Spacer(Modifier.width(6.dp))
                Text("Paired", fontWeight = FontWeight.Medium, fontSize = 13.sp, color = TextSecondary)
            }
            OutlinedButton(
                onClick = onOpenBt,
                modifier = Modifier.weight(1f),
                shape = RoundedCornerShape(12.dp),
                border = BorderStroke(1.dp, CardBorder),
                contentPadding = PaddingValues(vertical = 10.dp)
            ) {
                Icon(Icons.Default.Settings, contentDescription = null, modifier = Modifier.size(16.dp), tint = TextSecondary)
                Spacer(Modifier.width(6.dp))
                Text("BT", fontWeight = FontWeight.Medium, fontSize = 13.sp, color = TextSecondary)
            }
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

    CleanCard {
        Row(verticalAlignment = Alignment.CenterVertically) {
            SectionTitle("Weather on Watch", Icons.Default.WbSunny, modifier = Modifier.weight(1f))
            if (refreshing) {
                CircularProgressIndicator(color = AccentGreen, strokeWidth = 2.dp, modifier = Modifier.size(18.dp))
            } else {
                IconButton(onClick = { viewModel.refreshWeather() }, modifier = Modifier.size(28.dp)) {
                    Icon(Icons.Default.Refresh, contentDescription = "Refresh weather", tint = AccentGreen, modifier = Modifier.size(18.dp))
                }
            }
        }
        val w = weather
        if (w == null) {
            Text(
                "No weather yet — tap refresh. The phone fetches it and sends it to the watch.",
                style = MaterialTheme.typography.bodySmall,
                color = TextSecondary
            )
        } else {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(temp(w.tempC), fontWeight = FontWeight.SemiBold, fontSize = 28.sp, color = TextPrimary)
                Spacer(Modifier.width(14.dp))
                Column(modifier = Modifier.weight(1f)) {
                    Text(w.condition, fontWeight = FontWeight.Medium, fontSize = 14.sp, color = TextPrimary)
                    Text(
                        "H ${temp(w.hiC)}  ·  L ${temp(w.loC)}" + if (w.humidity in 0..100) "  ·  ${w.humidity}% humidity" else "",
                        style = MaterialTheme.typography.bodySmall,
                        color = TextSecondary
                    )
                }
            }
            Spacer(Modifier.height(6.dp))
            val mins = ((now - w.fetchedAtMs) / 60_000L).coerceAtLeast(0)
            val ago = when {
                w.fetchedAtMs == 0L -> "location changed — refreshing on next connect"
                mins < 1 -> "updated just now"
                mins < 60 -> "updated $mins min ago"
                else -> "updated ${mins / 60} h ago"
            }
            Text(
                listOf(w.place, ago).filter { it.isNotEmpty() }.joinToString("  ·  "),
                style = MaterialTheme.typography.bodySmall,
                color = TextTertiary
            )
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
    Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
        Icon(
            if (granted) Icons.Default.CheckCircle else Icons.Default.ErrorOutline,
            contentDescription = null,
            tint = if (granted) AccentGreen else StatusWarning,
            modifier = Modifier.size(18.dp)
        )
        Spacer(Modifier.width(10.dp))
        Column(modifier = Modifier.weight(1f)) {
            Text(title, fontWeight = FontWeight.Medium, fontSize = 13.sp, color = TextPrimary)
            if (subtitle != null) {
                Text(subtitle, style = MaterialTheme.typography.bodySmall, color = TextTertiary, fontSize = 11.sp)
            }
        }
        if (!granted) {
            TextButton(onClick = onAction) { Text(actionLabel, color = AccentGreen, fontSize = 12.sp) }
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
                fontSize = 11.sp,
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
    val timeoutSec = (viewModel.screenTimeout.collectAsState().value / 1000).coerceIn(2, 60)
    val autoLocation by viewModel.autoLocation.collectAsState()
    var expanded by remember { mutableStateOf(false) }
    val context = LocalContext.current
    var locationLoading by remember { mutableStateOf(false) }
    val scope = rememberCoroutineScope()

    // Text the user is typing; only valid numbers are saved.
    var latText by remember { mutableStateOf("") }
    var lonText by remember { mutableStateOf("") }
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
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable { expanded = !expanded },
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionTitle("Watch Settings", Icons.Default.Tune, modifier = Modifier.weight(1f))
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

                // Location row — fields + Use My Location button
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(8.dp),
                    verticalAlignment = Alignment.Bottom
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        CompactTextField(
                            label = "Latitude",
                            value = latText,
                            onValueChange = { s ->
                                latText = s
                                s.toFloatOrNull()?.takeIf { it in -90f..90f }?.let { viewModel.setWeatherCoords(it, lon) }
                            },
                            icon = Icons.Default.Place
                        )
                        Spacer(Modifier.height(8.dp))
                        CompactTextField(
                            label = "Longitude",
                            value = lonText,
                            onValueChange = { s ->
                                lonText = s
                                s.toFloatOrNull()?.takeIf { it in -180f..180f }?.let { viewModel.setWeatherCoords(lat, it) }
                            },
                            icon = Icons.Default.Place
                        )
                    }
                    // Use My Location button
                    OutlinedButton(
                        onClick = {
                            if (viewModel.hasLocationPermission()) {
                                fetchLocation()
                            } else {
                                locationPermissionLauncher.launch(
                                    arrayOf(Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.ACCESS_FINE_LOCATION)
                                )
                            }
                        },
                        modifier = Modifier
                            .width(64.dp)
                            .height(56.dp),
                        shape = RoundedCornerShape(12.dp),
                        border = BorderStroke(1.dp, if (locationLoading) AccentGreen.copy(alpha = 0.4f) else CardBorder),
                        contentPadding = PaddingValues(0.dp)
                    ) {
                        if (locationLoading) {
                            CircularProgressIndicator(
                                color = AccentGreen,
                                strokeWidth = 2.dp,
                                modifier = Modifier.size(18.dp)
                            )
                        } else {
                            Icon(
                                Icons.Default.MyLocation,
                                contentDescription = "Use my location",
                                tint = AccentGreen,
                                modifier = Modifier.size(22.dp)
                            )
                        }
                    }
                }

                Spacer(Modifier.height(8.dp))
                Row(verticalAlignment = Alignment.CenterVertically, modifier = Modifier.fillMaxWidth()) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text("Follow my location", fontWeight = FontWeight.Medium, fontSize = 13.sp, color = TextPrimary)
                        Text(
                            "Update weather location when you open the app",
                            style = MaterialTheme.typography.bodySmall,
                            color = TextSecondary
                        )
                    }
                    Switch(
                        checked = autoLocation,
                        onCheckedChange = { viewModel.setAutoLocation(it) },
                        colors = SwitchDefaults.colors(
                            checkedThumbColor = Color.White,
                            checkedTrackColor = AccentGreen,
                            uncheckedThumbColor = TextSecondary,
                            uncheckedTrackColor = Bg3,
                            uncheckedBorderColor = CardBorder
                        )
                    )
                }

                Spacer(Modifier.height(12.dp))

                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Text(
                        "Screen Timeout",
                        style = MaterialTheme.typography.labelMedium,
                        color = TextSecondary,
                        modifier = Modifier.weight(1f)
                    )
                    Text(
                        "${timeoutSec}s",
                        fontWeight = FontWeight.SemiBold,
                        fontSize = 14.sp,
                        color = AccentGreen
                    )
                }
                Slider(
                    value = timeoutSec.toFloat(),
                    onValueChange = { viewModel.setScreenTimeoutSec(it.toInt()) },
                    valueRange = 2f..60f,
                    steps = 57,
                    modifier = Modifier.fillMaxWidth(),
                    colors = SliderDefaults.colors(
                        thumbColor = AccentGreen,
                        activeTrackColor = AccentGreen,
                        inactiveTrackColor = Bg3
                    )
                )
                Spacer(Modifier.height(8.dp))
                Button(
                    onClick = { viewModel.syncAllConfig() },
                    modifier = Modifier.fillMaxWidth(),
                    colors = ButtonDefaults.buttonColors(
                        containerColor = AccentGreen,
                        contentColor = Color.White
                    ),
                    shape = RoundedCornerShape(12.dp),
                    contentPadding = PaddingValues(vertical = 12.dp)
                ) {
                    Icon(Icons.Default.Sync, contentDescription = null, modifier = Modifier.size(16.dp))
                    Spacer(Modifier.width(6.dp))
                    Text("Re-sync Everything Now", fontWeight = FontWeight.Medium)
                }
                Text(
                    "Settings sync to the watch automatically when you change them.",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextTertiary,
                    modifier = Modifier.padding(top = 6.dp)
                )
            }
        }
    }
}

@Composable
fun CompactTextField(
    label: String,
    value: String,
    onValueChange: (String) -> Unit,
    icon: ImageVector? = null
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
fun DisplaySettingsCard(viewModel: MainViewModel) {
    val brightness by viewModel.brightness.collectAsState()
    val vibration by viewModel.vibrationStrength.collectAsState()
    val watchface by viewModel.watchfaceStyle.collectAsState()
    val aodMode by viewModel.aodMode.collectAsState()
    var expanded by remember { mutableStateOf(false) }

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable { expanded = !expanded },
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

                // Brightness
                SettingSlider(
                    label = "Brightness",
                    value = brightness,
                    onValueChange = { viewModel.setBrightness(it) },
                    range = 0f..100f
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
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    listOf("Digital", "Minimal", "Classic", "Bold").forEachIndexed { idx, name ->
                        ChoiceChip(name, selected = watchface == idx, modifier = Modifier.weight(1f)) {
                            viewModel.setWatchfaceStyle(idx)
                        }
                    }
                }

                Spacer(Modifier.height(12.dp))
                Divider(color = DividerColor)
                Spacer(Modifier.height(12.dp))

                // Always-on display mode
                Text("Always-on Display", style = MaterialTheme.typography.labelMedium, color = TextSecondary)
                Spacer(Modifier.height(8.dp))
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    listOf(
                        WatchProtocol.Aod.OFF to "Off",
                        WatchProtocol.Aod.SMART to "Smart",
                        WatchProtocol.Aod.ALWAYS to "Always"
                    ).forEach { (mode, name) ->
                        ChoiceChip(name, selected = aodMode == mode, modifier = Modifier.weight(1f)) {
                            viewModel.setAodMode(mode)
                        }
                    }
                }
                Spacer(Modifier.height(6.dp))
                Text(
                    when (aodMode) {
                        WatchProtocol.Aod.OFF -> "Screen turns off when idle — raise your wrist or press the button. Best battery life."
                        WatchProtocol.Aod.ALWAYS -> "Dim clock whenever idle. Uses the most battery."
                        else -> "Dim clock while you wear it; off at night (your DND hours) and when the watch is lying still."
                    },
                    style = MaterialTheme.typography.bodySmall,
                    color = TextTertiary
                )
            }
        }
    }
}

@Composable
fun ChoiceChip(label: String, selected: Boolean, modifier: Modifier = Modifier, onClick: () -> Unit) {
    Surface(
        modifier = modifier
            .clip(RoundedCornerShape(10.dp))
            .clickable { onClick() },
        shape = RoundedCornerShape(10.dp),
        color = if (selected) AccentGreen.copy(alpha = 0.15f) else Bg2,
        border = BorderStroke(1.dp, if (selected) AccentGreen.copy(alpha = 0.4f) else CardBorder)
    ) {
        Text(
            text = label,
            modifier = Modifier.padding(vertical = 8.dp, horizontal = 4.dp),
            textAlign = androidx.compose.ui.text.style.TextAlign.Center,
            fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
            fontSize = 12.sp,
            color = if (selected) AccentGreen else TextSecondary,
            maxLines = 1
        )
    }
}

@Composable
fun SettingSlider(
    label: String,
    value: Int,
    onValueChange: (Int) -> Unit,
    range: ClosedFloatingPointRange<Float>
) {
    Row(
        verticalAlignment = Alignment.CenterVertically,
        modifier = Modifier.fillMaxWidth()
    ) {
        Text(
            label,
            style = MaterialTheme.typography.labelMedium,
            color = TextSecondary,
            modifier = Modifier.width(80.dp)
        )
        Slider(
            value = value.toFloat(),
            onValueChange = { onValueChange(it.toInt()) },
            valueRange = range,
            modifier = Modifier.weight(1f),
            colors = SliderDefaults.colors(
                thumbColor = AccentGreen,
                activeTrackColor = AccentGreen,
                inactiveTrackColor = Bg3
            )
        )
        Text(
            "$value%",
            fontWeight = FontWeight.Medium,
            fontSize = 13.sp,
            color = AccentGreen,
            modifier = Modifier.width(40.dp),
            textAlign = androidx.compose.ui.text.style.TextAlign.End
        )
    }
}

// =============================================================================
// Health & Fitness
// =============================================================================

@Composable
fun HealthSettingsCard(viewModel: MainViewModel) {
    val stepGoal by viewModel.stepGoal.collectAsState()
    val unitsImperial by viewModel.unitsImperial.collectAsState()
    var expanded by remember { mutableStateOf(false) }

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable { expanded = !expanded },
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
                    modifier = Modifier.fillMaxWidth(),
                    colors = SliderDefaults.colors(
                        thumbColor = AccentGreen,
                        activeTrackColor = AccentGreen,
                        inactiveTrackColor = Bg3
                    )
                )
                Spacer(Modifier.height(4.dp))

                // Quick presets
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    listOf(5000, 8000, 10000, 15000).forEach { target ->
                        val selected = stepGoal == target
                        Surface(
                            modifier = Modifier
                                .weight(1f)
                                .clip(RoundedCornerShape(10.dp))
                                .clickable { viewModel.setStepGoal(target) },
                            shape = RoundedCornerShape(10.dp),
                            color = if (selected) AccentGreen.copy(alpha = 0.15f) else Bg2,
                            border = BorderStroke(1.dp, if (selected) AccentGreen.copy(alpha = 0.4f) else CardBorder)
                        ) {
                            Text(
                                "${target / 1000}k",
                                modifier = Modifier.padding(vertical = 8.dp),
                                textAlign = androidx.compose.ui.text.style.TextAlign.Center,
                                fontWeight = if (selected) FontWeight.SemiBold else FontWeight.Normal,
                                fontSize = 13.sp,
                                color = if (selected) AccentGreen else TextSecondary
                            )
                        }
                    }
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
                        onCheckedChange = { viewModel.setUnitsImperial(it) },
                        colors = SwitchDefaults.colors(
                            checkedThumbColor = Color.White,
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
    val dndEnabled by viewModel.dndEnabled.collectAsState()
    val startH by viewModel.dndStartHour.collectAsState()
    val startM by viewModel.dndStartMin.collectAsState()
    val endH by viewModel.dndEndHour.collectAsState()
    val endM by viewModel.dndEndMin.collectAsState()

    fun pad(n: Int) = n.toString().padStart(2, '0')

    CleanCard {
        SectionTitle("Do Not Disturb", Icons.Default.DoDisturbAlt)
        Row(
            verticalAlignment = Alignment.CenterVertically,
            modifier = Modifier.fillMaxWidth()
        ) {
            Column(modifier = Modifier.weight(1f)) {
                Text(
                    "Scheduled DND",
                    fontWeight = FontWeight.Medium,
                    fontSize = 14.sp,
                    color = TextPrimary
                )
                Text(
                    "Silence notifications between hours",
                    style = MaterialTheme.typography.bodySmall,
                    color = TextSecondary
                )
            }
            Switch(
                checked = dndEnabled,
                onCheckedChange = { viewModel.setDndEnabled(it) },
                colors = SwitchDefaults.colors(
                    checkedThumbColor = Color.White,
                    checkedTrackColor = AccentGreen,
                    uncheckedThumbColor = TextSecondary,
                    uncheckedTrackColor = Bg3,
                    uncheckedBorderColor = CardBorder
                )
            )
        }
        AnimatedVisibility(visible = dndEnabled) {
            Column(modifier = Modifier.padding(top = 12.dp)) {
                Divider(color = DividerColor)
                Spacer(Modifier.height(12.dp))
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.spacedBy(12.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Column(modifier = Modifier.weight(1f)) {
                        Text("Start", style = MaterialTheme.typography.labelMedium, color = TextSecondary)
                        var sExpanded by remember { mutableStateOf(false) }
                        ExposedDropdownMenuBox(expanded = sExpanded, onExpandedChange = { sExpanded = it }) {
                            OutlinedTextField(
                                value = "${pad(startH)}:${pad(startM)}",
                                onValueChange = {},
                                readOnly = true,
                                trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(expanded = sExpanded) },
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .menuAnchor(),
                                shape = RoundedCornerShape(12.dp),
                                colors = OutlinedTextFieldDefaults.colors(
                                    unfocusedContainerColor = Bg2.copy(alpha = 0.5f),
                                    unfocusedBorderColor = CardBorder,
                                    focusedBorderColor = AccentGreen
                                )
                            )
                            ExposedDropdownMenu(expanded = sExpanded, onDismissRequest = { sExpanded = false }) {
                                (0 until 24).forEach { h ->
                                    listOf(0, 15, 30, 45).forEach { m ->
                                        DropdownMenuItem(
                                            text = { Text("${pad(h)}:${pad(m)}") },
                                            onClick = { viewModel.setDndStart(h, m); sExpanded = false }
                                        )
                                    }
                                }
                            }
                        }
                    }
                    Column(modifier = Modifier.weight(1f)) {
                        Text("End", style = MaterialTheme.typography.labelMedium, color = TextSecondary)
                        var eExpanded by remember { mutableStateOf(false) }
                        ExposedDropdownMenuBox(expanded = eExpanded, onExpandedChange = { eExpanded = it }) {
                            OutlinedTextField(
                                value = "${pad(endH)}:${pad(endM)}",
                                onValueChange = {},
                                readOnly = true,
                                trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(expanded = eExpanded) },
                                modifier = Modifier
                                    .fillMaxWidth()
                                    .menuAnchor(),
                                shape = RoundedCornerShape(12.dp),
                                colors = OutlinedTextFieldDefaults.colors(
                                    unfocusedContainerColor = Bg2.copy(alpha = 0.5f),
                                    unfocusedBorderColor = CardBorder,
                                    focusedBorderColor = AccentGreen
                                )
                            )
                            ExposedDropdownMenu(expanded = eExpanded, onDismissRequest = { eExpanded = false }) {
                                (0 until 24).forEach { h ->
                                    listOf(0, 15, 30, 45).forEach { m ->
                                        DropdownMenuItem(
                                            text = { Text("${pad(h)}:${pad(m)}") },
                                            onClick = { viewModel.setDndEnd(h, m); eExpanded = false }
                                        )
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

// =============================================================================
// Actions & Tests
// =============================================================================

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun TestActionsCard(viewModel: MainViewModel) {
    val context = LocalContext.current
    var message by remember { mutableStateOf("Hello from Smartwatch!") }
    var appName by remember { mutableStateOf("Custom") }
    var expanded by remember { mutableStateOf(false) }
    var sectionExpanded by remember { mutableStateOf(false) }

    val quickApps = listOf(
        "Custom", "WhatsApp", "Gmail", "Messages", "Instagram", "Telegram", "Phone", "Spotify", "System"
    )

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable { sectionExpanded = !sectionExpanded },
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
                        contentColor = Color.White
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
                Row(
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
fun AppsFilterCard(viewModel: MainViewModel) {
    val context = LocalContext.current
    val coroutineScope = rememberCoroutineScope()
    val allowed by viewModel.allowedApps.collectAsState()
    var query by remember { mutableStateOf("") }
    var onlyAllowed by remember { mutableStateOf(false) }
    var sectionExpanded by remember { mutableStateOf(false) }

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

    CleanCard {
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .clickable { sectionExpanded = !sectionExpanded },
            verticalAlignment = Alignment.CenterVertically
        ) {
            SectionTitle("Notification Filters", Icons.Default.Apps, modifier = Modifier.weight(1f))
            Text(
                "${allowed.size}",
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
                        "${allowed.size} of ${installedApps.size} apps enabled",
                        style = MaterialTheme.typography.bodySmall,
                        color = TextTertiary,
                        modifier = Modifier.padding(bottom = 8.dp)
                    )
                    OutlinedTextField(
                        value = query,
                        onValueChange = { query = it },
                        modifier = Modifier.fillMaxWidth(),
                        placeholder = { Text("Search apps…", color = TextTertiary) },
                        leadingIcon = { Icon(Icons.Default.Search, contentDescription = null, tint = TextTertiary) },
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
                                        .clickable { viewModel.toggleApp(app.pkg) }
                                        .padding(vertical = 5.dp),
                                    verticalAlignment = Alignment.CenterVertically
                                ) {
                                    AppIcon(drawable = app.icon, size = 34.dp)
                                    Spacer(Modifier.width(10.dp))
                                    Column(modifier = Modifier.weight(1f)) {
                                        Text(
                                            text = app.label,
                                            fontWeight = FontWeight.Medium,
                                            fontSize = 13.sp,
                                            color = TextPrimary,
                                            maxLines = 1,
                                            overflow = TextOverflow.Ellipsis
                                        )
                                        Text(
                                            text = app.pkg,
                                            fontSize = 10.sp,
                                            color = TextTertiary,
                                            maxLines = 1,
                                            overflow = TextOverflow.Ellipsis
                                        )
                                    }
                                    Checkbox(
                                        checked = app.pkg in allowed,
                                        onCheckedChange = { viewModel.toggleApp(app.pkg) },
                                        colors = CheckboxDefaults.colors(
                                            checkedColor = AccentGreen,
                                            uncheckedColor = TextTertiary,
                                            checkmarkColor = Color.White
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
                .clickable { expanded = !expanded },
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
            Text(title, fontWeight = FontWeight.Medium, fontSize = 13.sp, color = TextPrimary)
            Text(body, style = MaterialTheme.typography.bodySmall, color = TextSecondary, fontSize = 11.sp)
        }
        action()
    }
}

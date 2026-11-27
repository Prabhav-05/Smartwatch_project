package com.smartwatch.companion

import android.Manifest
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.content.pm.PackageManager
import android.os.Build
import android.os.BatteryManager
import androidx.activity.compose.BackHandler
import androidx.compose.animation.Crossfade
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.saveable.rememberSaveableStateHolder
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalDensity
import androidx.compose.ui.platform.LocalLifecycleOwner
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.*
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.tooling.preview.Preview
import androidx.core.content.ContextCompat
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import java.time.LocalDate
import java.time.format.DateTimeFormatter
import java.util.Locale

private enum class HomeTab(val title: String, val icon: ImageVector) {
    TODAY("Today", Icons.Default.WbSunny),
    ACTIVITY("Activity", Icons.Default.BarChart),
    WATCH("Watch", Icons.Default.Watch),
    SETTINGS("Settings", Icons.Default.Tune)
}
private enum class Detail(val title: String, val subtitle: String) {
    DISPLAY("Display & brightness", "Make your watch feel like yours."),
    AGENDA("Agenda & watch guide", "Your calendars and everyday watch controls."),
    CAMERA("Remote camera", "Set up the camera, then shoot from your wrist."),
    FIRMWARE("Firmware update", "Keep your watch up to date over Bluetooth."),
    CONNECTION("Watch connection", "Connection status and ways to reconnect."),
    GOALS("Goals & units", "Set a daily target that works for you."),
    APPEARANCE("App appearance", "A little more personal. Light, dark, or in sync with your phone."),
    NOTIFICATIONS("Notifications", "Choose which apps can reach your wrist."),
    DND("Do not disturb", "Make space for quieter hours."),
    WEATHER("Weather location", "Choose the location used for weather on your watch."),
    SUPPORT("Help & permissions", "Everything you need to keep things connected."),
    HEALTH("Health Connect", "Share your watch steps with Google Fit and compatible apps."),
    DIAGNOSTICS("Watch tools", "Send a test message and check watch controls.")
}
private data class MenuEntry(val title: String, val subtitle: String, val icon: ImageVector, val detail: Detail)

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun CompanionApp(
    viewModel: MainViewModel,
    onEnableNotificationAccess: () -> Unit,
    onOpenBluetoothSettings: () -> Unit,
    onOpenAppInfo: () -> Unit,
    onForceRescan: () -> Unit,
    onConnectBonded: () -> Unit
) {
    var tabName by rememberSaveable { mutableStateOf(HomeTab.TODAY.name) }
    var detailName by rememberSaveable { mutableStateOf<String?>(null) }
    val tab = HomeTab.values().firstOrNull { it.name == tabName } ?: HomeTab.TODAY
    val detail = Detail.values().firstOrNull { it.name == detailName }
    val route = detail?.let { "detail:${it.name}" } ?: "tab:${tab.name}"
    val saved = rememberSaveableStateHolder()
    val connected by viewModel.connectionState.collectAsState()
    val context = LocalContext.current
    var notificationAccess by remember { mutableStateOf(NotificationService.isEnabled(context)) }
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    DisposableEffect(lifecycle) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) notificationAccess = NotificationService.isEnabled(context)
        }
        lifecycle.addObserver(observer)
        onDispose { lifecycle.removeObserver(observer) }
    }
    fun open(value: Detail) { detailName = value.name }
    fun switch(value: HomeTab) { tabName = value.name; detailName = null }
    BackHandler(detail != null || tab != HomeTab.TODAY) {
        if (detail != null) detailName = null else switch(HomeTab.TODAY)
    }

    BoxWithConstraints(Modifier.fillMaxSize()) {
        val largeText = LocalDensity.current.fontScale > 1.3f
        val shortHeight = maxHeight < 500.dp
        val rail = maxWidth >= 600.dp && !(largeText && shortHeight)
        val useDrawer = largeText && !rail
        val drawerState = rememberDrawerState(DrawerValue.Closed)
        val scope = rememberCoroutineScope()
        val mainContent: @Composable () -> Unit = {
        Row(Modifier.fillMaxSize()) {
            if (rail) NavigationRail(modifier = Modifier.width(if (largeText) 140.dp else 88.dp), containerColor = MaterialTheme.colorScheme.surface) {
                if (!shortHeight) {
                    Spacer(Modifier.height(24.dp))
                    Icon(Icons.Default.Watch, null, tint = AccentGreen, modifier = Modifier.size(32.dp))
                    Spacer(Modifier.height(32.dp))
                }
                HomeTab.values().forEach { destination ->
                    NavigationRailItem(selected = tab == destination, onClick = { switch(destination) },
                        icon = { Icon(destination.icon, null) }, label = { Text(destination.title) },
                        colors = NavigationRailItemDefaults.colors(indicatorColor = MaterialTheme.colorScheme.primaryContainer,
                            selectedIconColor = MaterialTheme.colorScheme.onPrimaryContainer,
                            selectedTextColor = MaterialTheme.colorScheme.primary,
                            unselectedIconColor = MaterialTheme.colorScheme.onSurfaceVariant,
                            unselectedTextColor = MaterialTheme.colorScheme.onSurfaceVariant))
                    if (!shortHeight) Spacer(Modifier.height(8.dp))
                }
            }
            Scaffold(
                modifier = Modifier.weight(1f),
                containerColor = MaterialTheme.colorScheme.background,
                topBar = {
                    TopAppBar(
                        title = { Text(detail?.title ?: "Prabhav's Smartwatch", style = MaterialTheme.typography.titleMedium,
                            maxLines = 1, overflow = TextOverflow.Ellipsis) },
                        navigationIcon = {
                            if (detail != null) IconButton(onClick = { detailName = null }) {
                                Icon(Icons.AutoMirrored.Filled.ArrowBack, "Back")
                            } else if (useDrawer) IconButton(onClick = { scope.launch { drawerState.open() } }) {
                                Icon(Icons.Default.Menu, "Open navigation")
                            }
                        },
                        actions = {
                            if (detail == null) IconButton(onClick = { open(Detail.APPEARANCE) }) {
                                Icon(Icons.Default.Palette, "App appearance", tint = TextSecondary)
                            }
                        },
                        colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.background)
                    )
                },
                bottomBar = {
                    if (!rail && !useDrawer) NavigationBar(modifier = Modifier.heightIn(min = if (largeText) 120.dp else 80.dp),
                        containerColor = MaterialTheme.colorScheme.surface, tonalElevation = 0.dp) {
                        HomeTab.values().forEach { destination ->
                            NavigationBarItem(selected = tab == destination, onClick = { switch(destination) },
                                icon = { Icon(destination.icon, null) },
                                label = { Text(destination.title, maxLines = 2, textAlign = TextAlign.Center) }, alwaysShowLabel = true,
                                colors = NavigationBarItemDefaults.colors(indicatorColor = MaterialTheme.colorScheme.primaryContainer,
                                    selectedIconColor = MaterialTheme.colorScheme.onPrimaryContainer,
                                    selectedTextColor = MaterialTheme.colorScheme.onSurface,
                                    unselectedIconColor = MaterialTheme.colorScheme.onSurfaceVariant,
                                    unselectedTextColor = MaterialTheme.colorScheme.onSurfaceVariant))
                        }
                    }
                }
            ) { insets ->
                Crossfade(targetState = route, animationSpec = tween(180), label = "Page transition",
                    modifier = Modifier.fillMaxSize().padding(insets)) { page ->
                    saved.SaveableStateProvider(page) {
                        val pageDetail = Detail.values().firstOrNull { page == "detail:${it.name}" }
                        val pageTab = HomeTab.values().firstOrNull { page == "tab:${it.name}" } ?: HomeTab.TODAY
                        Box(Modifier.fillMaxSize(), contentAlignment = Alignment.TopCenter) {
                            LazyColumn(
                                modifier = Modifier.widthIn(max = 760.dp).fillMaxWidth().imePadding().testTag("page-list"),
                                state = rememberLazyListState(),
                                contentPadding = PaddingValues(horizontal = if (rail) 32.dp else 20.dp, vertical = 12.dp),
                                verticalArrangement = Arrangement.spacedBy(16.dp)
                            ) {
                                if (pageDetail != null) {
                                    item { Text(pageDetail.subtitle, style = MaterialTheme.typography.bodyLarge,
                                        color = TextSecondary, modifier = Modifier.padding(bottom = 8.dp)) }
                                    when (pageDetail) {
                                        Detail.DISPLAY -> {
                                            item { DisplaySettingsCard(viewModel, initiallyExpanded = true) }
                                            item { ScreenTimeoutCard(viewModel) }
                                        }
                                        Detail.AGENDA -> item { WatchFeaturesCard(viewModel) }
                                        Detail.CAMERA -> item { CameraCard() }
                                        Detail.FIRMWARE -> item { FirmwareCard(viewModel) }
                                        Detail.CONNECTION -> item { ConnectionCard(viewModel, onForceRescan, onConnectBonded, onOpenBluetoothSettings) }
                                        Detail.GOALS -> item { HealthSettingsCard(viewModel, initiallyExpanded = true) }
                                        Detail.APPEARANCE -> item { AppAppearanceCard(viewModel) }
                                        Detail.NOTIFICATIONS -> {
                                            if (!notificationAccess) item { NotificationWarningCard(onEnableNotificationAccess) }
                                            item { AppsFilterCard(viewModel, initiallyExpanded = true) }
                                        }
                                        Detail.DND -> item { DndSettingsCard(viewModel) }
                                        Detail.WEATHER -> item { WatchControlsCard(viewModel) }
                                        Detail.SUPPORT -> {
                                            item { PermissionSummary(onEnableNotificationAccess, onOpenAppInfo) }
                                            item { TroubleshootCard(onOpenBluetoothSettings, onEnableNotificationAccess, onOpenAppInfo) }
                                        }
                                        Detail.HEALTH -> item { HealthSyncCard() }
                                        Detail.DIAGNOSTICS -> item { TestActionsCard(viewModel, initiallyExpanded = true) }
                                    }
                                } else when (pageTab) {
                                    HomeTab.TODAY -> {
                                        item { PageHeading("Today", todayDate().format(DateTimeFormatter.ofPattern("EEEE, d MMMM", Locale.getDefault()))) }
                                        item { WatchStatus(connected, onClick = { switch(HomeTab.WATCH) }) }
                                        if (!notificationAccess) item { NotificationWarningCard(onEnableNotificationAccess) }
                                        item { DailyMovement(viewModel) { switch(HomeTab.ACTIVITY) } }
                                        item { BatterySummary(viewModel) }
                                        item { WatchQuickActions(viewModel, connected.startsWith("Connected")) }
                                        item { WeatherCard(viewModel) }
                                        item { LastNotificationCard(viewModel) }
                                        item { TextButton(onClick = { open(Detail.NOTIFICATIONS) }) {
                                            Text("Manage notifications"); Icon(Icons.Default.ChevronRight, null)
                                        } }
                                    }
                                    HomeTab.ACTIVITY -> {
                                        item { PageHeading("Activity", "Every step adds up.") }
                                        item { HistoryCard(viewModel) }
                                        item { MenuGroup("Your preferences", listOf(MenuEntry("Goals & units", "Daily target, presets and measurement units", Icons.Default.Flag, Detail.GOALS), MenuEntry("Health Connect", "Share steps with Google Fit and other apps", Icons.Default.FavoriteBorder, Detail.HEALTH)), ::open) }
                                    }
                                    HomeTab.WATCH -> {
                                        item { PageHeading("My watch", "A little technology. Your everyday companion.") }
                                        item { WatchDeviceCard(viewModel) { open(Detail.CONNECTION) } }
                                        item { WatchQuickActions(viewModel, connected.startsWith("Connected")) }
                                        item { MenuGroup("Make it yours", listOf(
                                            MenuEntry("Display & brightness", "Watchfaces, AOD, brightness and timeout", Icons.Default.Brightness6, Detail.DISPLAY),
                                            MenuEntry("Agenda & watch guide", "Calendars, permissions and button controls", Icons.Default.Event, Detail.AGENDA)
                                        ), ::open) }
                                        item { MenuGroup("Watch essentials", listOf(
                                            MenuEntry("Remote camera", "Set up and open your phone camera", Icons.Default.PhotoCamera, Detail.CAMERA),
                                            MenuEntry("Firmware update", "Update your watch over Bluetooth", Icons.Default.SystemUpdate, Detail.FIRMWARE),
                                            MenuEntry("Connection", "Status, reconnect and Bluetooth settings", Icons.Default.Bluetooth, Detail.CONNECTION)
                                        ), ::open) }
                                    }
                                    HomeTab.SETTINGS -> {
                                        item { PageHeading("Settings", "Everything in its place.") }
                                        item { MenuGroup("Personalize", listOf(
                                            MenuEntry("App appearance", "Theme and wallpaper colors", Icons.Default.Palette, Detail.APPEARANCE),
                                            MenuEntry("Health Connect", "Step sharing, permissions and sync status", Icons.Default.FavoriteBorder, Detail.HEALTH),
                                            MenuEntry("Notifications", "Choose the apps that reach your watch", Icons.Default.NotificationsNone, Detail.NOTIFICATIONS),
                                            MenuEntry("Do not disturb", "Your quiet-hours schedule", Icons.Default.DoNotDisturbOn, Detail.DND),
                                            MenuEntry("Weather location", "Current location or saved coordinates", Icons.Default.Place, Detail.WEATHER)
                                        ), ::open) }
                                        item { MenuGroup("Connection & support", listOf(
                                            MenuEntry("Watch connection", "Reconnect or open Bluetooth settings", Icons.Default.Bluetooth, Detail.CONNECTION),
                                            MenuEntry("Help & permissions", "Setup, permissions and troubleshooting", Icons.Default.HelpOutline, Detail.SUPPORT),
                                            MenuEntry("Watch tools", "Test notifications and device actions", Icons.Default.Build, Detail.DIAGNOSTICS)
                                        ), ::open) }
                                        item {
                                            val version = remember(context) { runCatching { context.packageManager.getPackageInfo(context.packageName, 0).versionName }.getOrDefault("") }
                                            Text("Made for your everyday.\nSmartwatch Companion $version", color = TextSecondary,
                                                style = MaterialTheme.typography.bodySmall, textAlign = TextAlign.Center,
                                                modifier = Modifier.fillMaxWidth().padding(16.dp))
                                        }
                                    }
                                }
                                item { Spacer(Modifier.height(16.dp)) }
                            }
                        }
                    }
                }
            }
        }
        }
        if (useDrawer) ModalNavigationDrawer(drawerState = drawerState, drawerContent = {
            ModalDrawerSheet(modifier = Modifier.width(336.dp), drawerContainerColor = MaterialTheme.colorScheme.surface) {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                Text("Navigation", style = if (shortHeight) MaterialTheme.typography.titleMedium else MaterialTheme.typography.titleLarge,
                    modifier = Modifier.padding(horizontal = 24.dp, vertical = if (shortHeight) 8.dp else 24.dp))
                HomeTab.values().forEach { destination ->
                    NavigationDrawerItem(selected = tab == destination,
                        onClick = { switch(destination); scope.launch { drawerState.close() } },
                        icon = { Icon(destination.icon, null) }, label = { Text(destination.title) },
                        modifier = Modifier.padding(horizontal = 12.dp, vertical = 4.dp),
                        colors = NavigationDrawerItemDefaults.colors(
                            selectedContainerColor = MaterialTheme.colorScheme.primaryContainer,
                            selectedIconColor = MaterialTheme.colorScheme.onPrimaryContainer,
                            selectedTextColor = MaterialTheme.colorScheme.onPrimaryContainer,
                            unselectedTextColor = MaterialTheme.colorScheme.onSurface,
                            unselectedIconColor = MaterialTheme.colorScheme.onSurfaceVariant))
                }
                }
            }
        }) { mainContent() } else mainContent()
    }
}

@Composable
internal fun todayDate(): LocalDate {
    val today by produceState(LocalDate.now()) {
        while (true) { delay(60_000); value = LocalDate.now() }
    }
    return today
}

@Composable
private fun PageHeading(title: String, subtitle: String) {
    Column(Modifier.padding(top = 4.dp, bottom = 8.dp)) {
        Text(title, style = MaterialTheme.typography.headlineLarge, color = TextPrimary,
            modifier = Modifier.semantics { heading() })
        Spacer(Modifier.height(6.dp))
        Text(subtitle, style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
    }
}

@Composable
private fun WatchStatus(state: String, onClick: () -> Unit) {
    val online = state.startsWith("Connected")
    Surface(onClick = onClick, shape = RoundedCornerShape(20.dp), color = MaterialTheme.colorScheme.surface) {
        Row(Modifier.fillMaxWidth().heightIn(min = 64.dp).padding(horizontal = 16.dp, vertical = 12.dp),
            verticalAlignment = Alignment.CenterVertically) {
            Icon(if (online) Icons.Default.BluetoothConnected else Icons.Default.BluetoothDisabled, null,
                tint = if (online) AccentGreen else TextSecondary, modifier = Modifier.size(20.dp))
            Spacer(Modifier.width(12.dp))
            Column(Modifier.weight(1f)) {
                Text(if (online) "Your watch is connected" else if (state.contains("Scanning")) "Looking for your watch" else "Your watch is offline",
                    style = MaterialTheme.typography.titleSmall)
                if (!online) Text("Saved activity is still here", style = MaterialTheme.typography.bodySmall, color = TextSecondary)
            }
            Icon(Icons.Default.ChevronRight, null, tint = TextSecondary)
        }
    }
}

@Composable
private fun DailyMovement(viewModel: MainViewModel, onActivity: () -> Unit) {
    val steps by viewModel.watchSteps.collectAsState()
    val day by viewModel.watchStepsDay.collectAsState()
    val goal by viewModel.stepGoal.collectAsState()
    val known = day == todayDate().toString() && steps >= 0
    DailyMovementCard(if (known) steps else null, goal, onActivity)
}

@Composable
internal fun DailyMovementCard(steps: Int?, goal: Int, onActivity: () -> Unit) {
    val colors = MaterialTheme.colorScheme
    val progress = ((steps ?: 0).toFloat() / goal.coerceAtLeast(1)).coerceIn(0f, 1f)
    val animated by animateFloatAsState(progress, tween(450), label = "Daily step progress")
    val largeText = LocalDensity.current.fontScale > 1.3f
    Surface(shape = RoundedCornerShape(32.dp), color = colors.primaryContainer, contentColor = colors.onPrimaryContainer) {
        Column(Modifier.fillMaxWidth().padding(24.dp)) {
            Text("DAILY MOVEMENT", style = MaterialTheme.typography.labelMedium, letterSpacing = 1.5.sp)
            Spacer(Modifier.height(24.dp))
            BoxWithConstraints(Modifier.fillMaxWidth()) {
                val numbers: @Composable () -> Unit = {
                    Column {
                        Text(steps?.let { String.format(Locale.getDefault(), "%,d", it) } ?: "—",
                            style = MaterialTheme.typography.displayLarge.copy(fontFeatureSettings = "tnum"))
                        Text("of ${String.format(Locale.getDefault(), "%,d", goal)} steps",
                            style = MaterialTheme.typography.bodyMedium)
                    }
                }
                val ring: @Composable () -> Unit = {
                    Box(Modifier.size(104.dp).clearAndSetSemantics { }, contentAlignment = Alignment.Center) {
                        Canvas(Modifier.fillMaxSize().padding(7.dp)) {
                            val stroke = 10.dp.toPx()
                            drawArc(colors.onPrimaryContainer.copy(alpha = .12f), -90f, 360f, false, style = Stroke(stroke, cap = StrokeCap.Round))
                            if (animated > 0) drawArc(colors.onPrimaryContainer, -90f, 360f * animated, false, style = Stroke(stroke, cap = StrokeCap.Round))
                        }
                        Icon(if (progress >= 1) Icons.Default.Check else Icons.Default.DirectionsWalk, null, modifier = Modifier.size(30.dp))
                    }
                }
                if (largeText || maxWidth < 270.dp) Column(verticalArrangement = Arrangement.spacedBy(20.dp)) { numbers(); ring() }
                else Row(verticalAlignment = Alignment.CenterVertically) {
                    Box(Modifier.weight(1f)) { numbers() }; Spacer(Modifier.width(12.dp)); ring()
                }
            }
            Spacer(Modifier.height(20.dp))
            Text(when { steps == null -> "Connect your watch for today's activity."
                steps >= goal -> "Daily goal reached. Nice work."
                else -> "${String.format(Locale.getDefault(), "%,d", (goal - steps).coerceAtLeast(0))} steps to your daily goal." },
                style = MaterialTheme.typography.bodyMedium)
            Spacer(Modifier.height(12.dp))
            TextButton(onClick = onActivity, colors = ButtonDefaults.textButtonColors(contentColor = colors.onPrimaryContainer),
                contentPadding = PaddingValues(horizontal = 0.dp), modifier = Modifier.heightIn(min = 48.dp)) {
                Text("View activity"); Spacer(Modifier.width(4.dp)); Icon(Icons.Default.ChevronRight, null, Modifier.size(20.dp))
            }
        }
    }
}

@Composable
private fun BatterySummary(viewModel: MainViewModel) {
    val watch by viewModel.watchBattery.collectAsState()
    val phone = phoneBatteryPercent()
    val charging by viewModel.watchCharging.collectAsState()
    if (LocalDensity.current.fontScale > 1.3f) Column(verticalArrangement = Arrangement.spacedBy(12.dp)) {
        MetricTile("Watch battery", if (watch >= 0) "$watch%" else "—", if (charging) "Charging" else "Last reported", Icons.Default.Watch, Modifier.fillMaxWidth())
        MetricTile("Phone battery", if (phone >= 0) "$phone%" else "—", "This phone", Icons.Default.PhoneAndroid, Modifier.fillMaxWidth())
    } else Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        MetricTile("Watch battery", if (watch >= 0) "$watch%" else "—", if (charging) "Charging" else "Last reported", Icons.Default.Watch, Modifier.weight(1f))
        MetricTile("Phone battery", if (phone >= 0) "$phone%" else "—", "This phone", Icons.Default.PhoneAndroid, Modifier.weight(1f))
    }
}

/** Observe Android's battery directly; the legacy cached phone-battery flow
 * was not populated by the BLE service. This is a read-only UI observation. */
@Composable
private fun phoneBatteryPercent(): Int {
    val context = LocalContext.current
    var percent by remember { mutableIntStateOf(-1) }
    DisposableEffect(context) {
        val receiver = object : BroadcastReceiver() {
            override fun onReceive(context: Context?, intent: Intent?) {
                val level = intent?.getIntExtra(BatteryManager.EXTRA_LEVEL, -1) ?: -1
                val scale = intent?.getIntExtra(BatteryManager.EXTRA_SCALE, -1) ?: -1
                percent = if (level >= 0 && scale > 0) (level * 100 / scale).coerceIn(0, 100) else -1
            }
        }
        ContextCompat.registerReceiver(context, receiver, IntentFilter(Intent.ACTION_BATTERY_CHANGED), ContextCompat.RECEIVER_NOT_EXPORTED)
        onDispose { context.unregisterReceiver(receiver) }
    }
    return percent
}

@Composable
private fun MetricTile(label: String, value: String, subtitle: String, icon: ImageVector, modifier: Modifier) {
    Surface(modifier, shape = RoundedCornerShape(24.dp), color = BgCard) {
        Column(Modifier.padding(18.dp)) {
            Icon(icon, null, tint = AccentGreen, modifier = Modifier.size(22.dp))
            Spacer(Modifier.height(16.dp))
            Text(value, style = MaterialTheme.typography.headlineMedium, color = TextPrimary)
            Text(label, style = MaterialTheme.typography.titleSmall, color = TextPrimary)
            Spacer(Modifier.height(4.dp))
            Text(subtitle, style = MaterialTheme.typography.bodySmall, color = TextSecondary)
        }
    }
}

@Composable
private fun WatchQuickActions(viewModel: MainViewModel, enabled: Boolean) {
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
        FilledTonalButton(onClick = viewModel::syncAllConfig, enabled = enabled,
            modifier = Modifier.weight(1f).heightIn(min = 52.dp), shape = RoundedCornerShape(18.dp)) {
            Icon(Icons.Default.Sync, null, Modifier.size(20.dp)); Spacer(Modifier.width(8.dp)); Text("Sync now")
        }
        FilledTonalButton(onClick = { BleForegroundService.bleManager?.sendCommand(WatchProtocol.TAG_FIND, "1") }, enabled = enabled,
            modifier = Modifier.weight(1f).heightIn(min = 52.dp), shape = RoundedCornerShape(18.dp)) {
            Icon(Icons.Default.Watch, null, Modifier.size(20.dp)); Spacer(Modifier.width(8.dp)); Text("Find watch")
        }
    }
}

@Composable
private fun WatchDeviceCard(viewModel: MainViewModel, onConnection: () -> Unit) {
    val state by viewModel.connectionState.collectAsState()
    val battery by viewModel.watchBattery.collectAsState()
    val face by viewModel.watchfaceStyle.collectAsState()
    val online = state.startsWith("Connected")
    val largeText = LocalDensity.current.fontScale > 1.3f
    CleanCard {
        Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                Text("PRABHAV'S", style = MaterialTheme.typography.labelMedium, color = TextSecondary, letterSpacing = 1.4.sp)
                Spacer(Modifier.height(6.dp))
                Text("Smartwatch", style = MaterialTheme.typography.headlineMedium, color = TextPrimary)
                Spacer(Modifier.height(16.dp))
                Text(if (online) "Connected" else "Offline", style = MaterialTheme.typography.titleSmall, color = if (online) AccentGreen else TextSecondary)
                Text(if (battery >= 0) "$battery% battery" else "Awaiting battery reading", style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
                Spacer(Modifier.height(6.dp))
                Text("${listOf("Digital", "Minimal", "Classic", "Bold").getOrElse(face) { "Digital" }} watchface", style = MaterialTheme.typography.bodySmall, color = TextSecondary)
            }
            if (!largeText) WatchIllustration()
        }
        Spacer(Modifier.height(16.dp))
        TextButton(onClick = onConnection, contentPadding = PaddingValues(0.dp)) {
            Text("Connection details"); Icon(Icons.Default.ChevronRight, null)
        }
    }
}

@Composable
private fun WatchIllustration() {
    val colors = MaterialTheme.colorScheme
    Canvas(Modifier.size(96.dp, 144.dp).clearAndSetSemantics { }) {
        val w = size.width; val h = size.height
        drawRoundRect(colors.primaryContainer, Offset(w*.27f, 0f), Size(w*.46f, h), CornerRadius(14.dp.toPx()))
        drawRoundRect(colors.onSurfaceVariant, Offset(w*.04f, h*.23f), Size(w*.92f, h*.54f), CornerRadius(19.dp.toPx()))
        drawRoundRect(colors.background, Offset(w*.12f, h*.28f), Size(w*.76f, h*.44f), CornerRadius(12.dp.toPx()))
        drawCircle(colors.primary, 22.dp.toPx(), Offset(w*.5f, h*.5f), style = Stroke(3.dp.toPx()))
        drawLine(colors.primary, Offset(w*.5f, h*.5f), Offset(w*.36f, h*.44f), 3.dp.toPx(), StrokeCap.Round)
        drawLine(colors.primary, Offset(w*.5f, h*.5f), Offset(w*.64f, h*.42f), 3.dp.toPx(), StrokeCap.Round)
    }
}

@Composable
private fun MenuGroup(title: String, entries: List<MenuEntry>, onOpen: (Detail) -> Unit) {
    Column {
        Text(title, style = MaterialTheme.typography.titleSmall, color = TextSecondary,
            modifier = Modifier.padding(start = 4.dp, top = 8.dp, bottom = 12.dp).semantics { heading() })
        Surface(shape = RoundedCornerShape(28.dp), color = BgCard) {
            Column {
                entries.forEachIndexed { index, entry ->
                    Row(Modifier.fillMaxWidth().clickable(role = Role.Button) { onOpen(entry.detail) }
                        .heightIn(min = 88.dp).padding(horizontal = 18.dp, vertical = 16.dp), verticalAlignment = Alignment.CenterVertically) {
                        Box(Modifier.size(40.dp).clip(RoundedCornerShape(14.dp)).background(AccentGreenDim), contentAlignment = Alignment.Center) {
                            Icon(entry.icon, null, tint = MaterialTheme.colorScheme.onPrimaryContainer, modifier = Modifier.size(20.dp))
                        }
                        Spacer(Modifier.width(14.dp))
                        Column(Modifier.weight(1f)) {
                            Text(entry.title, style = MaterialTheme.typography.titleMedium, color = TextPrimary)
                            Spacer(Modifier.height(3.dp))
                            Text(entry.subtitle, style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
                        }
                        Spacer(Modifier.width(8.dp)); Icon(Icons.Default.ChevronRight, null, tint = TextSecondary, modifier = Modifier.size(20.dp))
                    }
                    if (index < entries.lastIndex) HorizontalDivider(color = DividerColor, modifier = Modifier.padding(start = 72.dp, end = 18.dp))
                }
            }
        }
    }
}

@Composable
private fun ScreenTimeoutCard(viewModel: MainViewModel) {
    val timeout by viewModel.screenTimeout.collectAsState()
    val seconds = (timeout / 1000).coerceIn(2, 60)
    CleanCard {
        SectionTitle("Screen timeout", Icons.Default.Timer)
        Text("$seconds seconds", style = MaterialTheme.typography.headlineSmall, color = TextPrimary)
        Text("Time before the bright screen dims.", style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        Slider(value = seconds.toFloat(), onValueChange = { viewModel.setScreenTimeoutSec(it.toInt()) },
            valueRange = 2f..60f, steps = 57, modifier = Modifier.fillMaxWidth().semantics { contentDescription = "Screen timeout in seconds" })
    }
}

@Composable
private fun AppAppearanceCard(viewModel: MainViewModel) {
    val mode by viewModel.appTheme.collectAsState()
    val dynamic by viewModel.dynamicColors.collectAsState()
    val accent by viewModel.appAccent.collectAsState()
    CleanCard {
        SectionTitle("Choose your theme", Icons.Default.Palette)
        Text("A clear view, day or night.", color = TextSecondary, style = MaterialTheme.typography.bodyMedium)
        Spacer(Modifier.height(16.dp))
        listOf("Follow system", "Light", "Dark").forEachIndexed { index, label ->
            Row(Modifier.fillMaxWidth().selectable(mode == index, role = Role.RadioButton) { viewModel.setAppTheme(index) }
                .heightIn(min = 60.dp), verticalAlignment = Alignment.CenterVertically) {
                RadioButton(selected = mode == index, onClick = null)
                Spacer(Modifier.width(12.dp)); Text(label, style = MaterialTheme.typography.bodyLarge, color = TextPrimary)
            }
        }
        HorizontalDivider(color = DividerColor, modifier = Modifier.padding(vertical = 16.dp))
        Text("Accent color", style = MaterialTheme.typography.titleMedium)
        Text(if (dynamic) "Choose a color to replace wallpaper colors." else "Make the highlights feel like you.",
            style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        Spacer(Modifier.height(12.dp))
        AppAccent.values().forEachIndexed { index, option ->
            Row(Modifier.fillMaxWidth().selectable(!dynamic && accent == index, role = Role.RadioButton) { viewModel.setAppAccent(index) }
                .heightIn(min = 56.dp), verticalAlignment = Alignment.CenterVertically) {
                Box(Modifier.size(28.dp).clip(CircleShape).background(option.light))
                Spacer(Modifier.width(16.dp))
                Text(option.title, modifier = Modifier.weight(1f), style = MaterialTheme.typography.bodyLarge)
                RadioButton(selected = !dynamic && accent == index, onClick = null)
            }
        }
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            HorizontalDivider(color = DividerColor, modifier = Modifier.padding(vertical = 16.dp))
            Row(Modifier.fillMaxWidth(), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Text("Wallpaper colors", style = MaterialTheme.typography.titleMedium, color = TextPrimary)
                    Text("Use your phone's personal palette.", style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
                }
                Switch(checked = dynamic, onCheckedChange = viewModel::setDynamicColors,
                    modifier = Modifier.semantics { contentDescription = "Use wallpaper colors" })
            }
        }
    }
}

@Composable
private fun PermissionSummary(onNotifications: () -> Unit, onAppInfo: () -> Unit) {
    val context = LocalContext.current
    CleanCard {
        SectionTitle("Permissions", Icons.Default.VerifiedUser)
        PermissionRow("Notification access", NotificationService.isEnabled(context), "Enable", onNotifications,
            "Forward app notifications and watch media controls.")
        Spacer(Modifier.height(16.dp))
        val calls = ContextCompat.checkSelfPermission(context, Manifest.permission.READ_PHONE_STATE) == PackageManager.PERMISSION_GRANTED
        val contacts = ContextCompat.checkSelfPermission(context, Manifest.permission.READ_CONTACTS) == PackageManager.PERMISSION_GRANTED
        PermissionRow("Calls & contact names", calls && contacts, "Manage", onAppInfo,
            "Caller names and answered-call detection.")
        Spacer(Modifier.height(16.dp))
        OutlinedButton(onClick = onAppInfo, modifier = Modifier.fillMaxWidth()) { Text("Open app permissions") }
    }
}

@Preview(name = "Daily movement · light", widthDp = 375, showBackground = true)
@Composable
private fun MovementLightPreview() = SmartWatchTheme(darkTheme = false) {
    DailyMovementCard(4200, 8000) {}
}

@Preview(name = "Daily movement · dark · large text", widthDp = 375, fontScale = 2f, showBackground = true)
@Composable
private fun MovementDarkLargePreview() = SmartWatchTheme(darkTheme = true) {
    DailyMovementCard(4200, 8000) {}
}

package com.smartwatch.companion

import android.Manifest
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.*
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.semantics.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.compose.ui.platform.LocalLifecycleOwner
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import java.time.LocalDate
import java.time.format.TextStyle
import java.util.Locale
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

// =============================================================================
// Activity & battery history, the watch's phone-powered features, and firmware
// updates over Bluetooth.
// =============================================================================

private const val BATTERY_WINDOW_MS = 48 * 60 * 60_000L

@Composable
fun HistoryCard(viewModel: MainViewModel) {
    val stepHistory by viewModel.stepHistory.collectAsState()
    val batteryHistory by viewModel.batteryHistory.collectAsState()
    val stepGoal by viewModel.stepGoal.collectAsState()
    val watchSteps by viewModel.watchSteps.collectAsState()
    val watchStepsDay by viewModel.watchStepsDay.collectAsState()
    val watchBattery by viewModel.watchBattery.collectAsState()
    val connection by viewModel.connectionState.collectAsState()
    val today = todayDate()
    val byDay = stepHistory.toMap()
    val days = (6 downTo 0).map { today.minusDays(it.toLong()) }
    val steps = days.map { d ->
        if (d.toString() == watchStepsDay && watchSteps >= 0) watchSteps else byDay[d.toString()] ?: 0
    }
    val avg = steps.filter { it > 0 }.let { if (it.isEmpty()) 0 else it.sum() / it.size }
    val hasReadings = days.any { it.toString() in byDay || (it.toString() == watchStepsDay && watchSteps >= 0) }
    Column(verticalArrangement = Arrangement.spacedBy(16.dp)) {
        CleanCard {
            SectionTitle("Your week in steps", Icons.Default.BarChart)
            Text(if (hasReadings) String.format(Locale.getDefault(), "%,d", steps.sum()) else "—", style = MaterialTheme.typography.displayMedium,
                color = TextPrimary)
            Text(if (hasReadings) "steps recorded over the last 7 days" else "No activity synced yet",
                style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
            Spacer(Modifier.height(24.dp))
            if (hasReadings) StepBars(steps, stepGoal)
            else Text("Connect your watch to start building your activity history.",
                style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
            Spacer(Modifier.height(8.dp))
            Row(Modifier.fillMaxWidth()) {
                days.forEach { day ->
                    Text(if (day == today) "Today" else day.dayOfWeek.getDisplayName(TextStyle.SHORT, Locale.getDefault()),
                        modifier = Modifier.weight(1f), textAlign = TextAlign.Center, fontSize = 12.sp,
                        color = if (day == today) AccentGreen else TextSecondary)
                }
            }
            HorizontalDivider(color = DividerColor, modifier = Modifier.padding(vertical = 20.dp))
            Text("Daily goal  " + String.format(Locale.getDefault(), "%,d", stepGoal),
                style = MaterialTheme.typography.titleSmall, color = TextPrimary)
            Text(if (hasReadings) "Active-day average  " + String.format(Locale.getDefault(), "%,d", avg) else "Waiting for your first reading",
                style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        }
        CleanCard {
            SectionTitle("Watch battery", Icons.Default.BatteryStd)
            Text(if (watchBattery >= 0) "$watchBattery%" else "—",
                style = MaterialTheme.typography.headlineLarge, color = TextPrimary)
            Text("Last reported · 48-hour history", style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
            val now = System.currentTimeMillis()
            val points = batteryHistory.filter { it.first in (now - BATTERY_WINDOW_MS)..now }.toMutableList()
            if (watchBattery in 0..100 && connection.startsWith("Connected")) points += now to watchBattery
            Spacer(Modifier.height(20.dp))
            if (points.size < 2) {
                Text("Your battery history will appear as the watch reports new readings.",
                    style = MaterialTheme.typography.bodyMedium, color = TextSecondary,
                    modifier = Modifier.padding(vertical = 12.dp))
            } else {
                BatteryLine(points.sortedBy { it.first }, now)
                Spacer(Modifier.height(8.dp))
                Row(Modifier.fillMaxWidth()) {
                    Text("48 hours ago", fontSize = 12.sp, color = TextSecondary, modifier = Modifier.weight(1f))
                    Text("Latest", fontSize = 12.sp, color = TextSecondary)
                }
            }
        }
    }
}

@Composable
private fun StepBars(steps: List<Int>, goal: Int) {
    val colors = MaterialTheme.colorScheme
    val top = maxOf(steps.maxOrNull() ?: 0, goal, 1).toFloat() * 1.1f
    val description = "Steps over the last seven days: " + steps.joinToString(", ") + ". Daily goal $goal."
    Canvas(Modifier.fillMaxWidth().height(148.dp).semantics { contentDescription = description }) {
        val slot = size.width / steps.size
        val barWidth = slot * .5f
        val baseline = size.height - 2.dp.toPx()
        val targetY = baseline * (1 - goal / top)
        drawLine(colors.outline, Offset(0f, targetY), Offset(size.width, targetY), 1.dp.toPx(),
            pathEffect = PathEffect.dashPathEffect(floatArrayOf(4.dp.toPx(), 4.dp.toPx())))
        steps.forEachIndexed { index, count ->
            val x = index * slot + (slot - barWidth) / 2
            drawRoundRect(colors.surfaceVariant, Offset(x, 0f), Size(barWidth, baseline), androidx.compose.ui.geometry.CornerRadius(8.dp.toPx()))
            val height = baseline * (count / top)
            if (height > 0) drawRoundRect(if (index == steps.lastIndex) colors.primary else colors.secondary,
                Offset(x, baseline - height), Size(barWidth, height), androidx.compose.ui.geometry.CornerRadius(8.dp.toPx()))
        }
    }
}

@Composable
private fun BatteryLine(points: List<Pair<Long, Int>>, now: Long) {
    val colors = MaterialTheme.colorScheme
    val description = "Watch battery over 48 hours. Latest recorded level ${points.last().second} percent."
    Canvas(Modifier.fillMaxWidth().height(128.dp).semantics { contentDescription = description }) {
        val start = now - BATTERY_WINDOW_MS
        fun x(time: Long) = size.width * ((time - start).coerceIn(0L, BATTERY_WINDOW_MS).toFloat() / BATTERY_WINDOW_MS)
        fun y(percent: Int) = size.height * (1 - percent.coerceIn(0, 100) / 100f)
        for (level in listOf(25, 50, 75)) drawLine(colors.outlineVariant, Offset(0f, y(level)), Offset(size.width, y(level)), 1.dp.toPx())
        val line = Path()
        points.forEachIndexed { index, (time, percent) ->
            if (index == 0) line.moveTo(x(time), y(percent))
            else { line.lineTo(x(time), y(points[index - 1].second)); line.lineTo(x(time), y(percent)) }
        }
        drawPath(line, colors.secondary, style = Stroke(3.dp.toPx()))
        val last = points.last()
        drawCircle(colors.secondary, 4.dp.toPx(), Offset(x(last.first), y(last.second)))
    }
}

@Composable
fun WatchFeaturesCard(viewModel: MainViewModel) {
    val connection by viewModel.connectionState.collectAsState()
    val context = LocalContext.current
    var hasCalendar by remember { mutableStateOf(CalendarSync.hasPermission(context)) }
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    DisposableEffect(lifecycle, context) {
        val observer = LifecycleEventObserver { _, event ->
            if (event == Lifecycle.Event.ON_RESUME) {
                val granted = CalendarSync.hasPermission(context)
                if (granted && !hasCalendar) BleForegroundService.instance?.syncAgenda()
                hasCalendar = granted
            }
        }
        lifecycle.addObserver(observer)
        onDispose { lifecycle.removeObserver(observer) }
    }
    val calendarLauncher = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        hasCalendar = granted
        if (granted) BleForegroundService.instance?.syncAgenda()
    }

    val settings = remember(context) { SettingsManager(context) }
    val selected by settings.calendarIdsFlow.collectAsState(initial = null)
    val scope = rememberCoroutineScope()
    var chooseCalendars by remember { mutableStateOf(false) }
    var calendars by remember { mutableStateOf(emptyList<CalendarSync.CalendarInfo>()) }
    var calendarError by remember { mutableStateOf(false) }
    LaunchedEffect(hasCalendar, chooseCalendars) {
        if (hasCalendar) {
            val result = withContext(Dispatchers.IO) { runCatching { CalendarSync.calendars(context) } }
            calendars = result.getOrDefault(emptyList()); calendarError = result.isFailure
        }
    }
    CleanCard {
        SectionTitle("On Your Watch", Icons.Default.Watch)
        if (connection == "Connected" && BleForegroundService.bleManager?.supportsAgenda == false) {
            Text("Update watch firmware for full-day browsing. This firmware shows up to three upcoming events.", color = TextSecondary)
        }
        PermissionRow(
            title = "Agenda",
            subtitle = "Today and tomorrow, with full-day browsing on the watch",
            granted = hasCalendar,
            actionLabel = "Allow",
            onAction = { calendarLauncher.launch(Manifest.permission.READ_CALENDAR) }
        )
        if (hasCalendar) {
            Row {
                TextButton(onClick = { chooseCalendars = !chooseCalendars }) { Text("Choose calendars") }
                TextButton(onClick = { BleForegroundService.instance?.syncAgenda() }) { Text("Refresh") }
            }
            if (chooseCalendars) {
                if (calendarError) Text("Could not load calendars. Check calendar access.", color = TextSecondary)
                else if (calendars.isEmpty()) Text("No visible calendars on this phone.", color = TextSecondary)
                calendars.forEach { calendar ->
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Checkbox(checked = selected?.contains(calendar.id) ?: true, onCheckedChange = { checked ->
                            val next = (selected ?: calendars.map { it.id }.toSet()).toMutableSet()
                            if (checked) next.add(calendar.id) else next.remove(calendar.id)
                            scope.launch { settings.setCalendarIds(next) }
                        })
                        Column {
                            Text(calendar.name, color = TextPrimary)
                            Text(calendar.account, style = MaterialTheme.typography.bodySmall, color = TextSecondary)
                        }
                    }
                }
            }
        }
        Spacer(Modifier.height(10.dp))
        listOf(
            "Directions" to "Start navigation in Google Maps: the next turn shows on the watch face.",
            "Calls" to "Incoming calls show the caller. Hold the bottom button to decline.",
            "Gestures" to "Flick your wrist out and back to dismiss, or skip a song on the Music page.",
            "Timer & stopwatch" to "Pages on the watch. Hold the top button to start, the bottom one to reset.",
            "Home" to "Double-press the top button to jump back to the watch face."
        ).forEach { (title, body) ->
            Text(title, fontWeight = FontWeight.Medium, fontSize = 13.sp, color = TextPrimary)
            Text(body, style = MaterialTheme.typography.bodySmall, color = TextSecondary)
            Spacer(Modifier.height(6.dp))
        }
    }
}

@Composable
fun FirmwareCard(viewModel: MainViewModel) {
    val context = LocalContext.current
    val ota by viewModel.otaState.collectAsState()
    var pending by remember { mutableStateOf<ByteArray?>(null) }
    var pendingStamp by remember { mutableStateOf<String?>(null) }
    var error by remember { mutableStateOf<String?>(null) }
    var reading by remember { mutableStateOf(false) }
    val fileScope = rememberCoroutineScope()

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        fileScope.launch {
            reading = true
            pending = null
            error = null
            try {
                val bytes = withContext(Dispatchers.IO) {
                    context.contentResolver.openInputStream(uri)?.use { WatchOta.readImage(it) }
                        ?: throw IllegalArgumentException("Couldn't read that file")
                }
                val problem = WatchOta.check(bytes)
                if (problem != null) error = problem
                else { pending = bytes; pendingStamp = WatchOta.buildStamp(bytes) }
            } catch (e: kotlinx.coroutines.CancellationException) { throw e }
            catch (e: Exception) { error = e.message ?: "Couldn't read that file" }
            finally { reading = false }
        }
    }
    val running = reading || ota is OtaState.Running || ota is OtaState.Verifying || ota is OtaState.Rebooting

    CleanCard {
        SectionTitle("Watch Firmware", Icons.Default.SystemUpdate)
        Text(
            "Install a new firmware.bin over Bluetooth — no cable. Build it on the PC " +
                "(.pio/build/xiao/firmware.bin), copy it to this phone and pick it here. " +
                "Keep the phone near the watch for about a minute.",
            style = MaterialTheme.typography.bodySmall,
            color = TextSecondary
        )
        Spacer(Modifier.height(10.dp))
        when (val s = ota) {
            is OtaState.Running -> {
                val f = if (s.total > 0) s.sent.toFloat() / s.total else 0f
                LinearProgressIndicator(progress = { f }, modifier = Modifier.fillMaxWidth(), color = AccentGreen)
                Spacer(Modifier.height(4.dp))
                Text("Sending… ${(f * 100).toInt()}%", fontSize = 12.sp, color = TextSecondary)
            }
            OtaState.Verifying -> {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth(), color = AccentGreen)
                Spacer(Modifier.height(4.dp))
                Text("The watch is checking it…", fontSize = 12.sp, color = TextSecondary)
            }
            OtaState.Rebooting -> {
                LinearProgressIndicator(modifier = Modifier.fillMaxWidth(), color = AccentGreen)
                Text("Waiting for the new firmware to restart and pass its checks…", fontSize = 12.sp, color = TextSecondary)
            }
            OtaState.Done -> Text("Updated — new firmware restarted and verified.", fontSize = 13.sp, color = AccentGreen)
            is OtaState.Failed -> Text(s.reason, fontSize = 13.sp, color = StatusError)
            OtaState.Idle -> {}
        }
        if (reading) Text("Reading firmware…", fontSize = 12.sp, color = TextSecondary)
        error?.let {
            Spacer(Modifier.height(4.dp))
            Text(it, fontSize = 13.sp, color = StatusError)
        }
        Spacer(Modifier.height(10.dp))
        OutlinedButton(
            onClick = { picker.launch(arrayOf("application/octet-stream", "*/*")) },
            enabled = !running,
            modifier = Modifier.fillMaxWidth(),
            shape = RoundedCornerShape(12.dp),
            border = BorderStroke(1.dp, CardBorder)
        ) {
            Icon(Icons.Default.FileOpen, contentDescription = null, modifier = Modifier.size(16.dp), tint = AccentGreen)
            Spacer(Modifier.width(6.dp))
            Text("Choose firmware.bin", color = TextSecondary)
        }
    }

    pending?.let { image ->
        AlertDialog(
            onDismissRequest = { pending = null },
            title = { Text("Update the watch?") },
            text = {
                Text(
                    (pendingStamp?.let { "Firmware built $it, " } ?: "") +
                        "${image.size / 1024} KB. The watch restarts into it when it's done."
                )
            },
            confirmButton = {
                TextButton(onClick = {
                    error = viewModel.startOta(image)
                    pending = null
                }) { Text("Update", color = AccentGreen) }
            },
            dismissButton = { TextButton(onClick = { pending = null }) { Text("Cancel") } }
        )
    }
}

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
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import java.time.LocalDate
import java.time.format.TextStyle
import java.util.Locale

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

    // The last 7 days, today last. Today's live count wins over the stored one.
    val today = LocalDate.now()
    val byDay = stepHistory.toMap()
    val days = (6 downTo 0).map { today.minusDays(it.toLong()) }
    val steps = days.map { d ->
        val key = d.toString()
        if (key == watchStepsDay && watchSteps >= 0) watchSteps else byDay[key] ?: 0
    }
    val avg = steps.filter { it > 0 }.let { if (it.isEmpty()) 0 else it.sum() / it.size }

    CleanCard {
        SectionTitle("Activity & Battery", Icons.Default.BarChart)
        Text(
            "Today ${String.format(Locale.US, "%,d", steps.last())} steps · 7-day average ${String.format(Locale.US, "%,d", avg)}",
            style = MaterialTheme.typography.bodySmall,
            color = TextSecondary
        )
        Spacer(Modifier.height(10.dp))
        StepBars(steps, stepGoal)
        Row(Modifier.fillMaxWidth()) {
            days.forEach { d ->
                Text(
                    d.dayOfWeek.getDisplayName(TextStyle.NARROW, Locale.getDefault()),
                    modifier = Modifier.weight(1f),
                    textAlign = TextAlign.Center,
                    fontSize = 11.sp,
                    color = if (d == today) AccentGreen else TextTertiary
                )
            }
        }

        Spacer(Modifier.height(16.dp))
        val now = System.currentTimeMillis()
        val points = batteryHistory.filter { now - it.first <= BATTERY_WINDOW_MS }.toMutableList()
        if (watchBattery in 0..100) points += now to watchBattery  // the line runs up to now
        Text(
            if (watchBattery in 0..100) "Watch battery $watchBattery% · last 48 h" else "Watch battery · last 48 h",
            style = MaterialTheme.typography.bodySmall,
            color = TextSecondary
        )
        Spacer(Modifier.height(8.dp))
        if (points.size < 2) {
            Text(
                "Collecting readings — the watch reports whenever its percentage changes.",
                style = MaterialTheme.typography.bodySmall,
                color = TextTertiary
            )
        } else {
            BatteryLine(points, now)
            Row(Modifier.fillMaxWidth()) {
                Text("48 h ago", fontSize = 11.sp, color = TextTertiary, modifier = Modifier.weight(1f))
                Text("now", fontSize = 11.sp, color = TextTertiary)
            }
        }
    }
}

@Composable
private fun StepBars(steps: List<Int>, goal: Int) {
    val top = maxOf(steps.maxOrNull() ?: 0, goal, 1).toFloat() * 1.1f
    Canvas(
        Modifier
            .fillMaxWidth()
            .height(110.dp)
    ) {
        val slot = size.width / steps.size
        val barW = slot * 0.55f
        steps.forEachIndexed { i, s ->
            val h = size.height * (s / top)
            val color = if (i == steps.lastIndex) AccentGreen else AccentGreen.copy(alpha = 0.45f)
            drawRoundRect(
                color = color,
                topLeft = Offset(i * slot + (slot - barW) / 2, size.height - h),
                size = Size(barW, h),
                cornerRadius = androidx.compose.ui.geometry.CornerRadius(4f, 4f)
            )
        }
        val gy = size.height * (1 - goal / top)
        drawLine(
            color = TextTertiary,
            start = Offset(0f, gy),
            end = Offset(size.width, gy),
            strokeWidth = 2f,
            pathEffect = PathEffect.dashPathEffect(floatArrayOf(10f, 8f))
        )
    }
}

@Composable
private fun BatteryLine(points: List<Pair<Long, Int>>, now: Long) {
    Canvas(
        Modifier
            .fillMaxWidth()
            .height(90.dp)
    ) {
        val start = now - BATTERY_WINDOW_MS
        fun x(t: Long) = size.width * ((t - start).coerceAtLeast(0L).toFloat() / BATTERY_WINDOW_MS)
        fun y(p: Int) = size.height * (1 - p / 100f)
        for (g in listOf(25, 50, 75)) {
            drawLine(DividerColor, Offset(0f, y(g)), Offset(size.width, y(g)), strokeWidth = 1f)
        }
        // A step line: the percentage holds until the next reading.
        val line = Path()
        points.forEachIndexed { i, (t, p) ->
            if (i == 0) line.moveTo(x(t), y(p))
            else {
                line.lineTo(x(t), y(points[i - 1].second))
                line.lineTo(x(t), y(p))
            }
        }
        val fill = Path().apply {
            addPath(line)
            lineTo(x(points.last().first), size.height)
            lineTo(x(points.first().first), size.height)
            close()
        }
        drawPath(fill, AccentBlue.copy(alpha = 0.15f))
        drawPath(line, AccentBlue, style = Stroke(width = 3f))
    }
}

@Composable
fun WatchFeaturesCard() {
    val context = LocalContext.current
    var hasCalendar by remember { mutableStateOf(CalendarSync.hasPermission(context)) }
    val calendarLauncher = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        hasCalendar = granted
        if (granted) BleForegroundService.instance?.syncAgenda()
    }

    CleanCard {
        SectionTitle("On Your Watch", Icons.Default.Watch)
        PermissionRow(
            title = "Agenda",
            subtitle = "Your next events, on the watch's Agenda page",
            granted = hasCalendar,
            actionLabel = "Allow",
            onAction = { calendarLauncher.launch(Manifest.permission.READ_CALENDAR) }
        )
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

    val picker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri == null) return@rememberLauncherForActivityResult
        val bytes = try {
            context.contentResolver.openInputStream(uri)?.use { it.readBytes() }
        } catch (e: Exception) {
            null
        }
        val problem = if (bytes == null) "Couldn't read that file" else WatchOta.check(bytes)
        if (problem != null) {
            error = problem
        } else {
            error = null
            pending = bytes
            pendingStamp = bytes?.let { WatchOta.buildStamp(it) }
        }
    }
    val running = ota is OtaState.Running || ota is OtaState.Verifying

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
            OtaState.Done -> Text("Updated — the watch is restarting.", fontSize = 13.sp, color = AccentGreen)
            is OtaState.Failed -> Text(s.reason, fontSize = 13.sp, color = StatusError)
            OtaState.Idle -> {}
        }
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

package com.smartwatch.companion

import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.FavoriteBorder
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.launch

@Composable
fun HealthSyncCard() {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()
    val status by HealthStepSync.status.collectAsState()
    var enabled by remember { mutableStateOf(HealthStepSync.enabled(context)) }
    var busy by remember { mutableStateOf(false) }
    var permissionMessage by remember { mutableStateOf("") }
    fun sync() { scope.launch { busy = true; try { HealthStepSync.sync(context, force = true) } finally { busy = false } } }
    val permission = rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
        if (granted) {
            HealthStepSync.setEnabled(context, true); enabled = true; permissionMessage = ""; sync()
        } else permissionMessage = "Permission wasn't granted. Your steps remain in this app; you can connect later."
    }
    CleanCard {
        SectionTitle("Share your steps", Icons.Default.FavoriteBorder)
        Text("Your watch → Health Connect → Google Fit and compatible apps.", color = TextSecondary)
        Spacer(Modifier.height(16.dp))
        Text("Shares only watch steps, with your permission. Other apps need their own permission to read them. Today's total updates automatically when your watch reports steps.", style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        Spacer(Modifier.height(16.dp))
        if (Build.VERSION.SDK_INT < 34) {
            Text("This integration requires Android 14 or newer. Your watch and local activity history continue to work.", color = TextSecondary)
        } else {
            Text(if (enabled) "Step sharing enabled" else "Step sharing is off", style = MaterialTheme.typography.titleMedium)
            if (status.isNotBlank()) Text(status, style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
            else HealthStepSync.lastSync(context)?.let { Text("Last shared: $it", color = TextSecondary) }
            if (permissionMessage.isNotBlank()) Text(permissionMessage, color = TextSecondary)
            Spacer(Modifier.height(12.dp))
            Button(onClick = { if (HealthStepSync.permitted(context)) {
                HealthStepSync.setEnabled(context, true); enabled = true; sync()
            } else permission.launch(HealthStepSync.PERMISSION) }, enabled = !busy, modifier = Modifier.fillMaxWidth()) {
                Text(if (enabled && HealthStepSync.permitted(context)) "Sync now" else "Connect Health Connect")
            }
            if (enabled) TextButton(onClick = { HealthStepSync.setEnabled(context, false); enabled = false }, enabled = !busy) { Text("Pause sharing") }
            OutlinedButton(onClick = { runCatching { context.startActivity(Intent("android.health.connect.action.HEALTH_HOME_SETTINGS")) }
                .onFailure { permissionMessage = "Open Health Connect from your phone's Settings to manage app permissions." } }, modifier = Modifier.fillMaxWidth()) { Text("Manage Health Connect") }
        }
        HorizontalDivider(modifier = Modifier.padding(vertical = 16.dp))
        Text("Connect Google Fit", style = MaterialTheme.typography.titleMedium)
        Text("In Google Fit: Profile → Settings → Sync Fit with Health Connect. Allow Fit to read steps. For other apps, enable their Health Connect integration. Set your preferred step source in Health Connect if your phone also tracks steps.", style = MaterialTheme.typography.bodyMedium, color = TextSecondary)
        Spacer(Modifier.height(12.dp))
        Text("Only today's available total is shared; older daily totals have no precise timestamps. Repeated syncs update the same daily record. A watch counter reset will not lower steps already shared today.", style = MaterialTheme.typography.bodySmall, color = TextSecondary)
        TextButton(onClick = { context.startActivity(Intent(context, HealthPrivacyActivity::class.java)) }) { Text("How your step data is used") }
    }
}

class HealthPrivacyActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent { SmartWatchTheme { Surface(Modifier.fillMaxSize()) {
            Column(Modifier.statusBarsPadding().navigationBarsPadding().verticalScroll(rememberScrollState()).padding(24.dp)) {
                Text("Your step data", style = MaterialTheme.typography.headlineMedium)
                Spacer(Modifier.height(24.dp))
                Text("When you enable sharing, Smartwatch Companion writes your watch's current daily step total and watch source to Health Connect on this phone. It does not read health data from other apps or send health records to our servers. Apps such as Google Fit can read shared steps only when you separately grant them access. Their own data policies apply.")
                Spacer(Modifier.height(16.dp))
                Text("Pause sharing in this app to stop future exports. Existing shared records remain until you remove them in Health Connect. You can revoke step access and delete this app's step records in Health Connect settings. Local watch history is kept by this app independently.")
                Spacer(Modifier.height(16.dp))
                Button(onClick = { finish() }) { Text("Done") }
            }
        } } }
    }
}

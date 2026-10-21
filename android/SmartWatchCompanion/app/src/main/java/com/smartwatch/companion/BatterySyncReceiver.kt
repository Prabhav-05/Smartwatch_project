package com.smartwatch.companion

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.os.BatteryManager
import android.util.Log

/** Sends the phone's battery level + charging state to the watch when either changes. */
class BatterySyncReceiver : BroadcastReceiver() {
    private var lastLevel = -1
    private var lastCharging: Boolean? = null

    override fun onReceive(context: Context?, intent: Intent?) {
        if (intent?.action != Intent.ACTION_BATTERY_CHANGED) return
        val level = intent.getIntExtra(BatteryManager.EXTRA_LEVEL, -1)
        val scale = intent.getIntExtra(BatteryManager.EXTRA_SCALE, -1)
        if (level < 0 || scale <= 0) return
        val pct = (level * 100) / scale
        val status = intent.getIntExtra(BatteryManager.EXTRA_STATUS, -1)
        val charging = status == BatteryManager.BATTERY_STATUS_CHARGING ||
            status == BatteryManager.BATTERY_STATUS_FULL
        if (pct !in 0..100 || (pct == lastLevel && charging == lastCharging)) return
        lastLevel = pct
        lastCharging = charging
        Log.d("BatterySync", "Phone battery $pct%${if (charging) " (charging)" else ""}")
        BleForegroundService.bleManager?.sendRaw(WatchProtocol.phoneBattery(pct, charging))
    }
}

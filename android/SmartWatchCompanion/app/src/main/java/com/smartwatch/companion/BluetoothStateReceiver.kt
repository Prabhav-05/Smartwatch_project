package com.smartwatch.companion

import android.bluetooth.BluetoothAdapter
import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import android.util.Log

class BluetoothStateReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent) {
        if (intent.action != BluetoothAdapter.ACTION_STATE_CHANGED) return
        val state = intent.getIntExtra(BluetoothAdapter.EXTRA_STATE, BluetoothAdapter.ERROR)
        Log.d("BtStateReceiver", "Bluetooth state: $state")
        when (state) {
            BluetoothAdapter.STATE_ON -> {
                Log.d("BtStateReceiver", "Bluetooth ON — triggering rescan")
                val mgr = BleForegroundService.bleManager
                if (mgr != null) {
                    mgr.onBluetoothEnabled()
                } else {
                    try {
                        val svcIntent = Intent(context, BleForegroundService::class.java)
                        if (android.os.Build.VERSION.SDK_INT >= android.os.Build.VERSION_CODES.O) {
                            context.startForegroundService(svcIntent)
                        } else {
                            context.startService(svcIntent)
                        }
                    } catch (e: Exception) {
                        Log.e("BtStateReceiver", "Failed to start service", e)
                    }
                }
            }
            BluetoothAdapter.STATE_TURNING_OFF, BluetoothAdapter.STATE_OFF -> {
                BleForegroundService.connectionStateCallback?.invoke("Bluetooth Off")
            }
        }
    }
}

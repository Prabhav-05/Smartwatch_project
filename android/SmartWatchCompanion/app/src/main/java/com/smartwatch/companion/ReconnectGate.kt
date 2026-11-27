package com.smartwatch.companion

/** A scan may upgrade a waiting background client exactly once, never replace link setup. */
internal class ReconnectGate {
    private enum class Attempt { NONE, BACKGROUND, DIRECT, CONNECTED }
    private var attempt = Attempt.NONE
    private var nextScan = 0L
    private var scan: Long? = null

    @Synchronized fun beginAttempt(background: Boolean) {
        attempt = if (background) Attempt.BACKGROUND else Attempt.DIRECT
    }
    @Synchronized fun connected() { attempt = Attempt.CONNECTED }
    @Synchronized fun closed() { attempt = Attempt.NONE }
    @Synchronized fun beginScan(): Long? {
        if (scan != null || attempt == Attempt.DIRECT || attempt == Attempt.CONNECTED) return null
        return (++nextScan).also { scan = it }
    }
    @Synchronized fun isScanning(): Boolean = scan != null
    @Synchronized fun isCurrentScan(token: Long): Boolean = scan == token
    @Synchronized fun stopScan() { scan = null }
    @Synchronized fun failScan(token: Long): Boolean {
        if (scan != token) return false
        scan = null
        return true
    }
    @Synchronized fun claimScan(token: Long): Boolean {
        if (scan != token || attempt == Attempt.DIRECT || attempt == Attempt.CONNECTED) return false
        scan = null
        attempt = Attempt.DIRECT
        return true
    }
}

package com.smartwatch.companion

/** Caller display and phone-number normalization; call identity lives in CallSessionPolicy. */
internal object CallAlertPolicy {
    // Only actual numbers are sent to PhoneLookup, never a caller-ID business/name.
    fun phoneNumber(value: String?): String? {
        val text = value?.trim()?.removePrefix("tel:") ?: return null
        if (text.any { !it.isDigit() && it !in "+()- ." }) return null
        return text.takeIf { it.count(Char::isDigit) >= 5 }
    }

    fun displayName(saved: String?, notification: String): String =
        saved?.takeIf { it.isNotBlank() } ?: notification
}

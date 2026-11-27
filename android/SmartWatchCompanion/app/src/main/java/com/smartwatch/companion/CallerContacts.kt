package com.smartwatch.companion

import android.Manifest
import android.app.Notification
import android.app.Person
import android.content.Context
import android.content.pm.PackageManager
import android.net.Uri
import android.os.Build
import android.provider.ContactsContract
import androidx.core.content.ContextCompat

internal object CallerContacts {
    @Suppress("DEPRECATION")
    fun person(notification: Notification): Person? =
        if (Build.VERSION.SDK_INT >= 33) notification.extras.getParcelable(Notification.EXTRA_CALL_PERSON, Person::class.java)
        else notification.extras.getParcelable(Notification.EXTRA_CALL_PERSON)

    /** Run on IO. Resolve the saved address-book name before caller-ID metadata. */
    fun savedName(context: Context, notification: Notification): String? {
        if (ContextCompat.checkSelfPermission(context, Manifest.permission.READ_CONTACTS) != PackageManager.PERMISSION_GRANTED) return null
        val extras = notification.extras
        val uris = mutableListOf<String>()
        person(notification)?.uri?.let(uris::add)
        @Suppress("DEPRECATION")
        val people = if (Build.VERSION.SDK_INT >= 33) extras.getParcelableArrayList(Notification.EXTRA_PEOPLE_LIST, Person::class.java)
                     else extras.getParcelableArrayList<Person>(Notification.EXTRA_PEOPLE_LIST)
        people?.mapNotNullTo(uris) { it.uri }
        @Suppress("DEPRECATION")
        extras.getStringArray(Notification.EXTRA_PEOPLE)?.let { uris.addAll(it) }
        for (text in uris) {
            val uri = runCatching { Uri.parse(text) }.getOrNull() ?: continue
            if (uri.scheme == "content" && uri.authority == ContactsContract.AUTHORITY) {
                lookup(context, uri)?.let { return it }
            }
        }
        val candidates = uris.mapNotNull { text ->
            val uri = Uri.parse(text)
            if (uri.scheme == "tel") uri.schemeSpecificPart else null
        } + listOf(Notification.EXTRA_TITLE, Notification.EXTRA_TEXT, Notification.EXTRA_BIG_TEXT, Notification.EXTRA_SUB_TEXT)
            .mapNotNull { extras.getCharSequence(it)?.toString() }
        for (value in candidates) {
            val number = CallAlertPolicy.phoneNumber(value) ?: continue
            val uri = Uri.withAppendedPath(ContactsContract.PhoneLookup.CONTENT_FILTER_URI, Uri.encode(number))
            lookup(context, uri)?.let { return it }
        }
        return null // hidden numbers and apps omitting a contact URI cannot be resolved safely
    }

    private fun lookup(context: Context, uri: Uri): String? = runCatching {
        context.contentResolver.query(uri, arrayOf(ContactsContract.Contacts.DISPLAY_NAME), null, null, null)?.use { cursor ->
            if (cursor.moveToFirst()) cursor.getString(0)?.takeIf(String::isNotBlank) else null
        }
    }.getOrNull()
}

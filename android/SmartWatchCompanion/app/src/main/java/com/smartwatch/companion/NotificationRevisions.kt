package com.smartwatch.companion

import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicLong

/** A removed or superseded source can never authorize an old queued/held notification. */
internal class NotificationRevisions {
    private data class Revision(val serial: Long, val content: String?)
    private val serial = AtomicLong()
    private val current = ConcurrentHashMap<String, Revision>()
    fun posted(key: String, content: String? = null): Long = current.compute(key) { _, old ->
        if (content != null && old?.content == content) old else Revision(serial.incrementAndGet(), content)
    }!!.serial
    fun removed(key: String) { current.remove(key) }
    fun isCurrent(key: String, revision: Long): Boolean = current[key]?.serial == revision
    fun clear() { current.clear() }
}

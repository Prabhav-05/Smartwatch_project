package com.smartwatch.companion

/** Bounded, stable-priority queue. State replaces older state, not unrelated transitions. */
internal class OutboundQueue<T>(private val capacity: Int) {
    private data class Entry<T>(val value: T, val key: String?, val priority: Int)
    private val entries = mutableListOf<Entry<T>>()
    init { require(capacity > 0) }

    @Synchronized fun offer(value: T, key: String?, priority: Int): Boolean {
        val prior = if (key == null) -1 else entries.indexOfFirst { it.key == key }
        if (prior >= 0) entries.removeAt(prior)
        if (entries.size >= capacity) {
            val lowest = entries.indices.minByOrNull { entries[it].priority }!!
            if (entries[lowest].priority >= priority) return false
            entries.removeAt(lowest)
        }
        entries.add(Entry(value, key, priority))
        return true
    }
    @Synchronized fun poll(): T? {
        if (entries.isEmpty()) return null
        val highest = entries.indices.maxByOrNull { entries[it].priority }!!
        return entries.removeAt(highest).value
    }
    @Synchronized fun remove(key: String) { entries.removeAll { it.key == key } }
    @Synchronized fun removePrefix(prefix: String) { entries.removeAll { it.key?.startsWith(prefix) == true } }
    @Synchronized fun clear() { entries.clear() }
    @Synchronized fun size(): Int = entries.size
}

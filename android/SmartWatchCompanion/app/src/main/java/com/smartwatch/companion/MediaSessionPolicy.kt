package com.smartwatch.companion

/** Keep an actually playing session ahead of a paused session retained by another player. */
internal object MediaSessionPolicy {
    fun <T> choose(items: List<T>, state: (T) -> Int?, playing: Int, paused: Int): T? =
        items.firstOrNull { state(it) == playing }
            ?: items.firstOrNull { state(it) == paused }
            ?: items.firstOrNull()
}

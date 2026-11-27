package com.smartwatch.companion

/** Snapshot decisions are session/key based; an ongoing call never wins over a ringing one. */
internal object CallSessionPolicy {
    data class Candidate(val key: String, val pkg: String, val identity: String?,
                         val subscription: Int?, val incoming: Boolean, val ongoing: Boolean,
                         val postedAt: Long)

    fun ringing(candidates: List<Candidate>, active: Candidate?): Candidate? {
        val incoming = candidates.filter { it.incoming }
        return incoming.firstOrNull { it.key == active?.key }
            ?: incoming.firstOrNull { active?.identity != null && it.pkg == active.pkg &&
                it.identity == active.identity && compatibleSubscription(it.subscription, active.subscription) }
            ?: incoming.maxByOrNull { it.postedAt }
            // A temporarily incomplete repost is not positive evidence of answer.
            ?: candidates.firstOrNull { active != null && it.key == active.key && !it.ongoing }
    }

    fun compatibleSubscription(a: Int?, b: Int?): Boolean = a == null || b == null || a == b

    fun cellularEndMatches(activeSubscription: Int?, eventSubscription: Int?, previousRinging: Boolean,
                           anotherSubscriptionRinging: Boolean): Boolean {
        if (!previousRinging || anotherSubscriptionRinging) return false
        return compatibleSubscription(activeSubscription, eventSubscription)
    }
}

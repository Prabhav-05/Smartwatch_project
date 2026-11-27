package com.smartwatch.companion

import org.junit.Assert.*
import org.junit.Test

class CallSessionPolicyTest {
    private fun call(key: String, incoming: Boolean = true, ongoing: Boolean = false, sub: Int? = 1,
                     identity: String? = "tel:12345", postedAt: Long = 1) =
        CallSessionPolicy.Candidate(key, "dialer", identity, sub, incoming, ongoing, postedAt)

    @Test fun incomingWinsOverSameDialerOngoingCallWaitingNotification() {
        val active = call("ringing")
        val ongoing = call("other", incoming = false, ongoing = true, postedAt = 100)
        assertEquals(active, CallSessionPolicy.ringing(listOf(ongoing, active), active))
    }
    @Test fun quickAnswerWithReplacedNotificationKeyEndsRinging() {
        val answered = call("new-key", incoming = false, ongoing = true)
        assertNull(CallSessionPolicy.ringing(listOf(answered), call("old-key")))
    }
    @Test fun identityKeepsSessionAcrossKeyReplacementAndMissingExtrasAreConservative() {
        val old = call("old")
        val replacement = call("new")
        val different = call("other", identity = "tel:99999", postedAt = 100)
        assertEquals(replacement, CallSessionPolicy.ringing(listOf(different, replacement), old))
        val incomplete = old.copy(incoming = false)
        assertEquals(incomplete, CallSessionPolicy.ringing(listOf(incomplete), old))
        assertNull(CallSessionPolicy.ringing(emptyList(), old))
    }
    @Test fun anotherSimEndingDoesNotDismissAnIncomingCall() {
        assertFalse(CallSessionPolicy.cellularEndMatches(1, 2, true, false))
        assertFalse(CallSessionPolicy.cellularEndMatches(1, 1, true, true))
        assertFalse(CallSessionPolicy.cellularEndMatches(1, 1, false, false))
        assertTrue(CallSessionPolicy.cellularEndMatches(1, 1, true, false))
        assertTrue(CallSessionPolicy.cellularEndMatches(null, null, true, false))
    }
    @Test fun mediaChoosesPlayingThenPausedAndClearsWhenNoSessionsRemain() {
        val states = listOf(2, 0, 3)
        assertEquals(3, MediaSessionPolicy.choose(states, { it }, playing = 3, paused = 2))
        assertEquals(2, MediaSessionPolicy.choose(listOf(0, 2), { it }, playing = 3, paused = 2))
        assertNull(MediaSessionPolicy.choose(emptyList<Int>(), { it }, playing = 3, paused = 2))
    }
}

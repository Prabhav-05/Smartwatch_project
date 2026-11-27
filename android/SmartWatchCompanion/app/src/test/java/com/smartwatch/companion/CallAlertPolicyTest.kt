package com.smartwatch.companion

import org.junit.Assert.*
import org.junit.Test

class CallAlertPolicyTest {
    @Test fun addressBookNameWinsOverCallerId() {
        assertEquals("Mum", CallAlertPolicy.displayName("Mum", "Google caller ID"))
        assertEquals("Unknown caller", CallAlertPolicy.displayName(null, "Unknown caller"))
        assertEquals("Caller ID", CallAlertPolicy.displayName(" ", "Caller ID"))
    }

    @Test fun lookupUsesPhoneNumbersRatherThanBusinessNames() {
        assertEquals("+91 98765-43210", CallAlertPolicy.phoneNumber("tel:+91 98765-43210"))
        assertEquals("(212) 555-1234", CallAlertPolicy.phoneNumber("(212) 555-1234"))
        assertNull(CallAlertPolicy.phoneNumber("Acme Support"))
        assertNull(CallAlertPolicy.phoneNumber("Incoming call"))
        assertNull(CallAlertPolicy.phoneNumber("123"))
        assertNull(CallAlertPolicy.phoneNumber(null))
    }
}

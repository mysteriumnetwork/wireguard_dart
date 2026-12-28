package network.mysterium.wireguard_dart

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertNull
import kotlin.test.assertTrue

class PendingConsentTest {

    /** A second consent result answered the same call again: "Reply already submitted". */
    @Test
    fun `hands the waiting call out once`() {
        val consent = PendingConsent<String>()
        consent.hold("setupTunnel")

        assertEquals("setupTunnel", consent.take())
        assertNull(consent.take())
    }

    /** A second dialog would answer the newer call twice and leave the first unanswered. */
    @Test
    fun `refuses a second call while a dialog is open`() {
        val consent = PendingConsent<String>()

        assertTrue(consent.hold("first"))
        assertFalse(consent.hold("second"))
        assertEquals("first", consent.take())
    }

    @Test
    fun `holds a new call once the last was answered`() {
        val consent = PendingConsent<String>()
        consent.hold("first")
        consent.take()

        assertTrue(consent.hold("second"))
        assertEquals("second", consent.take())
    }
}

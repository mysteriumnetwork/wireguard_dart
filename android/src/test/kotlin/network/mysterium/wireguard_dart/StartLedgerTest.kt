package network.mysterium.wireguard_dart

import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFalse
import kotlin.test.assertTrue

class StartLedgerTest {

    @Test
    fun `ends the service when no later start came`() {
        val service = FakeService()
        val ledger = connected(service)

        assertTrue(ledger.end(service, 1))
        assertFalse(service.startRequested)
        assertEquals(listOf("stopSelfResult(1)", "leaveForeground"), service.calls)
    }

    /** The host app reconnects as soon as it sees the disconnect, before the status loop ends. */
    @Test
    fun `keeps the service for a start Android has queued`() {
        val service = FakeService()
        val ledger = connected(service)
        service.issueStart()

        assertFalse(ledger.end(service, 1))
        assertTrue(service.startRequested)
        assertTrue(service.foreground)
        assertTrue(ledger.inForeground)
    }

    @Test
    fun `a start landing between its two calls does not crash`() {
        val service = FakeService()
        val ledger = connected(service)
        service.afterNextCall = { service.issueStart() }

        ledger.end(service, 1)

        assertFalse(service.crashed)
        assertTrue(service.startRequested)
    }

    /** Proves the fake can see the field crash, so the test above is not vacuous. */
    @Test
    fun `the old order crashes on that start`() {
        val service = FakeService()
        connected(service)

        service.leaveForeground()
        service.issueStart()
        service.stopSelfResult(-1)

        assertTrue(service.crashed)
    }

    /**
     * The system's VPN binding can keep a stopped service alive for the next start. If that
     * start's startForeground() fails, the service must stop rather than linger owing one.
     */
    @Test
    fun `leaving the foreground clears the flag`() {
        val service = FakeService()
        val ledger = connected(service)

        ledger.end(service, 1)

        assertFalse(ledger.inForeground)
    }

    /** onStartCommand's stop when startForeground() failed must not take a queued start with it. */
    @Test
    fun `a start that could not enter the foreground leaves a queued one alone`() {
        val service = FakeService()
        val failed = service.issueStart()
        service.issueStart()

        assertFalse(StartLedger().end(service, failed))
        assertFalse(service.crashed)
        assertTrue(service.startRequested)
    }

    private fun connected(service: FakeService) = StartLedger().apply {
        service.issueStart()
        service.startForeground()
        inForeground = true
    }
}

/** Android's rules for a service started with startForegroundService(). */
private class FakeService : StartLedger.Host {
    private var lastStartId = 0
    private var foregroundDue = false
    var startRequested = false
        private set
    var foreground = false
        private set

    /** Stopped while a start was still owed its startForeground(). */
    var crashed = false
        private set
    var afterNextCall: (() -> Unit)? = null
    val calls = mutableListOf<String>()

    fun issueStart(): Int {
        startRequested = true
        if (!foreground) foregroundDue = true
        return ++lastStartId
    }

    fun startForeground() {
        foreground = true
        foregroundDue = false
    }

    override fun stopSelfResult(startId: Int): Boolean {
        calls += "stopSelfResult($startId)"
        val stopped = startId < 0 || startId == lastStartId
        if (stopped) {
            startRequested = false
            if (foregroundDue) crashed = true
        }
        runHook()
        return stopped
    }

    override fun leaveForeground() {
        calls += "leaveForeground"
        foreground = false
        runHook()
    }

    private fun runHook() {
        val hook = afterNextCall ?: return
        afterNextCall = null
        hook()
    }
}

package network.mysterium.wireguard_dart

/** Ends the service only for the latest start. Main thread only. */
internal class StartLedger {
    /** The two Service calls it needs. */
    interface Host {
        fun stopSelfResult(startId: Int): Boolean

        fun leaveForeground()
    }

    /** Whether startForeground() succeeded since the service last left the foreground. */
    var inForeground = false

    /** Stops the service unless Android has a start after [startId]; returns whether it stopped. */
    fun end(host: Host, startId: Int): Boolean {
        // Stop first: a start that lands out of the foreground and is then stopped crashes the app.
        if (!host.stopSelfResult(startId)) return false
        host.leaveForeground()
        inForeground = false
        return true
    }
}

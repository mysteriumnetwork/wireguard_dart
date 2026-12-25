package network.mysterium.wireguard_dart

/** The call waiting on the VPN consent dialog, handed out once. Main thread only. */
internal class PendingConsent<T : Any> {
    private var waiting: T? = null

    /** Holds [call] for the dialog's result; false while another call is already waiting. */
    fun hold(call: T): Boolean {
        if (waiting != null) return false
        waiting = call
        return true
    }

    /** The waiting call, or null once it has been taken. */
    fun take(): T? = waiting.also { waiting = null }
}

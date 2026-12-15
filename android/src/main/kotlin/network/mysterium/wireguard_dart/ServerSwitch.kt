package network.mysterium.wireguard_dart

import com.wireguard.android.backend.Tunnel
import com.wireguard.config.Config
import com.wireguard.config.Peer
import java.io.ByteArrayInputStream

internal fun parseConfig(cfg: String): Config = Config.parse(ByteArrayInputStream(cfg.toByteArray()))

/** Moves a tunnel in [state], running [running], to the server in [cfg]; null when that takes connecting again. */
internal fun replaceTunnelPeers(
    state: Tunnel.State,
    running: Config?,
    cfg: String,
    setPeers: (List<Peer>) -> Unit,
): Config? {
    if (state != Tunnel.State.UP || running == null) return null
    val next = parseConfig(cfg)
    if (!hasSameInterface(running, next)) return null
    setPeers(next.peers)
    return next
}

// Not Interface.equals: it compares the key pairs by identity.
private fun hasSameInterface(running: Config, next: Config): Boolean {
    val a = running.`interface`
    val b = next.`interface`
    // The resolvers in order: the library keeps them in insertion-ordered sets, whose == ignores it.
    return a.addresses == b.addresses &&
        a.dnsServers.toList() == b.dnsServers.toList() &&
        a.dnsSearchDomains.toList() == b.dnsSearchDomains.toList() &&
        a.excludedApplications == b.excludedApplications &&
        a.includedApplications == b.includedApplications &&
        a.keyPair.privateKey == b.keyPair.privateKey &&
        a.listenPort == b.listenPort &&
        a.mtu == b.mtu
}

package network.mysterium.wireguard_dart

import com.wireguard.android.backend.Tunnel
import com.wireguard.config.BadConfigException
import com.wireguard.config.Peer
import kotlin.test.Test
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class ServerSwitchTest {
    private val firstGateway = "vBN7qyUTb5lJtWYJ8LhbPio1Z4RcyBPGnqFBGn6O6Qg="
    private val secondGateway = "2BJtcgPUjHfKKN3yMvTiVQbJ/UgHj2tcZE6xU/4BdGM="

    private val interfaceLines = listOf(
        "Address = 10.181.0.2, fe80::2",
        "DNS = 1.1.1.1",
        "PrivateKey = TFlmmEUC7V7VtiDYLKsbP5rySTKLIZq1yn8lMqK83wo=",
    )

    private fun config(
        interfaceLines: List<String> = this.interfaceLines,
        publicKey: String = firstGateway,
        endpoint: String = "192.0.2.1:51820",
        allowedIps: String = "0.0.0.0/1, 128.0.0.0/2, ::/0",
    ): String = (
        listOf("[Interface]") + interfaceLines + listOf(
            "[Peer]",
            "PublicKey = $publicKey",
            "Endpoint = $endpoint",
            "AllowedIPs = $allowedIps",
            "PersistentKeepalive = 25",
        )
        ).joinToString("\n")

    private val secondGatewayConfig = config(
        publicKey = secondGateway,
        endpoint = "198.51.100.7:51820",
        allowedIps = "0.0.0.0/1, 128.0.0.0/3, ::/0",
    )

    @Test
    fun `moves to another gateway on the same interface`() {
        val sent = mutableListOf<List<Peer>>()

        val now = replaceTunnelPeers(Tunnel.State.UP, parseConfig(config()), secondGatewayConfig) { sent += it }

        assertEquals(1, sent.size)
        assertEquals(parseConfig(secondGatewayConfig).peers, sent.single())
        assertEquals(secondGateway, sent.single().single().publicKey.toBase64())
        assertEquals(sent.single(), assertNotNull(now).peers)
    }

    @Test
    fun `reads the interface, not how it is written`() {
        val sameInterface = listOf(
            "PrivateKey=TFlmmEUC7V7VtiDYLKsbP5rySTKLIZq1yn8lMqK83wo=",
            "DNS = 1.1.1.1",
            "Address = fe80::2,10.181.0.2/32",
        )
        val sent = mutableListOf<List<Peer>>()

        val now = replaceTunnelPeers(
            Tunnel.State.UP,
            parseConfig(config()),
            config(interfaceLines = sameInterface, publicKey = secondGateway),
        ) { sent += it }

        assertEquals(1, sent.size)
        assertNotNull(now)
    }

    @Test
    fun `reads IPv6 addresses however they are written`() {
        val key = interfaceLines.last()
        val running = config(interfaceLines = listOf("Address = 10.181.0.2, fd00::2", "DNS = 2001:db8::53", key))
        val sameInterface = listOf("Address = FD00:0:0:0:0:0:0:2/128, 10.181.0.2", "DNS = 2001:0db8:0::0053", key)
        val sent = mutableListOf<List<Peer>>()

        val now = replaceTunnelPeers(
            Tunnel.State.UP,
            parseConfig(running),
            config(interfaceLines = sameInterface, publicKey = secondGateway),
        ) { sent += it }

        assertEquals(1, sent.size)
        assertNotNull(now)
    }

    @Test
    fun `leaves a tunnel alone whose resolvers the new config reorders`() {
        val key = interfaceLines.last()
        val running = config(
            interfaceLines = listOf("Address = 10.181.0.2", "DNS = 1.1.1.1, 9.9.9.9, a.example, b.example", key),
        )
        val reordered = listOf(
            "DNS = 9.9.9.9, 1.1.1.1, a.example, b.example",
            "DNS = 1.1.1.1, 9.9.9.9, b.example, a.example",
        )

        for (dns in reordered) {
            val sent = mutableListOf<List<Peer>>()

            val now = replaceTunnelPeers(
                Tunnel.State.UP,
                parseConfig(running),
                config(interfaceLines = listOf("Address = 10.181.0.2", dns, key), publicKey = secondGateway),
            ) { sent += it }

            assertNull(now, dns)
            assertTrue(sent.isEmpty(), dns)
        }
    }

    @Test
    fun `leaves alone a tunnel that is not up`() {
        for (state in listOf(Tunnel.State.DOWN, Tunnel.State.TOGGLE)) {
            val sent = mutableListOf<List<Peer>>()

            val now = replaceTunnelPeers(state, parseConfig(config()), secondGatewayConfig) { sent += it }

            assertNull(now, "$state")
            assertTrue(sent.isEmpty(), "$state")
        }
    }

    @Test
    fun `leaves alone a tunnel it has no config for`() {
        val sent = mutableListOf<List<Peer>>()

        val now = replaceTunnelPeers(Tunnel.State.UP, null, secondGatewayConfig) { sent += it }

        assertNull(now)
        assertTrue(sent.isEmpty())
    }

    @Test
    fun `leaves a tunnel alone whose interface the new config changes`() {
        val changed = mapOf(
            "another address" to interfaceLines.map { it.replace("10.181.0.2", "10.181.0.3") },
            "one address fewer" to interfaceLines.map { it.replace(", fe80::2", "") },
            "another resolver" to interfaceLines.map { it.replace("1.1.1.1", "9.9.9.9") },
            "another key" to interfaceLines.dropLast(1) +
                "PrivateKey = YAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=",
            "an MTU" to interfaceLines + "MTU = 1380",
            "a listen port" to interfaceLines + "ListenPort = 51820",
            "a search domain" to interfaceLines.map { it.replace("1.1.1.1", "1.1.1.1, example.org") },
            "an excluded app" to interfaceLines + "ExcludedApplications = com.example.app",
            "an included app" to interfaceLines + "IncludedApplications = com.example.app",
        )

        for ((what, lines) in changed) {
            val sent = mutableListOf<List<Peer>>()

            val now = replaceTunnelPeers(
                Tunnel.State.UP,
                parseConfig(config()),
                config(interfaceLines = lines, publicKey = secondGateway),
            ) { sent += it }

            assertNull(now, what)
            assertTrue(sent.isEmpty(), what)
        }
    }

    @Test
    fun `fails on a configuration that does not parse`() {
        val sent = mutableListOf<List<Peer>>()

        assertFailsWith<BadConfigException> {
            replaceTunnelPeers(Tunnel.State.UP, parseConfig(config()), config(publicKey = "not a key")) { sent += it }
        }

        assertTrue(sent.isEmpty())
    }

    @Test
    fun `passes on a refusal of the new peers`() {
        val refusal = IllegalStateException("refused")

        val thrown = assertFailsWith<IllegalStateException> {
            replaceTunnelPeers(Tunnel.State.UP, parseConfig(config()), secondGatewayConfig) { throw refusal }
        }

        assertEquals(refusal, thrown)
    }
}

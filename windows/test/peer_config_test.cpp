#include "peer_config.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cctype>
#include <string>

namespace wireguard_dart {
namespace {

// The bytes 0x00..0x1f and 0x20..0x3f.
const char kGatewayKey[] = "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=";
const char kOtherKey[] = "ICEiIyQlJicoKSorLC0uLzAxMjM0NTY3ODk6Ozw9Pj8=";

std::string Config(const std::string &peer_lines) {
  return "[Interface]\n"
         "PrivateKey = //////////////////////////////////////////8=\n"
         "Address = 10.181.0.7, fe80::1234:5678:90ab:cdef/128\n"
         "DNS = 1.1.1.1\n"
         "\n"
         "[Peer]\n" +
         peer_lines;
}

std::string GatewayPeer() {
  return std::string("PublicKey = ") + kGatewayKey +
         "\n"
         "AllowedIPs = 0.0.0.0/3, 203.0.113.8/29, ::/1, 8000::/1\n"
         "Endpoint = 203.0.113.7:56666\n"
         "PersistentKeepalive = 25\n";
}

TEST(PeerConfigTest, ReadsTheGatewayPeer) {
  const PeerConfigResult result = ParsePeerConfig(Config(GatewayPeer()));

  ASSERT_TRUE(result.ok) << result.error;
  const PeerConfig &peer = result.peer;
  for (size_t i = 0; i < peer.public_key.size(); i++) {
    EXPECT_EQ(peer.public_key[i], i);
  }
  EXPECT_FALSE(peer.preshared_key.has_value());
  ASSERT_TRUE(peer.persistent_keepalive.has_value());
  EXPECT_EQ(*peer.persistent_keepalive, 25);

  ASSERT_TRUE(peer.endpoint.has_value());
  EXPECT_EQ(peer.endpoint->si_family, AF_INET);
  EXPECT_EQ(ntohs(peer.endpoint->Ipv4.sin_port), 56666);
  const BYTE *endpoint = reinterpret_cast<const BYTE *>(&peer.endpoint->Ipv4.sin_addr);
  EXPECT_EQ(endpoint[0], 203);
  EXPECT_EQ(endpoint[1], 0);
  EXPECT_EQ(endpoint[2], 113);
  EXPECT_EQ(endpoint[3], 7);

  ASSERT_EQ(peer.allowed_ips.size(), 4u);
  EXPECT_EQ(peer.allowed_ips[0].family, AF_INET);
  EXPECT_EQ(peer.allowed_ips[0].cidr, 3);
  EXPECT_EQ(peer.allowed_ips[1].family, AF_INET);
  EXPECT_EQ(peer.allowed_ips[1].address[0], 203);
  EXPECT_EQ(peer.allowed_ips[1].address[3], 8);
  EXPECT_EQ(peer.allowed_ips[1].cidr, 29);
  EXPECT_EQ(peer.allowed_ips[2].family, AF_INET6);
  EXPECT_EQ(peer.allowed_ips[2].address[0], 0);
  EXPECT_EQ(peer.allowed_ips[2].cidr, 1);
  EXPECT_EQ(peer.allowed_ips[3].family, AF_INET6);
  EXPECT_EQ(peer.allowed_ips[3].address[0], 0x80);
  EXPECT_EQ(peer.allowed_ips[3].cidr, 1);
}

TEST(PeerConfigTest, ReadsAnIPv6Endpoint) {
  const PeerConfigResult result =
      ParsePeerConfig(Config(std::string("PublicKey = ") + kGatewayKey + "\nEndpoint = [2001:db8::1]:51820\n"));

  ASSERT_TRUE(result.ok) << result.error;
  ASSERT_TRUE(result.peer.endpoint.has_value());
  EXPECT_EQ(result.peer.endpoint->si_family, AF_INET6);
  EXPECT_EQ(ntohs(result.peer.endpoint->Ipv6.sin6_port), 51820);
  const BYTE *address = reinterpret_cast<const BYTE *>(&result.peer.endpoint->Ipv6.sin6_addr);
  EXPECT_EQ(address[0], 0x20);
  EXPECT_EQ(address[1], 0x01);
  EXPECT_EQ(address[15], 0x01);
}

TEST(PeerConfigTest, LeavesUnsetWhatTheConfigDoesNotName) {
  const PeerConfigResult result = ParsePeerConfig(Config(std::string("PublicKey = ") + kGatewayKey + "\n"));

  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_FALSE(result.peer.endpoint.has_value());
  EXPECT_FALSE(result.peer.persistent_keepalive.has_value());
  EXPECT_FALSE(result.peer.preshared_key.has_value());
  EXPECT_TRUE(result.peer.allowed_ips.empty());
}

TEST(PeerConfigTest, ReadsThePresharedKey) {
  const PeerConfigResult result =
      ParsePeerConfig(Config(std::string("PublicKey = ") + kGatewayKey + "\nPresharedKey = " + kOtherKey + "\n"));

  ASSERT_TRUE(result.ok) << result.error;
  ASSERT_TRUE(result.peer.preshared_key.has_value());
  EXPECT_EQ((*result.peer.preshared_key)[0], 0x20);
  EXPECT_EQ((*result.peer.preshared_key)[31], 0x3f);
}

TEST(PeerConfigTest, IgnoresCaseSpacingAndComments) {
  const PeerConfigResult result = ParsePeerConfig(std::string("# a comment\r\n"
                                                              "[interface]\r\n"
                                                              "Address=10.181.0.7\r\n"
                                                              "  [PEER]  \r\n"
                                                              "publickey=") +
                                                  kGatewayKey +
                                                  "   # trailing\r\n"
                                                  "ALLOWEDIPS =10.0.0.0/8 ,192.168.0.1\r\n"
                                                  "allowedips = fd00::1\r\n"
                                                  "persistentkeepalive= off\r\n");

  ASSERT_TRUE(result.ok) << result.error;
  ASSERT_EQ(result.peer.allowed_ips.size(), 3u);
  EXPECT_EQ(result.peer.allowed_ips[0].cidr, 8);
  // A bare address is that one host.
  EXPECT_EQ(result.peer.allowed_ips[1].cidr, 32);
  EXPECT_EQ(result.peer.allowed_ips[2].family, AF_INET6);
  EXPECT_EQ(result.peer.allowed_ips[2].cidr, 128);
  ASSERT_TRUE(result.peer.persistent_keepalive.has_value());
  EXPECT_EQ(*result.peer.persistent_keepalive, 0);
}

TEST(PeerConfigTest, RefusesAConfigWithoutAPeer) {
  const PeerConfigResult result = ParsePeerConfig("[Interface]\nAddress = 10.181.0.7\n");

  EXPECT_FALSE(result.ok);
  EXPECT_NE(result.error.find("[Peer]"), std::string::npos) << result.error;
}

TEST(PeerConfigTest, RefusesAPeerWithoutAPublicKey) {
  const PeerConfigResult result = ParsePeerConfig(Config("Endpoint = 203.0.113.7:56666\n"));

  EXPECT_FALSE(result.ok);
  EXPECT_NE(result.error.find("PublicKey"), std::string::npos) << result.error;
}

TEST(PeerConfigTest, RefusesTwoPeers) {
  const PeerConfigResult result = ParsePeerConfig(Config(GatewayPeer() + "[Peer]\nPublicKey = " + kOtherKey + "\n"));

  EXPECT_FALSE(result.ok);
  EXPECT_NE(result.error.find("one [Peer]"), std::string::npos) << result.error;
}

TEST(PeerConfigTest, NamesABadKeyWithoutRepeatingIt) {
  const std::string not_a_key = "c2VjcmV0LXNlY3JldA==";
  for (const char *field : {"PublicKey", "PresharedKey"}) {
    std::string peer = std::string(field) + " = " + not_a_key + "\n";
    if (std::string(field) != "PublicKey") {
      peer += std::string("PublicKey = ") + kGatewayKey + "\n";
    }
    const PeerConfigResult result = ParsePeerConfig(Config(peer));

    EXPECT_FALSE(result.ok) << field;
    EXPECT_NE(result.error.find(field), std::string::npos) << result.error;
    EXPECT_EQ(result.error.find(not_a_key), std::string::npos) << result.error;
  }
}

TEST(PeerConfigTest, RefusesWhatIsNotBase64) {
  const PeerConfigResult result = ParsePeerConfig(Config("PublicKey = AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdH*8=\n"));

  EXPECT_FALSE(result.ok);
}

TEST(PeerConfigTest, RefusesAKeyWithBitsPastItsEnd) {
  // The last character holds two bits more than 32 bytes need.
  const PeerConfigResult result = ParsePeerConfig(Config("PublicKey = AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh9=\n"));

  EXPECT_FALSE(result.ok);
}

TEST(PeerConfigTest, RefusesAKeyOfAnotherLength) {
  for (const char *key :
       {"AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHg==", "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8gISI="}) {
    const PeerConfigResult result = ParsePeerConfig(Config(std::string("PublicKey = ") + key + "\n"));

    EXPECT_FALSE(result.ok) << key;
  }
}

TEST(PeerConfigTest, TakesThePeerSectionOnly) {
  // An [Interface] after the peer, and a key name the peer shares with nothing.
  const PeerConfigResult result = ParsePeerConfig(std::string("[Peer]\nPublicKey = ") + kGatewayKey +
                                                  "\n[Interface]\nPersistentKeepalive = 9\nAllowedIPs = 10.0.0.0/8\n");

  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_FALSE(result.peer.persistent_keepalive.has_value());
  EXPECT_TRUE(result.peer.allowed_ips.empty());
}

TEST(PeerConfigTest, RefusesAnEndpointThatIsNotAnAddress) {
  for (const char *endpoint : {"gateway.example.com:51820", "203.0.113.7", "203.0.113.7:0", "203.0.113.7:70000",
                               "[2001:db8::1]", "2001:db8::1:51820", ":51820"}) {
    const PeerConfigResult result =
        ParsePeerConfig(Config(std::string("PublicKey = ") + kGatewayKey + "\nEndpoint = " + endpoint + "\n"));

    EXPECT_FALSE(result.ok) << endpoint;
    EXPECT_NE(result.error.find("Endpoint"), std::string::npos) << result.error;
  }
}

TEST(PeerConfigTest, RefusesBadAllowedIPs) {
  for (const char *allowed : {"10.0.0.0/33", "banana", "10.0.0.0/", "fd00::/129", "10.0.0.0/-1", "10.0.0.0/8x"}) {
    const PeerConfigResult result =
        ParsePeerConfig(Config(std::string("PublicKey = ") + kGatewayKey + "\nAllowedIPs = " + allowed + "\n"));

    EXPECT_FALSE(result.ok) << allowed;
    EXPECT_NE(result.error.find("AllowedIPs"), std::string::npos) << result.error;
  }
}

TEST(PeerConfigTest, RefusesABadKeepalive) {
  for (const char *keepalive : {"-1", "65536", "soon", ""}) {
    const PeerConfigResult result = ParsePeerConfig(
        Config(std::string("PublicKey = ") + kGatewayKey + "\nPersistentKeepalive = " + keepalive + "\n"));

    EXPECT_FALSE(result.ok) << keepalive;
    EXPECT_NE(result.error.find("PersistentKeepalive"), std::string::npos) << result.error;
  }
}

std::string ConfigWithInterface(const std::string &interface_lines) {
  return "[Interface]\nPrivateKey = //////////////////////////////////////////8=\n" + interface_lines + "\n[Peer]\n" +
         GatewayPeer();
}

TEST(InterfaceSettingsTest, AreTheSameWhateverThePeerAndTheSpelling) {
  const std::string started_with = Config(GatewayPeer());
  const std::string other_gateway = std::string("[peer]\r\nPublicKey = ") + kOtherKey +
                                    "\r\nEndpoint = 198.51.100.7:56666\r\n"
                                    "[INTERFACE]\r\n"
                                    "dns=1.1.1.1  # the resolver\r\n"
                                    "ADDRESS = 10.181.0.7,FE80::1234:5678:90AB:CDEF/128\r\n"
                                    "PrivateKey = //////////////////////////////////////////8=\r\n";

  EXPECT_FALSE(InterfaceSettings(started_with).empty());
  EXPECT_EQ(InterfaceSettings(started_with), InterfaceSettings(other_gateway));
}

TEST(InterfaceSettingsTest, DifferWithTheAddressTheResolverOrTheMtu) {
  const std::string started_with = InterfaceSettings(ConfigWithInterface("Address = 10.181.0.7\nDNS = 1.1.1.1\n"));

  for (const char *interface_lines : {"Address = 10.181.0.8\nDNS = 1.1.1.1\n", "Address = 10.181.0.7\nDNS = 9.9.9.9\n",
                                      "Address = 10.181.0.7\nDNS = 1.1.1.1\nMTU = 1280\n", "Address = 10.181.0.7\n"}) {
    EXPECT_NE(InterfaceSettings(ConfigWithInterface(interface_lines)), started_with) << interface_lines;
  }
}

TEST(InterfaceSettingsTest, ReadAddressesAndResolversAsAddresses) {
  const std::string started_with = InterfaceSettings(
      ConfigWithInterface("Address = 10.181.0.7, fe80::1234:5678:90ab:cdef/128\nDNS = 1.1.1.1, 2001:db8::53\n"));

  for (const char *interface_lines : {
           // The prefix a lone address has anyway.
           "Address = 10.181.0.7/32, fe80::1234:5678:90ab:cdef\nDNS = 1.1.1.1, 2001:db8::53\n",
           // IPv6 written out, and the addresses in another order.
           "Address = FE80:0:0:0:1234:5678:90AB:CDEF/128, 10.181.0.7\nDNS = 1.1.1.1, 2001:0db8:0:0::0053\n",
           // One address per line.
           "Address = 10.181.0.7\nAddress = fe80::1234:5678:90ab:cdef\nDNS = 1.1.1.1, 2001:db8::53\n",
       }) {
    EXPECT_EQ(InterfaceSettings(ConfigWithInterface(interface_lines)), started_with) << interface_lines;
  }
}

TEST(InterfaceSettingsTest, DifferWithThePrefixAnExtraAddressOrTheResolverOrder) {
  const std::string started_with =
      InterfaceSettings(ConfigWithInterface("Address = 10.181.0.7\nDNS = 1.1.1.1, 9.9.9.9\n"));

  for (const char *interface_lines : {"Address = 10.181.0.7/24\nDNS = 1.1.1.1, 9.9.9.9\n",
                                      "Address = 10.181.0.7, 10.181.0.8\nDNS = 1.1.1.1, 9.9.9.9\n",
                                      "Address = 10.181.0.7\nDNS = 9.9.9.9, 1.1.1.1\n"}) {
    EXPECT_NE(InterfaceSettings(ConfigWithInterface(interface_lines)), started_with) << interface_lines;
  }
}

std::string ConfigWithPrivateKey(const std::string &private_key) {
  return "[Interface]\nPrivateKey = " + private_key + "\nAddress = 10.181.0.7\n[Peer]\n" + GatewayPeer();
}

TEST(InterfaceSettingsTest, DifferWithThePrivateKey) {
  EXPECT_NE(InterfaceSettings(ConfigWithPrivateKey("//////////////////////////////////////////8=")),
            InterfaceSettings(ConfigWithPrivateKey(kOtherKey)));
}

TEST(InterfaceSettingsTest, ReadThePrivateKeyWithItsCase) {
  std::string lowered = kOtherKey;
  std::transform(lowered.begin(), lowered.end(), lowered.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

  EXPECT_NE(InterfaceSettings(ConfigWithPrivateKey(kOtherKey)), InterfaceSettings(ConfigWithPrivateKey(lowered)));
}

TEST(InterfaceSettingsTest, LeaveThePrivateKeyOut) {
  const std::string settings = InterfaceSettings(Config(GatewayPeer()));

  EXPECT_EQ(settings.find("//////"), std::string::npos);
  EXPECT_EQ(settings.find("privatekey"), std::string::npos);
  // The peer is not part of them either.
  EXPECT_EQ(settings.find("203.0.113.7"), std::string::npos);
}

}  // namespace
}  // namespace wireguard_dart

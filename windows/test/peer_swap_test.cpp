#include "peer_swap.h"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "peer_config.h"
#include "wireguard_driver.h"

namespace wireguard_dart {
namespace {

const char kGatewayKey[] = "AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=";
const char kOtherKey[] = "ICEiIyQlJicoKSorLC0uLzAxMjM0NTY3ODk6Ozw9Pj8=";

std::string ConfigAt(const std::string &address, const std::string &peer_lines) {
  return "[Interface]\nPrivateKey = //////////////////////////////////////////8=\nAddress = " + address +
         "\n\n[Peer]\n" + peer_lines;
}

std::string Config(const std::string &peer_lines) { return ConfigAt("10.181.0.7", peer_lines); }

std::string GatewayConfig() {
  return Config(std::string("PublicKey = ") + kGatewayKey +
                "\nAllowedIPs = 0.0.0.0/3, ::/1\nEndpoint = 49.13.155.23:56666\nPersistentKeepalive = 25\n");
}

std::string OtherGatewayPeer() {
  return std::string("PublicKey = ") + kOtherKey +
         "\nAllowedIPs = 0.0.0.0/3, ::/1\nEndpoint = 178.105.176.6:56666\nPersistentKeepalive = 25\n";
}

// A tunnel that connect() started from GatewayConfig().
RunningTunnel Running() { return {L"wg_conf1A2B.tmp", InterfaceSettings(GatewayConfig())}; }

PeerConfig Parsed(const std::string &config) {
  const PeerConfigResult result = ParsePeerConfig(config);
  EXPECT_TRUE(result.ok) << result.error;
  return result.peer;
}

const WIREGUARD_INTERFACE *Interface(const std::vector<BYTE> &packed) {
  return reinterpret_cast<const WIREGUARD_INTERFACE *>(packed.data());
}

const WIREGUARD_PEER *Peer(const std::vector<BYTE> &packed) {
  return reinterpret_cast<const WIREGUARD_PEER *>(packed.data() + sizeof(WIREGUARD_INTERFACE));
}

const WIREGUARD_ALLOWED_IP *AllowedIps(const std::vector<BYTE> &packed) {
  return reinterpret_cast<const WIREGUARD_ALLOWED_IP *>(packed.data() + sizeof(WIREGUARD_INTERFACE) +
                                                        sizeof(WIREGUARD_PEER));
}

TEST(PackPeerReplacementTest, ReplacesEveryPeerAndLeavesTheInterfaceAlone) {
  const std::vector<BYTE> packed = PackPeerReplacement(Parsed(GatewayConfig()));

  ASSERT_EQ(packed.size(), sizeof(WIREGUARD_INTERFACE) + sizeof(WIREGUARD_PEER) + 2 * sizeof(WIREGUARD_ALLOWED_IP));
  const WIREGUARD_INTERFACE *interface_config = Interface(packed);
  // No key and no port flag: the driver keeps the ones the tunnel runs with.
  EXPECT_EQ(static_cast<DWORD>(interface_config->Flags), static_cast<DWORD>(WIREGUARD_INTERFACE_REPLACE_PEERS));
  EXPECT_EQ(interface_config->PeersCount, 1u);
  for (BYTE byte : interface_config->PrivateKey) {
    EXPECT_EQ(byte, 0);
  }
}

TEST(PackPeerReplacementTest, CarriesThePeer) {
  const std::vector<BYTE> packed = PackPeerReplacement(Parsed(GatewayConfig()));

  const WIREGUARD_PEER *peer = Peer(packed);
  EXPECT_EQ(static_cast<DWORD>(peer->Flags),
            static_cast<DWORD>(WIREGUARD_PEER_HAS_PUBLIC_KEY | WIREGUARD_PEER_HAS_ENDPOINT |
                               WIREGUARD_PEER_HAS_PERSISTENT_KEEPALIVE | WIREGUARD_PEER_REPLACE_ALLOWED_IPS));
  EXPECT_EQ(peer->Reserved, 0u);
  for (size_t i = 0; i < WIREGUARD_KEY_LENGTH; i++) {
    EXPECT_EQ(peer->PublicKey[i], i);
  }
  EXPECT_EQ(peer->PersistentKeepalive, 25);
  EXPECT_EQ(peer->Endpoint.si_family, AF_INET);
  EXPECT_EQ(ntohs(peer->Endpoint.Ipv4.sin_port), 56666);
  EXPECT_EQ(reinterpret_cast<const BYTE *>(&peer->Endpoint.Ipv4.sin_addr)[3], 23);

  ASSERT_EQ(peer->AllowedIPsCount, 2u);
  const WIREGUARD_ALLOWED_IP *allowed = AllowedIps(packed);
  EXPECT_EQ(allowed[0].AddressFamily, AF_INET);
  EXPECT_EQ(allowed[0].Cidr, 3);
  EXPECT_EQ(allowed[1].AddressFamily, AF_INET6);
  EXPECT_EQ(allowed[1].Cidr, 1);
}

TEST(PackPeerReplacementTest, LeavesNoStrayBytesAroundAnAllowedIp) {
  const std::vector<BYTE> packed = PackPeerReplacement(Parsed(GatewayConfig()));

  // The first entry is IPv4: the rest of its address, and what follows the prefix length, stay zero.
  const BYTE *entry = reinterpret_cast<const BYTE *>(AllowedIps(packed));
  for (size_t i = sizeof(IN_ADDR); i < sizeof(IN6_ADDR); i++) {
    EXPECT_EQ(entry[i], 0) << i;
  }
  for (size_t i = offsetof(WIREGUARD_ALLOWED_IP, Cidr) + 1; i < sizeof(WIREGUARD_ALLOWED_IP); i++) {
    EXPECT_EQ(entry[i], 0) << i;
  }
}

TEST(PackPeerReplacementTest, FlagsOnlyWhatTheConfigSets) {
  const std::vector<BYTE> packed =
      PackPeerReplacement(Parsed(Config(std::string("PublicKey = ") + kGatewayKey + "\n")));

  EXPECT_EQ(static_cast<DWORD>(Peer(packed)->Flags),
            static_cast<DWORD>(WIREGUARD_PEER_HAS_PUBLIC_KEY | WIREGUARD_PEER_REPLACE_ALLOWED_IPS));
  EXPECT_EQ(Peer(packed)->AllowedIPsCount, 0u);
}

TEST(PackPeerReplacementTest, CarriesThePresharedKey) {
  const std::vector<BYTE> packed = PackPeerReplacement(
      Parsed(Config(std::string("PublicKey = ") + kGatewayKey + "\nPresharedKey = " + kOtherKey + "\n")));

  EXPECT_NE(static_cast<DWORD>(Peer(packed)->Flags) & WIREGUARD_PEER_HAS_PRESHARED_KEY, 0u);
  EXPECT_EQ(Peer(packed)->PresharedKey[0], 0x20);
  EXPECT_EQ(Peer(packed)->PresharedKey[31], 0x3f);
}

// A driver that records what it is asked, in place of wireguard.dll.
struct FakeDriver {
  static inline std::wstring opened;
  static inline int open_calls = 0;
  static inline int close_calls = 0;
  static inline DWORD open_error = 0;
  static inline DWORD set_error = 0;
  static inline std::vector<BYTE> configured;

  static void Reset() {
    opened.clear();
    open_calls = 0;
    close_calls = 0;
    open_error = 0;
    set_error = 0;
    configured.clear();
  }

  static WIREGUARD_ADAPTER_HANDLE WINAPI Open(LPCWSTR name) {
    open_calls++;
    opened = name;
    if (open_error != 0) {
      SetLastError(open_error);
      return nullptr;
    }
    return reinterpret_cast<WIREGUARD_ADAPTER_HANDLE>(&open_calls);
  }

  static void WINAPI Close(WIREGUARD_ADAPTER_HANDLE) { close_calls++; }

  static BOOL WINAPI Get(WIREGUARD_ADAPTER_HANDLE, WIREGUARD_INTERFACE *, DWORD *) { return FALSE; }

  static BOOL WINAPI Set(WIREGUARD_ADAPTER_HANDLE, const WIREGUARD_INTERFACE *config, DWORD bytes) {
    const BYTE *begin = reinterpret_cast<const BYTE *>(config);
    configured.assign(begin, begin + bytes);
    if (set_error != 0) {
      SetLastError(set_error);
      return FALSE;
    }
    return TRUE;
  }

  static const DriverApi *Api() {
    static const DriverApi api{&Open, &Close, &Get, &Set};
    return &api;
  }
};

class ReplaceTunnelPeerTest : public ::testing::Test {
 protected:
  void SetUp() override { FakeDriver::Reset(); }
};

TEST_F(ReplaceTunnelPeerTest, GivesTheRunningAdapterTheNewPeer) {
  const PeerSwapResult result = ReplaceTunnelPeer(Running(), GatewayConfig(), FakeDriver::Api());

  EXPECT_EQ(result.status, PeerSwapStatus::kSwapped) << result.error;
  EXPECT_EQ(FakeDriver::opened, L"wg_conf1A2B.tmp");
  EXPECT_EQ(FakeDriver::configured, PackPeerReplacement(Parsed(GatewayConfig())));
  EXPECT_EQ(FakeDriver::close_calls, 1);
}

TEST_F(ReplaceTunnelPeerTest, MovesToAnotherGatewayOnTheSameInterface) {
  const std::string other_gateway = Config(OtherGatewayPeer());

  const PeerSwapResult result = ReplaceTunnelPeer(Running(), other_gateway, FakeDriver::Api());

  EXPECT_EQ(result.status, PeerSwapStatus::kSwapped) << result.error;
  EXPECT_EQ(FakeDriver::configured, PackPeerReplacement(Parsed(other_gateway)));
}

TEST_F(ReplaceTunnelPeerTest, LeavesATunnelAloneWhoseInterfaceTheNewConfigChanges) {
  const PeerSwapResult result =
      ReplaceTunnelPeer(Running(), ConfigAt("10.181.0.9", OtherGatewayPeer()), FakeDriver::Api());

  EXPECT_EQ(result.status, PeerSwapStatus::kOtherInterface);
  EXPECT_EQ(FakeDriver::open_calls, 0);
}

TEST_F(ReplaceTunnelPeerTest, HasNoTunnelWithoutAnAdapterName) {
  const PeerSwapResult result = ReplaceTunnelPeer(RunningTunnel{}, GatewayConfig(), FakeDriver::Api());

  EXPECT_EQ(result.status, PeerSwapStatus::kNoTunnel);
  EXPECT_EQ(FakeDriver::open_calls, 0);
}

TEST_F(ReplaceTunnelPeerTest, HasNoTunnelWhenTheAdapterIsGone) {
  // wireguard.dll 0.10 answers ERROR_NOT_FOUND for a name no adapter has.
  for (const DWORD gone : {ERROR_NOT_FOUND, ERROR_FILE_NOT_FOUND, ERROR_PATH_NOT_FOUND}) {
    FakeDriver::Reset();
    FakeDriver::open_error = gone;

    const PeerSwapResult result = ReplaceTunnelPeer(Running(), GatewayConfig(), FakeDriver::Api());

    EXPECT_EQ(result.status, PeerSwapStatus::kNoTunnel) << gone;
    EXPECT_TRUE(FakeDriver::configured.empty());
    EXPECT_EQ(FakeDriver::close_calls, 0);
  }
}

TEST_F(ReplaceTunnelPeerTest, FailsWhenTheAdapterCannotBeOpened) {
  FakeDriver::open_error = ERROR_ACCESS_DENIED;

  const PeerSwapResult result = ReplaceTunnelPeer(Running(), GatewayConfig(), FakeDriver::Api());

  EXPECT_EQ(result.status, PeerSwapStatus::kFailed);
  EXPECT_NE(result.error.find(std::to_string(ERROR_ACCESS_DENIED)), std::string::npos) << result.error;
}

TEST_F(ReplaceTunnelPeerTest, FailsWhenTheDriverRefusesTheConfigurationAndStillClosesTheAdapter) {
  FakeDriver::set_error = ERROR_INVALID_PARAMETER;

  const PeerSwapResult result = ReplaceTunnelPeer(Running(), GatewayConfig(), FakeDriver::Api());

  EXPECT_EQ(result.status, PeerSwapStatus::kFailed);
  EXPECT_NE(result.error.find(std::to_string(ERROR_INVALID_PARAMETER)), std::string::npos) << result.error;
  EXPECT_EQ(FakeDriver::close_calls, 1);
}

TEST_F(ReplaceTunnelPeerTest, FailsOnAConfigItCannotReadBeforeTouchingTheAdapter) {
  const PeerSwapResult result = ReplaceTunnelPeer(Running(), "[Interface]\n", FakeDriver::Api());

  EXPECT_EQ(result.status, PeerSwapStatus::kFailed);
  EXPECT_NE(result.error.find("[Peer]"), std::string::npos) << result.error;
  EXPECT_EQ(FakeDriver::open_calls, 0);
}

TEST_F(ReplaceTunnelPeerTest, FailsWithoutTheDriverLibrary) {
  const PeerSwapResult result = ReplaceTunnelPeer(Running(), GatewayConfig(), nullptr);

  EXPECT_EQ(result.status, PeerSwapStatus::kFailed);
  EXPECT_FALSE(result.error.empty());
}

}  // namespace
}  // namespace wireguard_dart

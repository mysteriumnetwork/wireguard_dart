#ifndef WIREGUARD_DART_PEER_CONFIG_H
#define WIREGUARD_DART_PEER_CONFIG_H

#include <winsock2.h>
#include <ws2ipdef.h>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace wireguard_dart {

using WireGuardKey = std::array<BYTE, 32>;

struct AllowedIp {
  ADDRESS_FAMILY family;         // AF_INET or AF_INET6.
  std::array<BYTE, 16> address;  // Network order; the first four bytes for AF_INET.
  BYTE cidr;
};

// The [Peer] of a wg-quick configuration.
struct PeerConfig {
  WireGuardKey public_key;
  std::optional<WireGuardKey> preshared_key;
  std::optional<SOCKADDR_INET> endpoint;
  std::optional<WORD> persistent_keepalive;
  std::vector<AllowedIp> allowed_ips;
};

struct PeerConfigResult {
  bool ok;
  PeerConfig peer;    // Set when ok.
  std::string error;  // Set otherwise. Names the field, never its value.
};

// Reads the one [Peer] of `wg_quick_config`. The endpoint has to be an IP
// address: nothing here resolves names.
PeerConfigResult ParsePeerConfig(const std::string &wg_quick_config);

// The [Interface] of `wg_quick_config` without its private key, spelled so
// that two configurations with the same interface give the same text.
std::string InterfaceSettings(const std::string &wg_quick_config);

}  // namespace wireguard_dart

#endif  // WIREGUARD_DART_PEER_CONFIG_H

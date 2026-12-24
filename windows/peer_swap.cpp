#include "peer_swap.h"

#include <cstring>

namespace wireguard_dart {

namespace {
PeerSwapResult Failure(const std::string &what, DWORD error_code) {
  std::string message = what;
  if (error_code != 0) {
    message += " Windows Error Code: " + std::to_string(error_code) + ".";
  }
  return {PeerSwapStatus::kFailed, message};
}
}  // namespace

std::vector<BYTE> PackPeerReplacement(const PeerConfig &peer) {
  // Zeroed whole, padding included: later drivers read flags where this header has padding.
  WIREGUARD_INTERFACE packed_interface;
  std::memset(&packed_interface, 0, sizeof(packed_interface));
  packed_interface.Flags = WIREGUARD_INTERFACE_REPLACE_PEERS;
  packed_interface.PeersCount = 1;

  WIREGUARD_PEER packed_peer;
  std::memset(&packed_peer, 0, sizeof(packed_peer));
  DWORD flags = WIREGUARD_PEER_HAS_PUBLIC_KEY | WIREGUARD_PEER_REPLACE_ALLOWED_IPS;
  std::memcpy(packed_peer.PublicKey, peer.public_key.data(), peer.public_key.size());
  if (peer.preshared_key.has_value()) {
    flags |= WIREGUARD_PEER_HAS_PRESHARED_KEY;
    std::memcpy(packed_peer.PresharedKey, peer.preshared_key->data(), peer.preshared_key->size());
  }
  if (peer.endpoint.has_value()) {
    flags |= WIREGUARD_PEER_HAS_ENDPOINT;
    packed_peer.Endpoint = *peer.endpoint;
  }
  if (peer.persistent_keepalive.has_value()) {
    flags |= WIREGUARD_PEER_HAS_PERSISTENT_KEEPALIVE;
    packed_peer.PersistentKeepalive = *peer.persistent_keepalive;
  }
  packed_peer.Flags = static_cast<WIREGUARD_PEER_FLAG>(flags);
  packed_peer.AllowedIPsCount = static_cast<DWORD>(peer.allowed_ips.size());

  // The driver reads the interface, then the peer, then its allowed IPs.
  std::vector<BYTE> packed(sizeof(WIREGUARD_INTERFACE) + sizeof(WIREGUARD_PEER) +
                           peer.allowed_ips.size() * sizeof(WIREGUARD_ALLOWED_IP));
  BYTE *cursor = packed.data();
  std::memcpy(cursor, &packed_interface, sizeof(packed_interface));
  cursor += sizeof(packed_interface);
  std::memcpy(cursor, &packed_peer, sizeof(packed_peer));
  cursor += sizeof(packed_peer);
  for (const AllowedIp &allowed : peer.allowed_ips) {
    WIREGUARD_ALLOWED_IP packed_allowed;
    std::memset(&packed_allowed, 0, sizeof(packed_allowed));
    std::memcpy(&packed_allowed.Address, allowed.address.data(),
                allowed.family == AF_INET ? sizeof(packed_allowed.Address.V4) : sizeof(packed_allowed.Address.V6));
    packed_allowed.AddressFamily = allowed.family;
    packed_allowed.Cidr = allowed.cidr;
    std::memcpy(cursor, &packed_allowed, sizeof(packed_allowed));
    cursor += sizeof(packed_allowed);
  }
  return packed;
}

PeerSwapResult ReplaceTunnelPeer(const RunningTunnel &tunnel, const std::string &wg_quick_config,
                                 const DriverApi *driver) {
  // Set on connect or by setupTunnel for a running tunnel, and cleared on disconnect.
  if (tunnel.adapter_name.empty()) {
    return {PeerSwapStatus::kNoTunnel, ""};
  }

  const PeerConfigResult parsed = ParsePeerConfig(wg_quick_config);
  if (!parsed.ok) {
    return Failure(parsed.error, 0);
  }
  if (InterfaceSettings(wg_quick_config) != tunnel.interface_settings) {
    return {PeerSwapStatus::kOtherInterface, ""};
  }
  if (driver == nullptr) {
    return Failure("Could not load the WireGuard driver library.", 0);
  }

  WIREGUARD_ADAPTER_HANDLE adapter = driver->open_adapter(tunnel.adapter_name.c_str());
  if (adapter == nullptr) {
    const DWORD error_code = GetLastError();
    if (IsMissingAdapter(error_code)) {
      return {PeerSwapStatus::kNoTunnel, ""};
    }
    return Failure("Could not open the WireGuard adapter.", error_code);
  }

  const std::vector<BYTE> packed = PackPeerReplacement(parsed.peer);
  PeerSwapResult result{PeerSwapStatus::kSwapped, ""};
  if (!driver->set_configuration(adapter, reinterpret_cast<const WIREGUARD_INTERFACE *>(packed.data()),
                                 static_cast<DWORD>(packed.size()))) {
    result = Failure("The WireGuard driver refused the new peer.", GetLastError());
  }
  driver->close_adapter(adapter);
  return result;
}

}  // namespace wireguard_dart

#ifndef WIREGUARD_DART_PEER_SWAP_H
#define WIREGUARD_DART_PEER_SWAP_H

#include <string>
#include <vector>

#include "peer_config.h"
#include "wireguard_driver.h"

namespace wireguard_dart {

enum class PeerSwapStatus {
  kSwapped,
  kNoTunnel,        // Nothing is running to move.
  kOtherInterface,  // The new [Interface] differs, and a swap leaves it alone.
  kFailed,
};

// The tunnel connect() started.
struct RunningTunnel {
  std::wstring adapter_name;       // Empty when none runs.
  std::string interface_settings;  // InterfaceSettings() of what it started with.
};

struct PeerSwapResult {
  PeerSwapStatus status;
  std::string error;  // Set when status is kFailed.
};

// What WireGuardSetConfiguration takes to put `peer` in place of every peer.
// The interface's key and port are not named, so the driver keeps them.
std::vector<BYTE> PackPeerReplacement(const PeerConfig &peer);

// Gives the running adapter `adapter_name` the [Peer] of `wg_quick_config` in
// place of the one it has. The adapter stays up and its addresses, DNS and
// routes are not touched, so nothing leaves around the tunnel meanwhile.
PeerSwapResult ReplaceTunnelPeer(const RunningTunnel &tunnel, const std::string &wg_quick_config,
                                 const DriverApi *driver);

}  // namespace wireguard_dart

#endif  // WIREGUARD_DART_PEER_SWAP_H

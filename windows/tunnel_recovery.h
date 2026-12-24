#ifndef WIREGUARD_DART_TUNNEL_RECOVERY_H
#define WIREGUARD_DART_TUNNEL_RECOVERY_H

#include <functional>
#include <optional>
#include <string>

#include "peer_swap.h"

namespace wireguard_dart {

// What connect() registers the tunnel service to run.
std::wstring ServiceCommandLine(const std::wstring &service_executable, const std::wstring &config_file);

// The config file in a command ServiceCommandLine() built; empty when there is none.
std::wstring ConfigFileOfCommand(const std::wstring &command_line);

// The service names its adapter after the config file, without the extension.
std::wstring TunnelNameOf(const std::wstring &config_file);

using ReadFileFn = std::function<std::optional<std::string>(const std::wstring &path)>;

// The tunnel a service started from `command_line` runs, from the config file connect() gave it,
// so an app started after the connect can switch it. Empty when the file cannot be read.
RunningTunnel RecoverRunningTunnel(const std::wstring &command_line, const ReadFileFn &read_file);

// The whole file, or nothing when it cannot be read.
std::optional<std::string> ReadWholeFile(const std::wstring &path);

}  // namespace wireguard_dart

#endif  // WIREGUARD_DART_TUNNEL_RECOVERY_H

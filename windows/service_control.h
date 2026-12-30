#ifndef WIREGUARD_DART_SERVICE_CONTROL_H
#define WIREGUARD_DART_SERVICE_CONTROL_H

#include <exception>
#include <string>

#include "connection_status.h"

namespace wireguard_dart {

struct CreateArgs {
  std::wstring description, executable_and_args, dependencies;
};

// Keeps the Windows error code of the failed call: GetLastError() can change before the catch.
class ServiceControlException : public std::exception {
 public:
  ServiceControlException(const std::string &msg, DWORD errc, bool starting = false);

  // The reason with the code. Const, so a catch of std::exception reaches it rather than the base "unknown".
  const char *what() const noexcept override { return message_.c_str(); }
  const std::string &reason() const noexcept { return reason_; }
  DWORD error_code() const noexcept { return error_code_; }
  // The service refused a stop because it is still starting.
  bool refused_starting() const noexcept { return refused_starting_; }

 private:
  std::string reason_;
  DWORD error_code_;
  bool refused_starting_;
  std::string message_;
};

class ServiceControl {
 public:
  static constexpr DWORD kStopTimeoutMs = 15000;
  static constexpr DWORD kStopPollMs = 1000;

  const std::wstring service_name_;

  ServiceControl(const std::wstring service_name) : service_name_(service_name) {}

  void Create(CreateArgs args);
  // Restarts an instance that is still up, since it keeps the config it started with.
  void Start();
  // Sends no stop when less than min_stop_ms of timeout_ms is left for it. A service that is still starting refuses it,
  // and gets it again until then.
  void Stop(DWORD timeout_ms = kStopTimeoutMs, DWORD poll_ms = kStopPollMs, DWORD min_stop_ms = 0);
  void Disable();
  ConnectionStatus Status();

 private:
  bool TryStart();
  void SendStop(DWORD timeout_ms, DWORD poll_ms, DWORD min_stop_ms);
  void StopForRestart(DWORD restart_began);
};

}  // namespace wireguard_dart

#endif

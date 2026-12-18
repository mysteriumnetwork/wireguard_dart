#include "service_control.h"

#include <windows.h>

#include <stdexcept>
#include <string>

#include "utils.h"

namespace wireguard_dart {

namespace {

// The platform thread, which also runs Dart, blocks meanwhile; Windows marks the window hung at 5 s.
constexpr DWORD kRestartTimeoutMs = 4000;
constexpr DWORD kRestartPollMs = 100;

// Reason first: analytics keep only the start of the message.
std::string NotRestarted(const std::string &reason) {
  return reason + ", so the tunnel service could not be restarted with the new config";
}

}  // namespace

class ServiceControlException : public std::exception {
 private:
  std::string message_;

 public:
  explicit ServiceControlException(const std::string &msg) : message_(msg) {}
  ServiceControlException(const std::string &msg, unsigned long errc) : message_(ErrorWithCode(msg.c_str(), errc)) {}
  // Const, so a catch of std::exception reaches it rather than the base "unknown".
  const char *what() const noexcept override { return message_.c_str(); }
};

void ServiceControl::Create(CreateArgs args) {
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    throw ServiceControlException("Failed to open service manager", GetLastError());
  }

  // Attempt to open and re-configure existing service by name.
  // Otherwise create a new one.
  SC_HANDLE service = OpenService(service_manager, &service_name_[0], SERVICE_ALL_ACCESS);
  if (service == NULL) {
    // Create a new service
    service = CreateService(service_manager,                   // SCM database
                            &service_name_[0],                 // name of service
                            &service_name_[0],                 // service name to display
                            SERVICE_ALL_ACCESS,                // desired access
                            SERVICE_WIN32_OWN_PROCESS,         // service type
                            SERVICE_DEMAND_START,              // start type
                            SERVICE_ERROR_NORMAL,              // error control type
                            args.executable_and_args.c_str(),  // path to service's binary
                            NULL,                              // no load ordering group
                            NULL,                              // no tag identifier
                            args.dependencies.c_str(),
                            NULL,  // LocalSystem account
                            NULL);
    if (service == NULL) {
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to create the service", GetLastError());
    }
  } else {
    // Attempt to re-configure existing service
    if (!ChangeServiceConfig(service, SERVICE_WIN32_OWN_PROCESS, SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL,
                             args.executable_and_args.c_str(), NULL, NULL, args.dependencies.c_str(), NULL, NULL,
                             &service_name_[0])) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to re-configure the service", GetLastError());
    }
  }

  auto sid_type = SERVICE_SID_TYPE_UNRESTRICTED;
  if (!ChangeServiceConfig2(service, SERVICE_CONFIG_SERVICE_SID_INFO, &sid_type)) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to configure servivce SID type", GetLastError());
  }

  SERVICE_DESCRIPTION description = {&args.description[0]};
  if (!ChangeServiceConfig2(service, SERVICE_CONFIG_DESCRIPTION, &description)) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to configure service description", GetLastError());
  }

  CloseServiceHandle(service);
  CloseServiceHandle(service_manager);
}

void ServiceControl::Start() {
  const DWORD restart_began = GetTickCount();
  StopForRestart(restart_began);
  if (TryStart()) {
    return;
  }
  // Started again after the stop above, so stop it once more and retry.
  StopForRestart(restart_began);
  if (!TryStart()) {
    SetLastError(ERROR_SERVICE_ALREADY_RUNNING);
    throw ServiceControlException(
        NotRestarted(ErrorWithCode("Already running after the stop", ERROR_SERVICE_ALREADY_RUNNING)));
  }
}

// False when an instance is already running; throws on any other failure.
bool ServiceControl::TryStart() {
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    throw ServiceControlException("Failed to open service manager", GetLastError());
  }

  SC_HANDLE service = OpenService(service_manager, this->service_name_.c_str(), SC_MANAGER_ALL_ACCESS);
  if (service == NULL) {
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to start: service does not exist");
  }

  if (!StartService(service, 0, NULL)) {
    const DWORD error_code = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    if (error_code == ERROR_SERVICE_ALREADY_RUNNING) {
      return false;
    }
    throw ServiceControlException("Failed to start the service", error_code);
  }

  CloseServiceHandle(service);
  CloseServiceHandle(service_manager);
  return true;
}

// Stops the instance still up, within kRestartTimeoutMs of restart_began.
void ServiceControl::StopForRestart(DWORD restart_began) {
  try {
    // A service still starting may not take a stop yet, so let it finish first.
    while (Status() == ConnectionStatus::connecting) {
      if (GetTickCount() - restart_began > kRestartTimeoutMs) {
        SetLastError(ERROR_TIMEOUT);
        throw ServiceControlException("Service still starting when the wait timed out");
      }
      Sleep(kRestartPollMs);
    }
    const DWORD elapsed = GetTickCount() - restart_began;
    Stop(elapsed < kRestartTimeoutMs ? kRestartTimeoutMs - elapsed : 0, kRestartPollMs);
  } catch (const std::exception &e) {
    throw ServiceControlException(NotRestarted(e.what()));
  }
}

void ServiceControl::Stop(DWORD timeout_ms, DWORD poll_ms) {
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    throw ServiceControlException("Failed to open service manager", GetLastError());
  }

  SC_HANDLE service = OpenService(service_manager, &service_name_[0], SERVICE_STOP | SERVICE_QUERY_STATUS);
  if (service == NULL) {
    CloseServiceHandle(service_manager);
    return;
  }

  SERVICE_STATUS_PROCESS service_status;
  DWORD service_status_bytes_needed;
  if (!QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, (LPBYTE)&service_status, sizeof(SERVICE_STATUS_PROCESS),
                            &service_status_bytes_needed)) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to query service status", GetLastError());
  }
  if (service_status.dwCurrentState == SERVICE_STOPPED) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    return;
  }

  DWORD start_time = GetTickCount();
  while (service_status.dwCurrentState == SERVICE_STOP_PENDING) {
    // Sometimes dwWaitHint gives unreasonably large values (e.g. 120s), thus just checking every poll_ms.
    // Original logic:
    // wait_time = service_status.dwWaitHint / 10;
    // if (wait_time < 1000)
    //   wait_time = 1000;
    // else if (wait_time > 10000)
    //   wait_time = 10000;
    Sleep(poll_ms);

    if (!QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, (LPBYTE)&service_status, sizeof(SERVICE_STATUS_PROCESS),
                              &service_status_bytes_needed)) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to query service status when stop pending", GetLastError());
    }

    if (service_status.dwCurrentState == SERVICE_STOPPED) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      return;
    }

    if (GetTickCount() - start_time > timeout_ms) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      SetLastError(ERROR_TIMEOUT);
      throw ServiceControlException("Service still stopping when the wait timed out");
    }
  }
  if (!ControlService(service, SERVICE_CONTROL_STOP, (LPSERVICE_STATUS)&service_status)) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Stop service command failed", GetLastError());
  }

  while (service_status.dwCurrentState != SERVICE_STOPPED) {
    // Sometimes dwWaitHint gives unreasonably large values (e.g. 120s), thus just checking every poll_ms.
    // Original logic:
    // Sleep(service_status.dwWaitHint);
    Sleep(poll_ms);

    if (!QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, (LPBYTE)&service_status, sizeof(SERVICE_STATUS_PROCESS),
                              &service_status_bytes_needed)) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to query service status after issuing stop command", GetLastError());
    }

    if (service_status.dwCurrentState == SERVICE_STOPPED) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      return;
    }

    if (GetTickCount() - start_time > timeout_ms) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      SetLastError(ERROR_TIMEOUT);
      throw ServiceControlException("Service still stopping when the wait timed out");
    }
  }

  CloseServiceHandle(service);
  CloseServiceHandle(service_manager);
}

void ServiceControl::Disable() {
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    throw ServiceControlException("Failed to open service manager", GetLastError());
  }

  SC_HANDLE service = OpenService(service_manager, &service_name_[0], SERVICE_CHANGE_CONFIG);
  if (service == NULL) {
    CloseServiceHandle(service_manager);
    return;
  }

  auto service_start_type = SERVICE_DISABLED;
  if (!ChangeServiceConfig(service, SERVICE_NO_CHANGE, service_start_type, SERVICE_NO_CHANGE, NULL, NULL, NULL, NULL,
                           NULL, NULL, NULL)) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to disable service", GetLastError());
  }
}

ConnectionStatus ServiceControl::Status() {
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    throw ServiceControlException("Failed to open service manager", GetLastError());
  }

  SC_HANDLE service = OpenService(service_manager, &service_name_[0], SERVICE_QUERY_STATUS);
  if (service == NULL) {
    CloseServiceHandle(service_manager);
    return ConnectionStatus::disconnected;
  }

  SERVICE_STATUS_PROCESS service_status;
  DWORD service_status_bytes_needed;
  if (!QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, (LPBYTE)&service_status, sizeof(SERVICE_STATUS_PROCESS),
                            &service_status_bytes_needed)) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to query service status", GetLastError());
  }

  ConnectionStatus status = ConnectionStatusFromWinSvcState(service_status.dwCurrentState);

  CloseServiceHandle(service);
  CloseServiceHandle(service_manager);
  return status;
}

}  // namespace wireguard_dart

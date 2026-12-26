#include "service_control.h"

#include <windows.h>

#include <string>

#include "utils.h"

namespace wireguard_dart {

namespace {

// The platform thread, which also runs Dart, blocks meanwhile; Windows marks the window hung at 5 s.
constexpr DWORD kRestartTimeoutMs = 4000;
// When a service that is still starting is sent the stop anyway.
constexpr DWORD kStartWaitMs = 2000;
// A stop with less left is not sent: it would take the tunnel down and still fail the connect.
constexpr DWORD kMinStopMs = 500;
constexpr DWORD kRestartPollMs = 100;
// A refused stop is not repeated past this. One more poll of slack, as Sleep() overshoots.
constexpr DWORD kStopRetryMs = kRestartTimeoutMs - kMinStopMs - 2 * kRestartPollMs;
static_assert(kStartWaitMs < kStopRetryMs);

// Reason first: analytics keep only the start of the message.
std::string NotRestarted(const std::string &reason) {
  return reason + ", so the tunnel service could not be restarted with the new config";
}

// The service does not take a stop in its current state, as opposed to one that failed or went unanswered.
bool StopRefused(DWORD error_code) {
  return error_code == ERROR_INVALID_SERVICE_CONTROL || error_code == ERROR_SERVICE_CANNOT_ACCEPT_CTRL;
}

}  // namespace

ServiceControlException::ServiceControlException(const std::string &msg, DWORD errc, bool starting)
    : reason_(msg), error_code_(errc), refused_starting_(starting), message_(ErrorWithCode(msg.c_str(), errc)) {}

void ServiceControl::Create(CreateArgs args) {
  const DWORD create_began = GetTickCount();
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    const DWORD error_code = GetLastError();
    throw ServiceControlException("Failed to open service manager", error_code);
  }

  // Attempt to open and re-configure existing service by name.
  // Otherwise create a new one.
  SC_HANDLE service = OpenService(service_manager, &service_name_[0], SERVICE_ALL_ACCESS);
  if (service != NULL && !ChangeServiceConfig(service, SERVICE_WIN32_OWN_PROCESS, SERVICE_DEMAND_START,
                                              SERVICE_ERROR_NORMAL, args.executable_and_args.c_str(), NULL, NULL,
                                              args.dependencies.c_str(), NULL, NULL, &service_name_[0])) {
    const DWORD error_code = GetLastError();
    // SCM still lists the service but its registry key is gone (2), or an earlier connect deleted it (1072).
    if (error_code != ERROR_FILE_NOT_FOUND && error_code != ERROR_SERVICE_MARKED_FOR_DELETE) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to re-configure the service", error_code);
    }
    try {
      // A running service is only removed once it stops.
      StopForRestart(create_began);
    } catch (...) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw;
    }
    const DWORD delete_error = DeleteService(service) ? ERROR_SUCCESS : GetLastError();
    CloseServiceHandle(service);
    service = NULL;
    if (delete_error != ERROR_SUCCESS && delete_error != ERROR_SERVICE_MARKED_FOR_DELETE) {
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to delete the service its registry key is gone from", delete_error);
    }
  }

  if (service == NULL) {
    // Another handle, such as the status observer's, keeps a deleted service until it is closed.
    for (;;) {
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
      if (service != NULL || GetLastError() != ERROR_SERVICE_MARKED_FOR_DELETE ||
          GetTickCount() - create_began >= kRestartTimeoutMs) {
        break;
      }
      Sleep(kRestartPollMs);
    }
    if (service == NULL) {
      const DWORD error_code = GetLastError();
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to create the service", error_code);
    }
  }

  auto sid_type = SERVICE_SID_TYPE_UNRESTRICTED;
  if (!ChangeServiceConfig2(service, SERVICE_CONFIG_SERVICE_SID_INFO, &sid_type)) {
    const DWORD error_code = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to configure servivce SID type", error_code);
  }

  SERVICE_DESCRIPTION description = {&args.description[0]};
  if (!ChangeServiceConfig2(service, SERVICE_CONFIG_DESCRIPTION, &description)) {
    const DWORD error_code = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to configure service description", error_code);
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
    throw ServiceControlException(NotRestarted("Already running after the stop"), ERROR_SERVICE_ALREADY_RUNNING);
  }
}

// False when an instance is already running; throws on any other failure.
bool ServiceControl::TryStart() {
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    const DWORD error_code = GetLastError();
    throw ServiceControlException("Failed to open service manager", error_code);
  }

  SC_HANDLE service = OpenService(service_manager, this->service_name_.c_str(), SC_MANAGER_ALL_ACCESS);
  if (service == NULL) {
    const DWORD error_code = GetLastError();
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to start: service does not exist", error_code);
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
  for (;;) {
    try {
      // A service still starting may refuse a stop, so let it finish first. A stuck one is sent the stop anyway.
      while (Status() == ConnectionStatus::connecting && GetTickCount() - restart_began < kStartWaitMs) {
        Sleep(kRestartPollMs);
      }
      const DWORD elapsed = GetTickCount() - restart_began;
      Stop(elapsed < kRestartTimeoutMs ? kRestartTimeoutMs - elapsed : 0, kRestartPollMs, kMinStopMs);
      return;
    } catch (const ServiceControlException &e) {
      // A service that refused because it is starting, perhaps only since the wait above, may accept the stop later.
      if (!e.refused_starting() || GetTickCount() - restart_began >= kStopRetryMs) {
        throw ServiceControlException(NotRestarted(e.reason()), e.error_code());
      }
    }
    Sleep(kRestartPollMs);
  }
}

void ServiceControl::Stop(DWORD timeout_ms, DWORD poll_ms, DWORD min_stop_ms) {
  const DWORD start_time = GetTickCount();
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    const DWORD error_code = GetLastError();
    throw ServiceControlException("Failed to open service manager", error_code);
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
    const DWORD error_code = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to query service status", error_code);
  }
  if (service_status.dwCurrentState == SERVICE_STOPPED) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    return;
  }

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
      const DWORD error_code = GetLastError();
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to query service status when stop pending", error_code);
    }

    if (service_status.dwCurrentState == SERVICE_STOPPED) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      return;
    }

    if (GetTickCount() - start_time > timeout_ms) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Service still stopping when the wait timed out", ERROR_TIMEOUT);
    }
  }

  if (GetTickCount() - start_time + min_stop_ms > timeout_ms) {
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Too little time left to stop the service", ERROR_TIMEOUT);
  }
  if (!ControlService(service, SERVICE_CONTROL_STOP, (LPSERVICE_STATUS)&service_status)) {
    const DWORD error_code = GetLastError();
    if (error_code == ERROR_SERVICE_NOT_ACTIVE) {
      service_status.dwCurrentState = SERVICE_STOPPED;
    }
    // A refusal fills in the current state: the service may be stopping by itself since the query above.
    const DWORD state = service_status.dwCurrentState;
    if (state != SERVICE_STOPPED && state != SERVICE_STOP_PENDING) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      const bool refused_starting = state == SERVICE_START_PENDING && StopRefused(error_code);
      throw ServiceControlException(
          refused_starting ? "Service still starting and refused the stop" : "Stop service command failed", error_code,
          refused_starting);
    }
  }

  while (service_status.dwCurrentState != SERVICE_STOPPED) {
    // Sometimes dwWaitHint gives unreasonably large values (e.g. 120s), thus just checking every poll_ms.
    // Original logic:
    // Sleep(service_status.dwWaitHint);
    Sleep(poll_ms);

    if (!QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, (LPBYTE)&service_status, sizeof(SERVICE_STATUS_PROCESS),
                              &service_status_bytes_needed)) {
      const DWORD error_code = GetLastError();
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Failed to query service status after issuing stop command", error_code);
    }

    if (service_status.dwCurrentState == SERVICE_STOPPED) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      return;
    }

    if (GetTickCount() - start_time > timeout_ms) {
      CloseServiceHandle(service);
      CloseServiceHandle(service_manager);
      throw ServiceControlException("Service still stopping when the wait timed out", ERROR_TIMEOUT);
    }
  }

  CloseServiceHandle(service);
  CloseServiceHandle(service_manager);
}

void ServiceControl::Disable() {
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    const DWORD error_code = GetLastError();
    throw ServiceControlException("Failed to open service manager", error_code);
  }

  SC_HANDLE service = OpenService(service_manager, &service_name_[0], SERVICE_CHANGE_CONFIG);
  if (service == NULL) {
    CloseServiceHandle(service_manager);
    return;
  }

  auto service_start_type = SERVICE_DISABLED;
  if (!ChangeServiceConfig(service, SERVICE_NO_CHANGE, service_start_type, SERVICE_NO_CHANGE, NULL, NULL, NULL, NULL,
                           NULL, NULL, NULL)) {
    const DWORD error_code = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to disable service", error_code);
  }
}

ConnectionStatus ServiceControl::Status() {
  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    const DWORD error_code = GetLastError();
    throw ServiceControlException("Failed to open service manager", error_code);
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
    const DWORD error_code = GetLastError();
    CloseServiceHandle(service);
    CloseServiceHandle(service_manager);
    throw ServiceControlException("Failed to query service status", error_code);
  }

  ConnectionStatus status = ConnectionStatusFromWinSvcState(service_status.dwCurrentState);

  CloseServiceHandle(service);
  CloseServiceHandle(service_manager);
  return status;
}

}  // namespace wireguard_dart

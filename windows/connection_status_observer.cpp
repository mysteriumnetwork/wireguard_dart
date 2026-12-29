#include "connection_status_observer.h"

#include <winsvc.h>

#include <iostream>
#include <thread>

#include "connection_status.h"
namespace wireguard_dart {

namespace {
// Why a service stopped by itself, empty if it was told to.
std::string FailureOf(const SERVICE_STATUS_PROCESS& status) {
  if (status.dwWin32ExitCode == NO_ERROR) {
    return "";
  }
  if (status.dwWin32ExitCode == ERROR_SERVICE_SPECIFIC_ERROR) {
    return "The tunnel service stopped with its own error " + std::to_string(status.dwServiceSpecificExitCode);
  }
  return "The tunnel service stopped with Windows error " + std::to_string(status.dwWin32ExitCode);
}
}  // namespace

ConnectionStatusObserver::ConnectionStatusObserver() {}

ConnectionStatusObserver::~ConnectionStatusObserver() { Shutdown(); }

void ConnectionStatusObserver::StartObserving(std::wstring service_name) {
  if (m_running.load() == true) {
    return;
  }

  if (!service_name.empty()) {
    m_service_name = service_name;
  }

  if (m_service_name.empty()) {
    std::cerr << "Service name is empty" << std::endl;
    return;
  }

  SC_HANDLE service_manager = OpenSCManager(NULL, NULL, SC_MANAGER_ALL_ACCESS);
  if (service_manager == NULL) {
    std::cerr << "Failed to open service manager: " << GetLastError() << std::endl;
    return;
  }
  SC_HANDLE service = OpenService(service_manager, &m_service_name[0], SERVICE_QUERY_STATUS | SERVICE_INTERROGATE);
  if (service == NULL) {
    std::cerr << "Failed to open service: " << GetLastError() << std::endl;
    CloseServiceHandle(service_manager);
    return;
  }

  // One that ended on its own, as when its service was deleted, must be joined before it is replaced.
  StopObserving();
  m_running.store(true);
  m_watch_thread_stop.store(false);
  watch_thread = std::thread(&ConnectionStatusObserver::StartObservingThreadProc, this, service_manager, service);
}

void ConnectionStatusObserver::StopObserving() {
  m_watch_thread_stop.store(true);
  if (watch_thread.joinable()) {
    watch_thread.join();
  }
}

void ConnectionStatusObserver::Shutdown() {
  StopObserving();
  m_running.store(false);
}

void ConnectionStatusObserver::StartObservingThreadProc(SC_HANDLE service_manager, SC_HANDLE service) {
  m_seen_up = false;
  SERVICE_NOTIFY s_notify = {0};
  s_notify.dwVersion = SERVICE_NOTIFY_STATUS_CHANGE;
  s_notify.pfnNotifyCallback = &ServiceNotifyCallback;
  s_notify.pContext = static_cast<void*>(this);
  while (!m_watch_thread_stop.load()) {
    // Delete pending wakes the loop to let go of a deleted service, which then can be created again.
    const DWORD result =
        NotifyServiceStatusChange(service,
                                  SERVICE_NOTIFY_RUNNING | SERVICE_NOTIFY_START_PENDING | SERVICE_NOTIFY_STOPPED |
                                      SERVICE_NOTIFY_STOP_PENDING | SERVICE_NOTIFY_DELETE_PENDING,
                                  &s_notify);
    if (result == ERROR_SUCCESS) {
      ::SleepEx(INFINITE, true);
    } else {
      std::cerr << "Failed to notify service status change: " << result << std::endl;
      break;
    }
  }
  // Cleared first: once the handle closes, connect can recreate the service and restart the observer.
  m_running.store(false);
  CloseServiceHandle(service);
  CloseServiceHandle(service_manager);
}

void CALLBACK ConnectionStatusObserver::ServiceNotifyCallback(void* ptr) {
  SERVICE_NOTIFY* serviceNotify = static_cast<SERVICE_NOTIFY*>(ptr);
  ConnectionStatusObserver* instance = static_cast<ConnectionStatusObserver*>(serviceNotify->pContext);

  if (!instance || serviceNotify->dwNotificationStatus != ERROR_SUCCESS) {
    std::cerr << "Service notification failed: " << serviceNotify->dwNotificationStatus << std::endl;
    return;
  }

  auto service_status = &serviceNotify->ServiceStatus;
  auto status = ConnectionStatusFromWinSvcState(service_status->dwCurrentState);

  // Windows remembers how a service ended, so the first look can find a failure from before, or that a new service
  // has not been started yet.
  const std::string failure =
      status == ConnectionStatus::disconnected && instance->m_seen_up ? FailureOf(*service_status) : "";
  instance->m_seen_up = status != ConnectionStatus::disconnected;

  if (instance->sink_) {
    if (!failure.empty()) {
      instance->sink_->Error("SERVICE_FAILED", failure);
    }
    instance->sink_->Success(flutter::EncodableValue(ConnectionStatusToString(status)));
  }
}

std::unique_ptr<flutter::StreamHandlerError<flutter::EncodableValue>> ConnectionStatusObserver::OnListenInternal(
    const flutter::EncodableValue* arguments, std::unique_ptr<flutter::EventSink<flutter::EncodableValue>>&& events) {
  sink_ = std::move(events);
  return nullptr;
}

std::unique_ptr<flutter::StreamHandlerError<flutter::EncodableValue>> ConnectionStatusObserver::OnCancelInternal(
    const flutter::EncodableValue* arguments) {
  if (sink_) {
    sink_.reset();
  }

  return nullptr;
}

}  // namespace wireguard_dart

// Throwaway check of the real ServiceControl::Create against a service whose registry key is gone.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <sstream>
#include <string>
#include <thread>

#include "service_control.h"

namespace wireguard_dart {
std::string ErrorWithCode(const char *msg, unsigned long error_code) {
  std::ostringstream builder;
  builder << msg << " (" << error_code << ")";
  return builder.str();
}
}  // namespace wireguard_dart

namespace {

using wireguard_dart::CreateArgs;
using wireguard_dart::ServiceControl;

int g_failures = 0;

void Check(bool ok, const char *what) {
  std::printf("  %s %s\n", ok ? "PASS" : "FAIL", what);
  if (!ok) ++g_failures;
}

CreateArgs Args() {
  CreateArgs args;
  args.description = L"create_test";
  args.executable_and_args = L"C:\\Windows\\System32\\cmd.exe /c exit 0";
  args.dependencies = L"Nsi";
  return args;
}

void DeleteKey(const wchar_t *name) {
  const std::wstring path = std::wstring(L"SYSTEM\\CurrentControlSet\\Services\\") + name;
  RegDeleteTreeW(HKEY_LOCAL_MACHINE, path.c_str());
  RegDeleteKeyW(HKEY_LOCAL_MACHINE, path.c_str());
}

bool Readable(const wchar_t *name) {
  SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  SC_HANDLE s = OpenServiceW(scm, name, SERVICE_QUERY_CONFIG);
  DWORD needed = 0;
  QueryServiceConfigW(s, nullptr, 0, &needed);
  const bool ok = s && GetLastError() == ERROR_INSUFFICIENT_BUFFER;
  if (s) CloseServiceHandle(s);
  CloseServiceHandle(scm);
  return ok;
}

void Remove(const wchar_t *name) {
  SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  SC_HANDLE s = OpenServiceW(scm, name, DELETE);
  if (s) {
    DeleteService(s);
    CloseServiceHandle(s);
  }
  CloseServiceHandle(scm);
}

bool CreateSucceeds(ServiceControl &control, DWORD *took_ms) {
  const DWORD began = GetTickCount();
  try {
    control.Create(Args());
    *took_ms = GetTickCount() - began;
    return true;
  } catch (const std::exception &e) {
    *took_ms = GetTickCount() - began;
    std::printf("  Create threw: %s\n", e.what());
    return false;
  }
}

// Same loop as ConnectionStatusObserver, which setupTunnel starts before any connect.
std::atomic<bool> g_watcher_done{false};
std::atomic<DWORD> g_watcher_status{0};

void CALLBACK OnNotify(void *ptr) {
  g_watcher_status = static_cast<SERVICE_NOTIFY *>(ptr)->dwNotificationStatus;
}

void Watch(SC_HANDLE service_manager, SC_HANDLE service) {
  SERVICE_NOTIFY notify = {0};
  notify.dwVersion = SERVICE_NOTIFY_STATUS_CHANGE;
  notify.pfnNotifyCallback = &OnNotify;
  for (;;) {
    const DWORD result = NotifyServiceStatusChange(
        service, SERVICE_NOTIFY_RUNNING | SERVICE_NOTIFY_START_PENDING | SERVICE_NOTIFY_STOPPED | SERVICE_NOTIFY_STOP_PENDING |
                     SERVICE_NOTIFY_DELETE_PENDING,
        &notify);
    if (result != ERROR_SUCCESS) {
      g_watcher_status = result;
      break;
    }
    SleepEx(INFINITE, TRUE);
  }
  CloseServiceHandle(service);
  CloseServiceHandle(service_manager);
  g_watcher_done = true;
}

void RecreatesAServiceWhoseKeyIsGone() {
  std::printf("\nrecreates a service whose registry key is gone\n");
  ServiceControl control(L"CreateTestA");
  DWORD took = 0;
  Check(CreateSucceeds(control, &took), "first Create");
  DeleteKey(L"CreateTestA");
  Check(!Readable(L"CreateTestA"), "service unreadable once its key is gone");
  Check(CreateSucceeds(control, &took), "Create on the keyless service");
  Check(Readable(L"CreateTestA"), "service readable again");
  Remove(L"CreateTestA");
}

void RecreatesItWhileTheObserverHoldsAHandle() {
  std::printf("\nrecreates it while a status observer holds a handle\n");
  ServiceControl control(L"CreateTestB");
  DWORD took = 0;
  Check(CreateSucceeds(control, &took), "first Create");
  DeleteKey(L"CreateTestB");
  SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  SC_HANDLE watched = OpenServiceW(scm, L"CreateTestB", SERVICE_QUERY_STATUS | SERVICE_INTERROGATE);
  Check(watched != nullptr, "observer opens the keyless service");
  std::thread watcher(Watch, scm, watched);
  Sleep(300);
  Check(!g_watcher_done, "observer still watching before Create");
  const bool created = CreateSucceeds(control, &took);
  std::printf("  Create took %lu ms\n", took);
  Check(created, "Create on the keyless service");
  Check(Readable(L"CreateTestB"), "service readable again");
  for (int i = 0; i < 50 && !g_watcher_done; ++i) Sleep(100);
  std::printf("  observer last status %lu\n", g_watcher_status.load());
  Check(g_watcher_done, "observer let go of the deleted service");
  if (g_watcher_done) {
    watcher.join();
  } else {
    watcher.detach();
  }
  Remove(L"CreateTestB");
}

}  // namespace

int main() {
  RecreatesAServiceWhoseKeyIsGone();
  RecreatesItWhileTheObserverHoldsAHandle();
  std::printf("\n%d failure(s)\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}

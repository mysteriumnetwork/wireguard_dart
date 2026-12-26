// Throwaway check of the real ServiceControl::Create against a service whose registry key is gone.
#include <windows.h>

#include <atomic>
#include <memory>
#include <cstdio>
#include <sstream>
#include <string>
#include <thread>

#include "connection_status_observer.h"
#include "service_control.h"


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

// Run with --service, this exe is a service that stays up until it is told to stop.
SERVICE_STATUS_HANDLE g_status_handle = nullptr;
HANDLE g_stop_event = nullptr;

void Report(DWORD state) {
  SERVICE_STATUS status = {SERVICE_WIN32_OWN_PROCESS, state, state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP : 0u};
  SetServiceStatus(g_status_handle, &status);
}

DWORD WINAPI OnControl(DWORD control, DWORD, void *, void *) {
  if (control == SERVICE_CONTROL_STOP) {
    Report(SERVICE_STOP_PENDING);
    SetEvent(g_stop_event);
  }
  return NO_ERROR;
}

void WINAPI ServiceMain(DWORD, wchar_t **) {
  g_status_handle = RegisterServiceCtrlHandlerExW(L"", &OnControl, nullptr);
  g_stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  Report(SERVICE_RUNNING);
  WaitForSingleObject(g_stop_event, INFINITE);
  Report(SERVICE_STOPPED);
}

std::wstring SelfAsService() {
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  return std::wstring(L"\"") + path + L"\" --service";
}

bool WaitForState(const wchar_t *name, DWORD state, DWORD ms) {
  SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  SC_HANDLE s = OpenServiceW(scm, name, SERVICE_QUERY_STATUS);
  SERVICE_STATUS status = {};
  bool reached = false;
  for (DWORD waited = 0; s && waited <= ms; waited += 100) {
    if (QueryServiceStatus(s, &status) && status.dwCurrentState == state) {
      reached = true;
      break;
    }
    Sleep(100);
  }
  if (s) CloseServiceHandle(s);
  CloseServiceHandle(scm);
  return reached;
}

class RecordingSink : public flutter::EventSink<flutter::EncodableValue> {
 public:
  std::atomic<int> events{0};

 protected:
  void SuccessInternal(const flutter::EncodableValue *) override { ++events; }
  void ErrorInternal(const std::string &, const std::string &, const flutter::EncodableValue *) override {}
  void EndOfStreamInternal() override {}
};

int EventsWithin(RecordingSink *sink, int before, DWORD ms) {
  for (DWORD waited = 0; sink->events == before && waited < ms; waited += 100) Sleep(100);
  return sink->events - before;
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

void TheObserverFollowsTheRecreatedService() {
  std::printf("\nthe status observer lets go of the deleted service and follows the new one\n");
  ServiceControl control(L"CreateTestB");
  DWORD took = 0;
  Check(CreateSucceeds(control, &took), "first Create");
  DeleteKey(L"CreateTestB");
  wireguard_dart::ConnectionStatusObserver observer;
  auto owned = std::make_unique<RecordingSink>();
  RecordingSink *sink = owned.get();
  observer.OnListen(nullptr, std::move(owned));
  observer.StartObserving(L"CreateTestB");  // as setupTunnel does
  Sleep(300);
  const bool created = CreateSucceeds(control, &took);
  std::printf("  Create took %lu ms\n", took);
  Check(created, "Create on the keyless service");
  Check(Readable(L"CreateTestB"), "service readable again");
  observer.StartObserving(L"");  // as connect does right after Create
  Sleep(300);
  int before = sink->events;
  SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  SC_HANDLE s = OpenServiceW(scm, L"CreateTestB", SERVICE_START);
  StartServiceW(s, 0, nullptr);
  CloseServiceHandle(s);
  CloseServiceHandle(scm);
  const int on_start = EventsWithin(sink, before, 2000);
  before = sink->events;
  Remove(L"CreateTestB");
  const int on_delete = EventsWithin(sink, before, 2000);
  std::printf("  events from the new service: %d on start, %d on delete\n", on_start, on_delete);
  Check(on_start + on_delete > 0, "observer watches the new service");
}

void RecreatesARunningServiceWhoseKeyIsGone() {
  std::printf("\nrecreates a running service whose registry key is gone\n");
  ServiceControl control(L"CreateTestC");
  CreateArgs args = Args();
  args.executable_and_args = SelfAsService();
  try {
    control.Create(args);
  } catch (const std::exception &e) {
    std::printf("  Create threw: %s\n", e.what());
  }
  SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  SC_HANDLE s = OpenServiceW(scm, L"CreateTestC", SERVICE_START);
  Check(StartServiceW(s, 0, nullptr) != FALSE, "service started");
  CloseServiceHandle(s);
  CloseServiceHandle(scm);
  Check(WaitForState(L"CreateTestC", SERVICE_RUNNING, 3000), "service running");
  DeleteKey(L"CreateTestC");
  const DWORD began = GetTickCount();
  bool created = true;
  try {
    control.Create(args);
  } catch (const std::exception &e) {
    created = false;
    std::printf("  Create threw: %s\n", e.what());
  }
  std::printf("  Create took %lu ms\n", GetTickCount() - began);
  Check(created, "Create on the running keyless service");
  Check(Readable(L"CreateTestC"), "service readable again");
  Remove(L"CreateTestC");
}

void RetriesAServiceAnEarlierAttemptLeftDeleted() {
  std::printf("\nretries a service an earlier attempt deleted while another handle holds it\n");
  ServiceControl control(L"CreateTestD");
  DWORD took = 0;
  Check(CreateSucceeds(control, &took), "first Create");
  DeleteKey(L"CreateTestD");
  SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  SC_HANDLE held = OpenServiceW(scm, L"CreateTestD", SERVICE_QUERY_STATUS);
  Check(!CreateSucceeds(control, &took), "Create fails while the handle is held");
  std::printf("  took %lu ms\n", took);
  std::thread release([&] {
    Sleep(500);
    CloseServiceHandle(held);
  });
  const bool created = CreateSucceeds(control, &took);
  release.join();
  CloseServiceHandle(scm);
  std::printf("  retry took %lu ms\n", took);
  Check(created, "retry once the handle is closed");
  Check(Readable(L"CreateTestD"), "service readable again");
  Remove(L"CreateTestD");
}

}  // namespace

int wmain(int argc, wchar_t **argv) {
  if (argc > 1 && std::wstring(argv[1]) == L"--service") {
    SERVICE_TABLE_ENTRYW table[] = {{const_cast<wchar_t *>(L""), &ServiceMain}, {nullptr, nullptr}};
    return StartServiceCtrlDispatcherW(table) ? 0 : 1;
  }
  setvbuf(stdout, nullptr, _IONBF, 0);
  RecreatesAServiceWhoseKeyIsGone();
  TheObserverFollowsTheRecreatedService();
  RecreatesARunningServiceWhoseKeyIsGone();
  RetriesAServiceAnEarlierAttemptLeftDeleted();
  std::printf("\n%d failure(s)\n", g_failures);
  return g_failures == 0 ? 0 : 1;
}

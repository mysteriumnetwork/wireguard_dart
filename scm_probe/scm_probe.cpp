// Throwaway probe: which service states make ChangeServiceConfig fail with error 2,
// and which recoveries work. Calls mirror ServiceControl::Create.
#include <windows.h>

#include <cstdio>
#include <string>

namespace {

const wchar_t kBin[] = L"C:\\Windows\\System32\\cmd.exe /c exit 0";
const wchar_t kDeps[] = L"Nsi\0TcpIp\0";  // the array's own terminator makes the double NUL
SC_HANDLE g_scm = nullptr;

void Print(const char *step, DWORD err) {
  if (err == 0) {
    std::printf("    %-58s ok\n", step);
  } else {
    std::printf("    %-58s FAILED %lu\n", step, err);
  }
}

DWORD ErrorOf(BOOL ok) { return ok ? 0 : GetLastError(); }

std::wstring KeyPath(const wchar_t *name) { return std::wstring(L"SYSTEM\\CurrentControlSet\\Services\\") + name; }

SC_HANDLE Create(const wchar_t *name, const wchar_t *deps, const char *label = "CreateService") {
  SC_HANDLE s = CreateServiceW(g_scm, name, name, SERVICE_ALL_ACCESS, SERVICE_WIN32_OWN_PROCESS,
                               SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, kBin, nullptr, nullptr, deps, nullptr,
                               nullptr);
  Print(label, s ? 0 : GetLastError());
  return s;
}

SC_HANDLE Open(const wchar_t *name) {
  SC_HANDLE s = OpenServiceW(g_scm, name, SERVICE_ALL_ACCESS);
  Print("OpenService", s ? 0 : GetLastError());
  return s;
}

DWORD Reconfigure(SC_HANDLE s, const wchar_t *name, const wchar_t *deps, const wchar_t *bin = kBin) {
  return ErrorOf(ChangeServiceConfigW(s, SERVICE_WIN32_OWN_PROCESS, SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL, bin,
                                      nullptr, nullptr, deps, nullptr, nullptr, name));
}

void ConfigTwo(SC_HANDLE s) {
  SERVICE_SID_INFO sid = {SERVICE_SID_TYPE_UNRESTRICTED};
  Print("ChangeServiceConfig2 SID type", ErrorOf(ChangeServiceConfig2W(s, SERVICE_CONFIG_SERVICE_SID_INFO, &sid)));
  wchar_t text[] = L"probe";
  SERVICE_DESCRIPTIONW description = {text};
  Print("ChangeServiceConfig2 description",
        ErrorOf(ChangeServiceConfig2W(s, SERVICE_CONFIG_DESCRIPTION, &description)));
}

void Start(SC_HANDLE s) { Print("StartService (cmd.exe never answers SCM)", ErrorOf(StartServiceW(s, 0, nullptr))); }

void DeleteKey(const wchar_t *name) {
  const std::wstring path = KeyPath(name);
  Print("RegDeleteTree on the service key", RegDeleteTreeW(HKEY_LOCAL_MACHINE, path.c_str()));
  const LSTATUS gone = RegDeleteKeyW(HKEY_LOCAL_MACHINE, path.c_str());
  Print("RegDeleteKey on the service key", gone == ERROR_FILE_NOT_FOUND ? 0 : gone);
  HKEY key = nullptr;
  const LSTATUS open = RegOpenKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, KEY_READ, &key);
  if (key) RegCloseKey(key);
  std::printf("    %-58s %s\n", "service key afterwards", open == ERROR_FILE_NOT_FOUND ? "gone" : "STILL THERE");
}

void PrintDependencies(SC_HANDLE s) {
  DWORD needed = 0;
  QueryServiceConfigW(s, nullptr, 0, &needed);
  std::string buffer(needed, '\0');
  auto *config = reinterpret_cast<QUERY_SERVICE_CONFIGW *>(buffer.data());
  if (!QueryServiceConfigW(s, config, needed, &needed)) {
    Print("QueryServiceConfig", GetLastError());
    return;
  }
  std::printf("    %-58s ok\n", "QueryServiceConfig");
  std::printf("      binary: %ls\n      dependencies:", config->lpBinaryPathName);
  for (const wchar_t *p = config->lpDependencies; p && *p; p += wcslen(p) + 1) {
    std::printf(" [");
    for (const wchar_t *c = p; *c; ++c) {
      if (*c >= 0x20 && *c < 0x7f) {
        std::printf("%lc", *c);
      } else {
        std::printf("\\x%04x", static_cast<unsigned>(*c));
      }
    }
    std::printf("]");
  }
  std::printf("\n");
}

void Remove(SC_HANDLE s) {
  if (!s) return;
  SERVICE_STATUS status;
  ControlService(s, SERVICE_CONTROL_STOP, &status);
  Print("DeleteService", ErrorOf(DeleteService(s)));
  CloseServiceHandle(s);
}

void Baseline() {
  std::printf("\n1. Healthy service, reconfigured the way Create does\n");
  SC_HANDLE s = Create(L"ProbeBase", kDeps);
  Print("ChangeServiceConfig", Reconfigure(s, L"ProbeBase", kDeps));
  Remove(s);
}

void MissingKeyThenDelete() {
  std::printf("\n2. Service key deleted behind SCM's back; recover by DeleteService + CreateService\n");
  CloseServiceHandle(Create(L"ProbeNoKey", kDeps));
  DeleteKey(L"ProbeNoKey");
  SC_HANDLE s = Open(L"ProbeNoKey");
  Print("ChangeServiceConfig", Reconfigure(s, L"ProbeNoKey", kDeps));
  PrintDependencies(s);
  Start(s);
  Print("DeleteService", ErrorOf(DeleteService(s)));
  CloseServiceHandle(s);
  SC_HANDLE again = Create(L"ProbeNoKey", kDeps, "CreateService after the delete");
  if (!again && GetLastError() == ERROR_SERVICE_MARKED_FOR_DELETE) {
    Sleep(3000);
    again = Create(L"ProbeNoKey", kDeps, "CreateService 3 s later");
  }
  if (again) {
    Print("ChangeServiceConfig on the new service", Reconfigure(again, L"ProbeNoKey", kDeps));
    ConfigTwo(again);
    Start(again);
    Remove(again);
  }
}

void MissingKeyThenRecreateKey() {
  std::printf("\n3. Service key deleted behind SCM's back; recover by recreating the key\n");
  CloseServiceHandle(Create(L"ProbeRekey", kDeps));
  DeleteKey(L"ProbeRekey");
  SC_HANDLE s = Open(L"ProbeRekey");
  HKEY key = nullptr;
  Print("RegCreateKeyEx on the service key",
        RegCreateKeyExW(HKEY_LOCAL_MACHINE, KeyPath(L"ProbeRekey").c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                        &key, nullptr));
  if (key) RegCloseKey(key);
  Print("ChangeServiceConfig", Reconfigure(s, L"ProbeRekey", kDeps));
  ConfigTwo(s);
  PrintDependencies(s);
  Start(s);
  Remove(s);
}

void JunkDependency() {
  std::printf("\n4. Dependency list with a name no service has\n");
  const wchar_t junk[] = L"Nsi\0\x0003\0";
  SC_HANDLE s = Create(L"ProbeJunkDep", junk);
  if (s) {
    PrintDependencies(s);
    Start(s);
    const wchar_t bogus[] = L"Nsi\0Bogus\0";
    Print("ChangeServiceConfig with a missing dependency", Reconfigure(s, L"ProbeJunkDep", bogus));
    Remove(s);
  }
}

void MissingBinary() {
  std::printf("\n5. Binary path that does not exist\n");
  SC_HANDLE s = Create(L"ProbeNoBin", kDeps);
  Print("ChangeServiceConfig to a missing binary", Reconfigure(s, L"ProbeNoBin", kDeps, L"C:\\nope\\nope.exe"));
  Print("StartService", ErrorOf(StartServiceW(s, 0, nullptr)));
  Remove(s);
}

void PluginDependencies() {
  std::printf("\n6. Dependencies passed the way the plugin builds them\n");
  std::wstring deps;
  deps = L"Nsi\0TcpIp\0";
  std::printf("    std::wstring(L\"Nsi\\0TcpIp\\0\").size() = %zu\n", deps.size());
  SC_HANDLE s = Create(L"ProbePluginDeps", deps.c_str());
  if (s) {
    PrintDependencies(s);
    Remove(s);
  }
}

}  // namespace

int main() {
  g_scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  if (!g_scm) {
    Print("OpenSCManager", GetLastError());
    return 1;
  }
  Baseline();
  MissingKeyThenDelete();
  MissingKeyThenRecreateKey();
  JunkDependency();
  MissingBinary();
  PluginDependencies();
  CloseServiceHandle(g_scm);
  return 0;
}

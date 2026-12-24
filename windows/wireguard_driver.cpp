#include "wireguard_driver.h"

namespace wireguard_dart {

namespace {
template <typename Function>
Function *Lookup(HMODULE library, const char *name) {
  return reinterpret_cast<Function *>(reinterpret_cast<void *>(GetProcAddress(library, name)));
}
}  // namespace

// Resolved once. The DLL ships beside the executable and stays loaded for the
// lifetime of the process, so a poll running every second must not pay for a
// load and the lookups each time.
const DriverApi *Driver() {
  static const DriverApi *const api = []() -> const DriverApi * {
    const HMODULE library =
        LoadLibraryExW(L"wireguard.dll", nullptr, LOAD_LIBRARY_SEARCH_APPLICATION_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (library == nullptr) {
      return nullptr;
    }
    static DriverApi resolved{};
    resolved.open_adapter = Lookup<WIREGUARD_OPEN_ADAPTER_FUNC>(library, "WireGuardOpenAdapter");
    resolved.close_adapter = Lookup<WIREGUARD_CLOSE_ADAPTER_FUNC>(library, "WireGuardCloseAdapter");
    resolved.get_configuration = Lookup<WIREGUARD_GET_CONFIGURATION_FUNC>(library, "WireGuardGetConfiguration");
    resolved.set_configuration = Lookup<WIREGUARD_SET_CONFIGURATION_FUNC>(library, "WireGuardSetConfiguration");
    if (resolved.open_adapter == nullptr || resolved.close_adapter == nullptr ||
        resolved.get_configuration == nullptr || resolved.set_configuration == nullptr) {
      FreeLibrary(library);
      return nullptr;
    }
    return &resolved;
  }();
  return api;
}

}  // namespace wireguard_dart

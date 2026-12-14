#ifndef WIREGUARD_DART_WIREGUARD_DRIVER_H
#define WIREGUARD_DART_WIREGUARD_DRIVER_H

#include "wireguard.h"

namespace wireguard_dart {

// The calls into wireguard.dll, the user-mode side of the WireGuardNT driver.
// A struct of pointers so that a test can stand in for the driver.
struct DriverApi {
  WIREGUARD_OPEN_ADAPTER_FUNC *open_adapter;
  WIREGUARD_CLOSE_ADAPTER_FUNC *close_adapter;
  WIREGUARD_GET_CONFIGURATION_FUNC *get_configuration;
  WIREGUARD_SET_CONFIGURATION_FUNC *set_configuration;
};

// The driver library, or null when it cannot be loaded.
const DriverApi *Driver();

// Whether open_adapter failed because no adapter has the name; wireguard.dll 0.10 answers ERROR_NOT_FOUND.
inline bool IsMissingAdapter(DWORD error_code) {
  return error_code == ERROR_NOT_FOUND || error_code == ERROR_FILE_NOT_FOUND || error_code == ERROR_PATH_NOT_FOUND;
}

}  // namespace wireguard_dart

#endif  // WIREGUARD_DART_WIREGUARD_DRIVER_H

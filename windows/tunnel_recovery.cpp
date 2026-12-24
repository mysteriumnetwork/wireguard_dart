#include "tunnel_recovery.h"

#include <windows.h>

#include <filesystem>
#include <utility>

#include "peer_config.h"

namespace wireguard_dart {

namespace {

const wchar_t kConfigFileFlag[] = L" -config-file=\"";
// A wg-quick config is a few KB; anything far larger is not one.
const LONGLONG kMaxConfigBytes = 1 << 20;

}  // namespace

std::wstring ServiceCommandLine(const std::wstring &service_executable, const std::wstring &config_file) {
  return service_executable + L" -service" + kConfigFileFlag + config_file + L"\"";
}

std::wstring ConfigFileOfCommand(const std::wstring &command_line) {
  const size_t flag = command_line.find(kConfigFileFlag);
  if (flag == std::wstring::npos) {
    return L"";
  }
  const size_t start = flag + std::wstring(kConfigFileFlag).size();
  const size_t end = command_line.find(L'"', start);
  if (end == std::wstring::npos) {
    return L"";
  }
  return command_line.substr(start, end - start);
}

std::wstring TunnelNameOf(const std::wstring &config_file) {
  return std::filesystem::path(config_file).stem().wstring();
}

RunningTunnel RecoverRunningTunnel(const std::wstring &command_line, const ReadFileFn &read_file) {
  const std::wstring config_file = ConfigFileOfCommand(command_line);
  if (config_file.empty()) {
    return {};
  }
  const std::optional<std::string> config = read_file(config_file);
  if (!config) {
    return {};
  }
  return {TunnelNameOf(config_file), InterfaceSettings(*config)};
}

std::optional<std::string> ReadWholeFile(const std::wstring &path) {
  HANDLE file =
      CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return std::nullopt;
  }
  LARGE_INTEGER size;
  std::optional<std::string> contents;
  if (GetFileSizeEx(file, &size) && size.QuadPart <= kMaxConfigBytes) {
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    if (bytes.empty() ||
        (ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr) && read == bytes.size())) {
      contents = std::move(bytes);
    }
  }
  CloseHandle(file);
  return contents;
}

}  // namespace wireguard_dart

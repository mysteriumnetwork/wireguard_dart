#include "tunnel_recovery.h"

#include <gtest/gtest.h>
#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "peer_config.h"

namespace wireguard_dart {
namespace {

const char kConfig[] =
    "[Interface]\n"
    "PrivateKey = //////////////////////////////////////////8=\n"
    "Address = 10.181.0.7\n"
    "DNS = 192.0.2.53\n"
    "\n"
    "[Peer]\n"
    "PublicKey = AAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8=\n"
    "AllowedIPs = 0.0.0.0/3\n"
    "Endpoint = 203.0.113.7:56666\n";
const wchar_t kConfigFile[] = L"C:\\Users\\Some One\\AppData\\Local\\Temp\\wg_conf1A2B.tmp.conf";
const wchar_t kExecutable[] = L"C:\\Program Files\\Mysterium VPN\\wireguard_svc.exe";

TEST(ServiceCommandLineTest, RunsTheServiceOnTheConfigFile) {
  EXPECT_EQ(ServiceCommandLine(kExecutable, kConfigFile),
            L"C:\\Program Files\\Mysterium VPN\\wireguard_svc.exe -service "
            L"-config-file=\"C:\\Users\\Some One\\AppData\\Local\\Temp\\wg_conf1A2B.tmp.conf\"");
}

TEST(ConfigFileOfCommandTest, ReadsBackTheConfigFile) {
  EXPECT_EQ(ConfigFileOfCommand(ServiceCommandLine(kExecutable, kConfigFile)), kConfigFile);
}

TEST(ConfigFileOfCommandTest, NoneWithoutTheFlag) {
  EXPECT_EQ(ConfigFileOfCommand(L"\"C:\\Program Files\\x\\wireguard_svc.exe\" -service"), L"");
}

TEST(ConfigFileOfCommandTest, NoneWithoutTheClosingQuote) {
  EXPECT_EQ(ConfigFileOfCommand(L"C:\\x\\wireguard_svc.exe -service -config-file=\"C:\\x\\wg.conf"), L"");
}

TEST(ConfigFileOfCommandTest, NoneForAnEmptyPath) {
  EXPECT_EQ(ConfigFileOfCommand(L"C:\\x\\wireguard_svc.exe -service -config-file=\"\""), L"");
}

TEST(TunnelNameOfTest, IsTheConfigFileWithoutItsExtension) { EXPECT_EQ(TunnelNameOf(kConfigFile), L"wg_conf1A2B.tmp"); }

TEST(RecoverRunningTunnelTest, KeepsWhatConnectKeeps) {
  std::vector<std::wstring> read;
  const RunningTunnel tunnel = RecoverRunningTunnel(ServiceCommandLine(kExecutable, kConfigFile),
                                                    [&read](const std::wstring &path) -> std::optional<std::string> {
                                                      read.push_back(path);
                                                      return std::string(kConfig);
                                                    });

  EXPECT_EQ(read, std::vector<std::wstring>{kConfigFile});
  EXPECT_EQ(tunnel.adapter_name, L"wg_conf1A2B.tmp");
  EXPECT_EQ(tunnel.interface_settings, InterfaceSettings(kConfig));
  EXPECT_FALSE(tunnel.interface_settings.empty());
}

TEST(RecoverRunningTunnelTest, NothingWhenTheConfigFileIsGone) {
  const RunningTunnel tunnel =
      RecoverRunningTunnel(ServiceCommandLine(kExecutable, kConfigFile),
                           [](const std::wstring &) -> std::optional<std::string> { return std::nullopt; });

  EXPECT_EQ(tunnel.adapter_name, L"");
  EXPECT_EQ(tunnel.interface_settings, "");
}

TEST(RecoverRunningTunnelTest, NothingWithoutAConfigFile) {
  bool read = false;
  const RunningTunnel tunnel =
      RecoverRunningTunnel(L"C:\\x\\wireguard_svc.exe -service", [&read](const std::wstring &) {
        read = true;
        return std::optional<std::string>(kConfig);
      });

  EXPECT_FALSE(read);
  EXPECT_EQ(tunnel.adapter_name, L"");
}

std::wstring TempFilePath() {
  wchar_t dir[MAX_PATH];
  wchar_t file[MAX_PATH];
  EXPECT_NE(GetTempPathW(MAX_PATH, dir), 0u);
  EXPECT_NE(GetTempFileNameW(dir, L"wgr", 0, file), 0u);
  return file;
}

TEST(ReadWholeFileTest, ReadsWhatWasWritten) {
  const std::wstring path = TempFilePath();
  const std::string contents = std::string(kConfig) + std::string(70000, 'x');
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  ASSERT_NE(file, INVALID_HANDLE_VALUE);
  DWORD written = 0;
  ASSERT_TRUE(WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr));
  CloseHandle(file);

  EXPECT_EQ(ReadWholeFile(path), std::optional<std::string>(contents));
  DeleteFileW(path.c_str());
}

TEST(ReadWholeFileTest, NothingForAFileFarLargerThanAConfig) {
  const std::wstring path = TempFilePath();
  const std::string contents(2 << 20, 'x');
  HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  ASSERT_NE(file, INVALID_HANDLE_VALUE);
  DWORD written = 0;
  ASSERT_TRUE(WriteFile(file, contents.data(), static_cast<DWORD>(contents.size()), &written, nullptr));
  CloseHandle(file);

  EXPECT_EQ(ReadWholeFile(path), std::nullopt);
  DeleteFileW(path.c_str());
}

TEST(ReadWholeFileTest, NothingForAMissingFile) {
  const std::wstring path = TempFilePath();
  DeleteFileW(path.c_str());

  EXPECT_EQ(ReadWholeFile(path), std::nullopt);
}

}  // namespace
}  // namespace wireguard_dart

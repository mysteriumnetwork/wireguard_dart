#include "peer_config.h"

#include <ws2tcpip.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <map>

namespace wireguard_dart {

namespace {
constexpr size_t kKeyChars = 44;

std::string Trim(const std::string &text) {
  const char *const whitespace = " \t\r\n";
  const size_t begin = text.find_first_not_of(whitespace);
  if (begin == std::string::npos) {
    return "";
  }
  return text.substr(begin, text.find_last_not_of(whitespace) - begin + 1);
}

std::string Lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

int Base64Value(char c) {
  if (c >= 'A' && c <= 'Z') {
    return c - 'A';
  }
  if (c >= 'a' && c <= 'z') {
    return c - 'a' + 26;
  }
  if (c >= '0' && c <= '9') {
    return c - '0' + 52;
  }
  if (c == '+') {
    return 62;
  }
  if (c == '/') {
    return 63;
  }
  return -1;
}

// 32 bytes are 43 base64 characters and one of padding.
bool DecodeKey(const std::string &text, WireGuardKey *key) {
  if (text.size() != kKeyChars || text.back() != '=') {
    return false;
  }
  unsigned int pending = 0;
  int pending_bits = 0;
  size_t written = 0;
  for (size_t i = 0; i + 1 < kKeyChars; i++) {
    const int value = Base64Value(text[i]);
    if (value < 0) {
      return false;
    }
    pending = (pending << 6) | static_cast<unsigned int>(value);
    pending_bits += 6;
    if (pending_bits >= 8) {
      pending_bits -= 8;
      (*key)[written++] = static_cast<BYTE>((pending >> pending_bits) & 0xff);
    }
  }
  // The last character carries two bits past the key, which have to be zero.
  return written == key->size() && (pending & 0x3) == 0;
}

// Digits only, and no more than `limit`.
bool ParseNumber(const std::string &text, unsigned long limit, unsigned long *number) {
  if (text.empty() || text.size() > 5) {
    return false;
  }
  unsigned long parsed = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') {
      return false;
    }
    parsed = parsed * 10 + static_cast<unsigned long>(c - '0');
  }
  if (parsed > limit) {
    return false;
  }
  *number = parsed;
  return true;
}

bool ParseAddress(const std::string &text, ADDRESS_FAMILY *family, std::array<BYTE, 16> *address) {
  address->fill(0);
  if (inet_pton(AF_INET, text.c_str(), address->data()) == 1) {
    *family = AF_INET;
    return true;
  }
  if (inet_pton(AF_INET6, text.c_str(), address->data()) == 1) {
    *family = AF_INET6;
    return true;
  }
  return false;
}

bool ParseAllowedIp(const std::string &text, AllowedIp *allowed) {
  const size_t slash = text.find('/');
  if (!ParseAddress(text.substr(0, slash), &allowed->family, &allowed->address)) {
    return false;
  }
  const unsigned long host_cidr = allowed->family == AF_INET ? 32 : 128;
  unsigned long cidr = host_cidr;
  if (slash != std::string::npos && !ParseNumber(text.substr(slash + 1), host_cidr, &cidr)) {
    return false;
  }
  allowed->cidr = static_cast<BYTE>(cidr);
  return true;
}

// The entries of a comma-separated value, trimmed, without empty ones.
std::vector<std::string> SplitList(const std::string &value) {
  std::vector<std::string> entries;
  size_t entry_start = 0;
  while (entry_start <= value.size()) {
    size_t entry_end = value.find(',', entry_start);
    if (entry_end == std::string::npos) {
      entry_end = value.size();
    }
    const std::string entry = Trim(value.substr(entry_start, entry_end - entry_start));
    entry_start = entry_end + 1;
    if (!entry.empty()) {
      entries.push_back(entry);
    }
  }
  return entries;
}

// An address, with or without its prefix, spelled one way; anything else as written.
std::string CanonicalEntry(const std::string &entry) {
  AllowedIp parsed{};
  char text[INET6_ADDRSTRLEN] = {};
  if (!ParseAllowedIp(entry, &parsed) ||
      inet_ntop(parsed.family, parsed.address.data(), text, sizeof(text)) == nullptr) {
    return entry;
  }
  return std::string(text) + "/" + std::to_string(parsed.cidr);
}

// `address:port`, with the address in brackets when it is IPv6.
bool ParseEndpoint(const std::string &text, SOCKADDR_INET *endpoint) {
  const bool bracketed = !text.empty() && text.front() == '[';
  const size_t split = bracketed ? text.find("]:") : text.rfind(':');
  if (split == std::string::npos) {
    return false;
  }
  const std::string host = bracketed ? text.substr(1, split - 1) : text.substr(0, split);
  const std::string port_text = text.substr(split + (bracketed ? 2 : 1));

  ADDRESS_FAMILY family = AF_UNSPEC;
  std::array<BYTE, 16> address{};
  unsigned long port = 0;
  if (!ParseAddress(host, &family, &address) || !ParseNumber(port_text, 65535, &port) || port == 0) {
    return false;
  }
  if ((family == AF_INET6) != bracketed) {
    return false;
  }

  std::memset(endpoint, 0, sizeof(*endpoint));
  if (family == AF_INET) {
    endpoint->Ipv4.sin_family = AF_INET;
    endpoint->Ipv4.sin_port = htons(static_cast<u_short>(port));
    std::memcpy(&endpoint->Ipv4.sin_addr, address.data(), sizeof(endpoint->Ipv4.sin_addr));
  } else {
    endpoint->Ipv6.sin6_family = AF_INET6;
    endpoint->Ipv6.sin6_port = htons(static_cast<u_short>(port));
    std::memcpy(&endpoint->Ipv6.sin6_addr, address.data(), sizeof(endpoint->Ipv6.sin6_addr));
  }
  return true;
}

struct Setting {
  std::string section;  // Lower case, in its brackets.
  std::string name;     // Lower case. Empty for the line that opens the section.
  std::string value;
};

std::vector<Setting> ReadSettings(const std::string &config) {
  std::vector<Setting> settings;
  std::string section;
  size_t line_start = 0;
  while (line_start < config.size()) {
    size_t line_end = config.find('\n', line_start);
    if (line_end == std::string::npos) {
      line_end = config.size();
    }
    std::string line = config.substr(line_start, line_end - line_start);
    line_start = line_end + 1;

    line = Trim(line.substr(0, line.find('#')));
    if (line.empty()) {
      continue;
    }
    if (line.front() == '[') {
      section = Lower(line);
      settings.push_back({section, "", ""});
      continue;
    }
    const size_t equals = line.find('=');
    if (equals == std::string::npos) {
      continue;
    }
    settings.push_back({section, Lower(Trim(line.substr(0, equals))), Trim(line.substr(equals + 1))});
  }
  return settings;
}

PeerConfigResult Refused(const std::string &error) { return {false, PeerConfig{}, error}; }
}  // namespace

PeerConfigResult ParsePeerConfig(const std::string &wg_quick_config) {
  PeerConfig peer{};
  int peers = 0;
  bool has_public_key = false;

  for (const Setting &setting : ReadSettings(wg_quick_config)) {
    if (setting.section != "[peer]") {
      continue;
    }
    if (setting.name.empty()) {
      if (++peers > 1) {
        return Refused("The configuration has more than one [Peer].");
      }
      continue;
    }
    const std::string &name = setting.name;
    const std::string &value = setting.value;

    if (name == "publickey") {
      if (!DecodeKey(value, &peer.public_key)) {
        return Refused("PublicKey is not a WireGuard key.");
      }
      has_public_key = true;
    } else if (name == "presharedkey") {
      WireGuardKey key{};
      if (!DecodeKey(value, &key)) {
        return Refused("PresharedKey is not a WireGuard key.");
      }
      peer.preshared_key = key;
    } else if (name == "endpoint") {
      SOCKADDR_INET endpoint{};
      if (!ParseEndpoint(value, &endpoint)) {
        return Refused("Endpoint is not an IP address and a port.");
      }
      peer.endpoint = endpoint;
    } else if (name == "persistentkeepalive") {
      unsigned long seconds = 0;
      if (Lower(value) != "off" && !ParseNumber(value, 65535, &seconds)) {
        return Refused("PersistentKeepalive is not a number of seconds.");
      }
      peer.persistent_keepalive = static_cast<WORD>(seconds);
    } else if (name == "allowedips") {
      for (const std::string &entry : SplitList(value)) {
        AllowedIp allowed{};
        if (!ParseAllowedIp(entry, &allowed)) {
          return Refused("AllowedIPs has an entry that is not an address or a network.");
        }
        peer.allowed_ips.push_back(allowed);
      }
    }
  }

  if (peers == 0) {
    return Refused("The configuration has no [Peer].");
  }
  if (!has_public_key) {
    return Refused("The [Peer] has no PublicKey.");
  }
  return {true, peer, ""};
}

std::string InterfaceSettings(const std::string &wg_quick_config) {
  std::map<std::string, std::vector<std::string>> values;
  for (const Setting &setting : ReadSettings(wg_quick_config)) {
    if (setting.section != "[interface]" || setting.name.empty()) {
      continue;
    }
    if (setting.name == "privatekey") {
      // A digest, so the key itself is not kept.
      values["keyhash"].push_back(std::to_string(std::hash<std::string>{}(setting.value)));
      continue;
    }
    std::vector<std::string> &entries = values[setting.name];
    if (setting.name == "address" || setting.name == "dns") {
      for (const std::string &entry : SplitList(setting.value)) {
        entries.push_back(CanonicalEntry(entry));
      }
    } else {
      entries.push_back(setting.value);
    }
  }
  // The adapter's addresses are a set; the resolvers keep their order.
  const auto addresses = values.find("address");
  if (addresses != values.end()) {
    std::sort(addresses->second.begin(), addresses->second.end());
  }

  std::string settings;
  for (const auto &[name, entries] : values) {
    settings += name + "=";
    for (size_t i = 0; i < entries.size(); i++) {
      settings += (i == 0 ? "" : ",") + entries[i];
    }
    settings += "\n";
  }
  return settings;
}

}  // namespace wireguard_dart

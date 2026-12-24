// SHA-256 (FIPS 180-4) and HMAC (RFC 2104), to need no library on any platform.
#pragma once

#include <array>
#include <cstdint>
#include <string>

namespace imdk {

using Digest = std::array<uint8_t, 32>;

Digest sha256(const std::string& data);
Digest hmac_sha256(const std::string& key, const std::string& data);

}  // namespace imdk

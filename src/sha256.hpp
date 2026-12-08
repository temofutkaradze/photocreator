// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

namespace pc {
std::string sha256_hex(const std::uint8_t* data, std::size_t size);
}

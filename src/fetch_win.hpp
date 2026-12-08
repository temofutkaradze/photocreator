// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace pc {
bool https_get(const std::string& url, std::vector<std::uint8_t>& out, std::string& error,
               const std::atomic<bool>& cancelled);
}

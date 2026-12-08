// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace pc {
struct Chunk {
    const char* hash;
    std::uint32_t size;
};
struct ModelInfo {
    const char* file;
    const char* sha256;
    std::size_t size;
    const Chunk* chunks;
    std::size_t chunk_count;
};

const ModelInfo& model_info(bool detail);

// Returns false and sets `error` when the URL cannot be read.
using Fetch = std::function<bool(const std::string& url, std::vector<std::uint8_t>& out, std::string& error)>;

// Returns the local model path, downloading and verifying it on first use.
std::filesystem::path ensure_model(const ModelInfo& model, const std::filesystem::path& directory, const Fetch& fetch,
                                   const std::function<void(int percent)>& progress, const std::atomic<bool>& cancelled);
}  // namespace pc

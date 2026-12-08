// SPDX-License-Identifier: AGPL-3.0-or-later
#include "models.hpp"

#include <fstream>
#include <stdexcept>

#include "sha256.hpp"

namespace pc {
namespace {
#include "model_manifest.inc"

// The publisher's own npm package, served file by file. Every piece is hash-checked.
const char* const kSources[] = {
    "https://unpkg.com/@imgly/background-removal-data@1.4.5/dist/",
    "https://cdn.jsdelivr.net/npm/@imgly/background-removal-data@1.4.5/dist/",
};
}  // namespace

const ModelInfo& model_info(bool detail) { return detail ? k_detail : k_compact; }

std::filesystem::path ensure_model(const ModelInfo& model, const std::filesystem::path& directory, const Fetch& fetch,
                                   const std::function<void(int)>& progress, const std::atomic<bool>& cancelled) {
    namespace fs = std::filesystem;
    const fs::path target = directory / model.file;
    std::error_code ignored;
    if (fs::exists(target, ignored) && fs::file_size(target, ignored) == model.size) return target;

    fs::create_directories(directory);
    std::vector<std::uint8_t> whole;
    whole.reserve(model.size);
    for (std::size_t i = 0; i < model.chunk_count; ++i) {
        if (cancelled) throw std::runtime_error("cancelled");
        progress(int(whole.size() * 100 / model.size));
        const Chunk& chunk = model.chunks[i];
        std::vector<std::uint8_t> part;
        std::string error = "download failed";
        bool ok = false;
        for (const char* source : kSources) {
            part.clear();
            ok = fetch(std::string(source) + chunk.hash, part, error) && part.size() == chunk.size &&
                 sha256_hex(part.data(), part.size()) == chunk.hash;
            if (ok || cancelled) break;
        }
        if (cancelled) throw std::runtime_error("cancelled");
        if (!ok) throw std::runtime_error("Could not download the masking model (" + error + "). Check your connection.");
        whole.insert(whole.end(), part.begin(), part.end());
    }
    if (whole.size() != model.size || sha256_hex(whole.data(), whole.size()) != model.sha256)
        throw std::runtime_error("The downloaded model failed verification.");

    // Write to a temporary name so an interrupted run never leaves a half model behind.
    fs::path partial = target;
    partial += ".part";
    {
        std::ofstream out(partial, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char*>(whole.data()), std::streamsize(whole.size()));
        out.close();
        if (!out) throw std::runtime_error("Could not save the masking model. Check free disk space.");
    }
    fs::rename(partial, target);
    progress(100);
    return target;
}
}  // namespace pc

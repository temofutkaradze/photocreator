// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include <onnxruntime_cxx_api.h>

namespace pc {
// ISNet through native ONNX Runtime. Not thread safe: use from one worker thread.
// RunOptions::SetTerminate() may be called from another thread to cancel a run.
class Engine {
public:
    Engine();
    // Keeps the session between runs, so only the first mask pays the loading time.
    void load(const std::filesystem::path& model);
    void unload();
    // RGBA in, one alpha byte per source pixel out.
    std::vector<std::uint8_t> segment(const std::uint8_t* rgba, int width, int height, Ort::RunOptions& options);

private:
    Ort::Env env_;
    std::unique_ptr<Ort::Session> session_;
    std::filesystem::path model_;
};
}  // namespace pc

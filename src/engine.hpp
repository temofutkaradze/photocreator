// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cstdint>
#include <filesystem>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include <onnxruntime_cxx_api.h>

namespace pc {
// ISNet through native ONNX Runtime. Not thread safe: use from one worker thread.
// RunOptions::SetTerminate() may be called from another thread to cancel a run.
class Engine {
public:
    Engine();
    // Keeps the session between runs, so only the first mask pays the loading time.
    // gpu = true asks for the graphics card (DirectML) and throws if it cannot be used.
    void load(const std::filesystem::path& model, bool gpu = false);
    void unload();
    bool loaded() const { return session_ != nullptr; }
    // Loads and runs. With want_gpu it tries the graphics card first and, if anything goes wrong
    // with it (missing, unsupported, invalid result), silently repeats the work on the processor.
    // `device` tells which one produced the mask; `note` says why the graphics card was not used.
    std::vector<std::uint8_t> mask(const std::filesystem::path& model, bool want_gpu, const std::uint8_t* rgba,
                                   int width, int height, Ort::RunOptions& options, const std::atomic<bool>& cancelled,
                                   std::string& device, std::string& note);
    // RGBA in, one alpha byte per source pixel out.
    std::vector<std::uint8_t> segment(const std::uint8_t* rgba, int width, int height, Ort::RunOptions& options);

private:
    Ort::Env env_;
    std::unique_ptr<Ort::Session> session_;
    std::filesystem::path model_;
    bool gpu_ = false;
};
}  // namespace pc

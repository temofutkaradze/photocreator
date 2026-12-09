// SPDX-License-Identifier: AGPL-3.0-or-later
#include "engine.hpp"

#include <array>
#include <cmath>
#include <stdexcept>

#include "image_ops.hpp"

// The graphics card path needs the DirectML build of ONNX Runtime (its header comes with it).
#if defined(_WIN32) && defined(__has_include)
#if __has_include(<dml_provider_factory.h>)
#include <dml_provider_factory.h>
#define PC_DIRECTML 1
#endif
#endif

namespace pc {
namespace {
constexpr int kResolution = 1024;
}

Engine::Engine() : env_(ORT_LOGGING_LEVEL_ERROR, "photocreator") {}

void Engine::load(const std::filesystem::path& model, bool gpu) {
    if (session_ && model == model_ && gpu == gpu_) return;
    unload();  // one model in memory at a time
    Ort::SessionOptions options;
    options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    // The arena keeps peak buffers allocated between runs; not worth it on 4 GB machines.
    options.DisableCpuMemArena();
    if (gpu) {
#ifdef PC_DIRECTML
        // Settings required by the DirectML provider.
        options.SetExecutionMode(ExecutionMode::ORT_SEQUENTIAL);
        options.DisableMemPattern();
        const OrtDmlApi* dml = nullptr;
        Ort::ThrowOnError(Ort::GetApi().GetExecutionProviderApi("DML", ORT_API_VERSION, reinterpret_cast<const void**>(&dml)));
        Ort::ThrowOnError(dml->SessionOptionsAppendExecutionProvider_DML(options, 0));
#else
        throw std::runtime_error("this build has no graphics card support");
#endif
    }
    session_ = std::make_unique<Ort::Session>(env_, model.c_str(), options);
    model_ = model;
    gpu_ = gpu;
}

void Engine::unload() {
    session_.reset();
    model_.clear();
    gpu_ = false;
}

std::vector<std::uint8_t> Engine::mask(const std::filesystem::path& model, bool want_gpu, const std::uint8_t* rgba,
                                       int width, int height, Ort::RunOptions& options,
                                       const std::atomic<bool>& cancelled, std::string& device, std::string& note) {
    note.clear();
    if (want_gpu) {
        try {
            load(model, true);
            auto result = segment(rgba, width, height, options);
            device = "gpu";
            return result;
        } catch (const std::exception& error) {
            if (cancelled) throw;
            note = error.what();
            // ONNX Runtime prefixes its messages with a source path; keep only the readable part.
            const auto at = note.find("tid(");
            const auto close = at == std::string::npos ? at : note.find(") ", at);
            if (close != std::string::npos) note = note.substr(close + 2);
            unload();
        }
    }
    load(model, false);
    device = "cpu";
    return segment(rgba, width, height, options);
}

std::vector<std::uint8_t> Engine::segment(const std::uint8_t* rgba, int width, int height, Ort::RunOptions& options) {
    if (!session_) throw std::runtime_error("No model is loaded.");
    const auto resized = resize_bilinear(rgba, width, height, 4, kResolution, kResolution);
    auto input = to_planar_input(resized.data(), std::size_t(kResolution) * kResolution);

    const std::array<std::int64_t, 4> shape = {1, 3, kResolution, kResolution};
    const auto memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    const auto tensor = Ort::Value::CreateTensor<float>(memory, input.data(), input.size(), shape.data(), shape.size());
    const char* input_names[] = {"input"};
    const char* output_names[] = {"output"};
    auto outputs = session_->Run(options, input_names, &tensor, 1, output_names, 1);

    const auto info = outputs.front().GetTensorTypeAndShapeInfo();
    if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
        info.GetElementCount() != std::size_t(kResolution) * kResolution)
        throw std::runtime_error("The model returned an unexpected result.");
    const float* values = outputs.front().GetTensorData<float>();
    if (gpu_)  // a graphics card or driver can return garbage without any error
        for (std::size_t i = 0; i < info.GetElementCount(); ++i)
            if (!std::isfinite(values[i])) throw std::runtime_error("the graphics card returned an invalid result");
    const auto alpha = to_alpha(values, info.GetElementCount());
    return resize_bilinear(alpha.data(), kResolution, kResolution, 1, width, height);
}
}  // namespace pc

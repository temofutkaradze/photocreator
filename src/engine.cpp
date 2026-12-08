// SPDX-License-Identifier: AGPL-3.0-or-later
#include "engine.hpp"

#include <array>
#include <stdexcept>

#include "image_ops.hpp"

namespace pc {
namespace {
constexpr int kResolution = 1024;
}

Engine::Engine() : env_(ORT_LOGGING_LEVEL_ERROR, "photocreator") {}

void Engine::load(const std::filesystem::path& model) {
    if (session_ && model == model_) return;
    unload();  // one model in memory at a time
    Ort::SessionOptions options;
    options.SetGraphOptimizationLevel(GraphOptimizationLevel::ORT_ENABLE_ALL);
    // The arena keeps peak buffers allocated between runs; not worth it on 4 GB machines.
    options.DisableCpuMemArena();
    session_ = std::make_unique<Ort::Session>(env_, model.c_str(), options);
    model_ = model;
}

void Engine::unload() {
    session_.reset();
    model_.clear();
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
    const auto alpha = to_alpha(outputs.front().GetTensorData<float>(), info.GetElementCount());
    return resize_bilinear(alpha.data(), kResolution, kResolution, 1, width, height);
}
}  // namespace pc

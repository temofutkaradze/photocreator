// SPDX-License-Identifier: AGPL-3.0-or-later
// Tests that need neither a model nor ONNX Runtime.
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>

#include "image_ops.hpp"
#include "models.hpp"
#include "sha256.hpp"

#define CHECK(condition)                                                  \
    do {                                                                  \
        if (!(condition)) {                                               \
            std::cerr << "FAILED line " << __LINE__ << ": " #condition "\n"; \
            std::exit(1);                                                 \
        }                                                                 \
    } while (0)

int main() {
    const std::string abc = "abc";
    CHECK(pc::sha256_hex(reinterpret_cast<const std::uint8_t*>(abc.data()), 3) ==
          "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(pc::sha256_hex(nullptr, 0) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const std::string long_text = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    CHECK(pc::sha256_hex(reinterpret_cast<const std::uint8_t*>(long_text.data()), long_text.size()) ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    const std::uint8_t row[] = {0, 100};
    const auto wide = pc::resize_bilinear(row, 2, 1, 1, 4, 1);
    CHECK((wide == std::vector<std::uint8_t>{0, 50, 100, 100}));

    const std::uint8_t pixel[] = {0, 128, 255, 7};
    const auto input = pc::to_planar_input(pixel, 1);
    CHECK(input.size() == 3 && input[0] == -0.5f && input[1] == 0.0f && input[2] == 127.0f / 256.0f);

    const float values[] = {-1.0f, 0.5f, 2.0f};
    CHECK((pc::to_alpha(values, 3) == std::vector<std::uint8_t>{0, 127, 255}));

    for (bool detail : {false, true}) {
        const auto& model = pc::model_info(detail);
        std::size_t total = 0;
        for (std::size_t i = 0; i < model.chunk_count; ++i) total += model.chunks[i].size;
        CHECK(total == model.size);
    }

    // A wrong download is rejected and leaves no model file behind.
    const auto folder = std::filesystem::temp_directory_path() / "photocreator-test-models";
    std::filesystem::remove_all(folder);
    const std::atomic<bool> cancelled{false};
    bool rejected = false;
    try {
        pc::ensure_model(
            pc::model_info(false), folder,
            [](const std::string&, std::vector<std::uint8_t>& out, std::string&) {
                out.assign(10, 1);
                return true;
            },
            [](int) {}, cancelled);
    } catch (const std::exception&) {
        rejected = true;
    }
    CHECK(rejected);
    CHECK(!std::filesystem::exists(folder / pc::model_info(false).file));
    std::filesystem::remove_all(folder);

    std::cout << "native tests passed\n";
}

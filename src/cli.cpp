// SPDX-License-Identifier: AGPL-3.0-or-later
// Command line check and benchmark:
//   photocreator-cli <compact|detail> <models-dir> [options]
//     --source DIR              read model pieces from a folder instead of downloading
//     --image FILE W H OUT      raw RGBA input, writes raw alpha (otherwise a synthetic image)
//     --runs N                  repeat inference to compare cold and warm times
//     --gpu                     use the graphics card (falls back to the processor)
//     --compare                 make the mask on both and print how much they differ
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

#include "engine.hpp"
#include "models.hpp"
#ifdef _WIN32
#include "fetch_win.hpp"
#endif

namespace {
double since(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}
bool read_file(const std::filesystem::path& path, std::vector<std::uint8_t>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}
}  // namespace

int main(int argc, char** argv) try {
    if (argc < 3) throw std::runtime_error("usage: photocreator-cli <compact|detail> <models-dir> [options]");
    const bool detail = std::string(argv[1]) == "detail";
    const std::filesystem::path models = argv[2];
    std::string source, image, output;
    int width = 640, height = 800, runs = 1;
    bool gpu = false, compare = false;
    for (int i = 3; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "--source" && i + 1 < argc) source = argv[++i];
        else if (arg == "--runs" && i + 1 < argc) runs = std::stoi(argv[++i]);
        else if (arg == "--gpu") gpu = true;
        else if (arg == "--compare") compare = true;
        else if (arg == "--image" && i + 4 < argc) {
            image = argv[++i];
            width = std::stoi(argv[++i]);
            height = std::stoi(argv[++i]);
            output = argv[++i];
        } else throw std::runtime_error("unknown option: " + arg);
    }

    pc::Fetch fetch = [&](const std::string& url, std::vector<std::uint8_t>& out, std::string& error) {
        if (!source.empty()) return read_file(std::filesystem::path(source) / url.substr(url.rfind('/') + 1), out);
#ifdef _WIN32
        const std::atomic<bool> never{false};
        return pc::https_get(url, out, error, never);
#else
        error = "downloading is only built for Windows; pass --source";
        return false;
#endif
    };

    std::vector<std::uint8_t> rgba;
    if (image.empty()) {
        rgba.assign(std::size_t(width) * height * 4, 255);
        for (int y = 0; y < height; ++y)
            for (int x = 0; x < width; ++x) {
                const bool inside = x > width / 4 && x < width * 3 / 4 && y > height / 4;
                for (int c = 0; c < 3; ++c) rgba[(std::size_t(y) * width + x) * 4 + c] = inside ? 40 : 210;
            }
    } else if (!read_file(image, rgba) || rgba.size() != std::size_t(width) * height * 4) {
        throw std::runtime_error("input must be exactly W*H*4 bytes");
    }

    const std::atomic<bool> cancelled{false};
    auto start = std::chrono::steady_clock::now();
    const auto path = pc::ensure_model(pc::model_info(detail), models, fetch, [](int) {}, cancelled);
    std::cout << "model ready " << since(start) << " s\n";

    pc::Engine engine;
    std::vector<std::uint8_t> alpha;
    std::string device, note;
    for (int i = 0; i < runs; ++i) {
        Ort::RunOptions options;
        start = std::chrono::steady_clock::now();
        alpha = engine.mask(path, gpu || compare, rgba.data(), width, height, options, cancelled, device, note);
        std::cout << "mask " << since(start) << " s on " << device << (i == 0 ? " (includes loading)" : "") << '\n';
        if (!note.empty()) std::cout << "graphics card not used: " << note << '\n';
    }
    if (compare) {
        Ort::RunOptions options;
        pc::Engine other;
        const auto reference = other.mask(path, false, rgba.data(), width, height, options, cancelled, device, note);
        if (reference.size() == alpha.size()) {
            long long total = 0;
            int largest = 0;
            for (std::size_t i = 0; i < alpha.size(); ++i) {
                const int difference = std::abs(int(alpha[i]) - int(reference[i]));
                total += difference;
                largest = std::max(largest, difference);
            }
            std::cout << "processor vs graphics card: mean difference " << double(total) / alpha.size()
                      << " / 255, largest " << largest << " / 255\n";
        }
    }
    if (alpha.size() != std::size_t(width) * height) throw std::runtime_error("wrong mask size");
    if (!output.empty()) {
        std::ofstream out(output, std::ios::binary);
        out.write(reinterpret_cast<const char*>(alpha.data()), std::streamsize(alpha.size()));
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << "error: " << error.what() << '\n';
    return 1;
}

// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file fakehelper.cpp
 * @brief PoseStudioEnhanceFake: the AI Enhance helper with its generation replaced by a
 *        stand-in, for the tests.
 *
 * It is the REAL helper's command loop (engines/enhance/helperloop.cpp) over an engine that
 * loads nothing and only alters the picture: each pixel value v becomes
 *     v * (1 - denoise) + (255 - v) * denoise
 * (rounded), so a test can say exactly what a run must give — and then, for its LoRAs, each value
 * raised by round(20 * the sum of their weights), within 0..255 (so a test can say that a run's
 * LoRAs arrived, and at what weights) — and, for a SEED other than 42, each value moved by up to
 * three levels either way by a hash of its place and the seed (a speckle, as a seed's noise is:
 * the same seed gives the same picture, another seed another, and the seed every test ran at
 * before the seed was a setting changes nothing). It takes
 * `min(steps, floor(steps * denoise) + 1)` sampling steps and reports them as the runtime does
 * (measured on the real helper with stable-diffusion.cpp: 5 steps for 8 at a denoise of 0.6) —
 * a `progress` event at step 0, then one for each step done.
 *
 * The application uses it in place of the real helper when POSESTUDIO_ENHANCE_HELPER names it
 * (LocalEnhanceBackend::helperPath); tools/enhance/check_enhance.cpp drives it. Its levers,
 * read at start:
 *
 *   POSESTUDIO_ENHANCE_FAKE_STEP_MS=<ms>   how long each step takes (default 15)
 *   POSESTUDIO_ENHANCE_FAKE_CRASH_AT=<n>   the process aborts when step n is reached — a helper
 *                                          that dies mid-run, as the runtime does on an assert
 *   POSESTUDIO_ENHANCE_FAKE_PROTOCOL=<n>   announces protocol version n in `ready`
 *   POSESTUDIO_ENHANCE_FAKE_MUTE=1         never says `ready` (reads its input and ignores it)
 *   POSESTUDIO_ENHANCE_FAKE_PROBE_CRASH=<s> aborts while probing a file whose path contains s
 *   POSESTUDIO_ENHANCE_FAKE_PROBE_HANG=<s>  never answers a probe of a file whose path contains s
 *   POSESTUDIO_ENHANCE_FAKE_DEVICES=<list>  the devices `ready` lists: entries separated by ';',
 *                                          each "name|description|total MB|free MB" (none: no
 *                                          devices, as before this lever)
 *
 * A `load` logs the device and the memory cap it was given ("fake: load on Vulkan0, capped at
 * 4.5 GiB"), which the tests read through the backend's own record of it.
 *
 * A `load` needs its diffusion file to exist (any file: the tests write one), so a missing
 * model fails as with the real helper.
 */

#include "helperloop.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <thread>

namespace {

using namespace pose::enhance;

int envInt(const char* name, int fallback) {
    const char* value = std::getenv(name);
    if (value == nullptr || *value == '\0') {
        return fallback;
    }
    return std::atoi(value);
}

bool fileExists(const std::string& path) {
    std::error_code code;
    return std::filesystem::is_regular_file(std::filesystem::u8path(path), code);
}

class FakeEngine final : public HelperEngine {
public:
    FakeEngine() : m_stepMs(envInt("POSESTUDIO_ENHANCE_FAKE_STEP_MS", 15)),
                   m_crashAt(envInt("POSESTUDIO_ENHANCE_FAKE_CRASH_AT", 0)) {}

    std::string name() const override { return "PoseStudioEnhanceFake 1"; }

    nlohmann::json devices() const override {
        nlohmann::json list = nlohmann::json::array();
        const char* lever = std::getenv("POSESTUDIO_ENHANCE_FAKE_DEVICES");
        std::string text = lever != nullptr ? lever : "";
        std::size_t start = 0;
        while (start < text.size()) {
            const std::size_t end = std::min(text.find(';', start), text.size());
            const std::string entry = text.substr(start, end - start);
            start = end + 1;
            std::string parts[4];
            std::size_t from = 0;
            for (int i = 0; i < 4; ++i) {
                const std::size_t bar = std::min(entry.find('|', from), entry.size());
                parts[i] = from <= entry.size() ? entry.substr(from, bar - from) : std::string();
                from = bar + 1;
            }
            if (parts[0].empty()) {
                continue;
            }
            const double mb = 1024.0 * 1024.0;
            list.push_back({{"name", parts[0]},
                            {"description", parts[1]},
                            {"totalBytes", static_cast<std::int64_t>(std::atof(parts[2].c_str()) * mb)},
                            {"freeBytes", static_cast<std::int64_t>(std::atof(parts[3].c_str()) * mb)}});
        }
        return list;
    }

    bool probe(const std::string& file, const ModelFileInfo& info, std::string& family, std::string& error) override {
        // (The runtime tells the family by the tensors; the stand-in knows one: a file with a
        // diffusion model in it.)
        const char* crash = std::getenv("POSESTUDIO_ENHANCE_FAKE_PROBE_CRASH");
        if (crash != nullptr && *crash != 0 && file.find(crash) != std::string::npos)
            std::abort();
        const char* hang = std::getenv("POSESTUDIO_ENHANCE_FAKE_PROBE_HANG");
        if (hang != nullptr && *hang != 0 && file.find(hang) != std::string::npos) {
            for (;;)
                std::this_thread::sleep_for(std::chrono::seconds(1));
        }
        if (!info.diffusion) {
            error = "no diffusion model in " + file;
            return false;
        }
        family = "fake";
        return true;
    }

    bool load(const LoadRequest& request, std::string& family, std::string& error) override {
        if (!fileExists(request.diffusion)) {
            error = "no such file: " + request.diffusion;
            return false;
        }
        // The runtime's rule: a file handed over as a diffusion model alone needs a text encoder
        // beside it (it is read lazily, so the runtime's own refusal comes at the first run; the
        // stand-in says it at the load). A file with no text encoder is a whole checkpoint, read
        // as one (modelFileOption).
        if (request.textEncoder.empty() && std::string(modelFileOption(request)) != "model_path") {
            error = "a checkpoint or text encoder path is required";
            return false;
        }
        family = "fake";
        logLine("fake: load on " + (request.backend.empty() ? std::string("the best device") : request.backend)
                + (request.maxVramGiB > 0.0 ? ", capped at " + std::to_string(request.maxVramGiB) + " GiB" : std::string()));
        return true;
    }

    bool run(const RunRequest& request, const Picture& input, Picture& output, const Progress& progress,
             std::string& /*error*/) override {
        logLine("fake: run " + std::to_string(input.width) + "x" + std::to_string(input.height) + " at denoise "
                + std::to_string(request.denoise));
        const int steps = std::min(request.steps, static_cast<int>(std::floor(request.steps * request.denoise)) + 1);
        progress("sampling", 0, steps);
        for (int step = 1; step <= steps; ++step) {
            std::this_thread::sleep_for(std::chrono::milliseconds(m_stepMs));
            if (step == m_crashAt) {
                logLine("fake: aborting at step " + std::to_string(step) + ", as POSESTUDIO_ENHANCE_FAKE_CRASH_AT asks");
                std::abort();
            }
            progress("sampling", step, steps);
        }
        output = input;
        const double keep = 1.0 - request.denoise;
        double loraWeights = 0.0;
        for (const RunLora& lora : request.loras) {
            logLine("fake: with the LoRA " + std::filesystem::u8path(lora.path).filename().u8string() + " at "
                    + std::to_string(lora.weight));
            loraWeights += lora.weight;
        }
        const long lift = std::lround(20.0 * loraWeights);
        const bool speckled = request.seed != 42;
        if (speckled) {
            logLine("fake: at the seed " + std::to_string(request.seed));
        }
        for (std::size_t i = 0; i < output.rgb.size(); ++i) {
            std::uint8_t& value = output.rgb[i];
            const double  mixed = value * keep + (255 - value) * request.denoise;
            const long    speckle = speckled ? speckleOf(i, request.seed) : 0L;
            value = static_cast<std::uint8_t>(std::clamp(std::lround(mixed) + lift + speckle, 0L, 255L));
        }
        return true;
    }

private:
    /// -3..3, from the place @p i and the seed (splitmix64's finish over the two).
    static long speckleOf(std::size_t i, std::int64_t seed) {
        std::uint64_t z = static_cast<std::uint64_t>(i) * 0x9E3779B97F4A7C15ULL + static_cast<std::uint64_t>(seed);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z ^= z >> 31;
        return static_cast<long>(z % 7) - 3;
    }

    int m_stepMs = 15;
    int m_crashAt = 0;
};

} // namespace

int main() {
    prepareHelperProcess();
    if (envInt("POSESTUDIO_ENHANCE_FAKE_MUTE", 0) != 0) {
        std::string line;
        while (std::getline(std::cin, line)) {
        }
        return 0;
    }
    FakeEngine engine;
    return runHelperLoop(engine, envInt("POSESTUDIO_ENHANCE_FAKE_PROTOCOL", kProtocolVersion));
}

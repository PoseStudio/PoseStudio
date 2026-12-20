// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhancehelper.cpp
 * @brief PoseStudioEnhance: the AI Enhance helper process — the protocol's command loop
 *        (helperloop.cpp) over stable-diffusion.cpp.
 *
 * Started by the application (src/render/enhance/localenhancebackend.cpp) and spoken to over its
 * standard input and output (src/render/enhance/enhanceprotocol.h). It holds at most one model
 * — a stable-diffusion.cpp context — and keeps it between runs: the weights are read on the
 * first run after a `load` (the runtime loads lazily; that run's `progress` says "loading"), and
 * stay on the device for the next. The runtime's log goes to standard error, at its INFO level
 * and above (POSESTUDIO_ENHANCE_LOG=debug: all of it).
 *
 * THE RECIPES (docs/AI_ENHANCE_PLAN.md, Milestone 0): EDIT gives the picture as the starting
 * point AND as a reference image the model sees beside the instruction (FLUX.2 klein's edit
 * mode); IMG2IMG gives it as the starting point alone. In both, `denoise` is the share of the
 * sampling schedule that is run (stable-diffusion.cpp's "strength").
 *
 * THE SHARE IS RUN AS GIVEN, FOR FLUX.2 (2026-12-13; flux2Sigmas below). The runtime cuts its
 * schedule at a WHOLE step — floor(steps x strength) + 1 of them — so at the standard model's 8
 * steps every denoise from 0.50 up to 0.625 was one and the same run, and the Strength dial's 101
 * values made four pictures (0-24, 25-56, 57-87, 88-100). For a model whose schedule this file
 * knows — FLUX.2's, a time shift by the picture's size — the helper hands the runtime the
 * schedule itself, begun AT the share: the first step is as long as it has to be, the others are
 * the model's own. POSESTUDIO_ENHANCE_WHOLE_STEPS=1 is the runtime's cut, as before; any other
 * family is run by it as ever.
 *
 * LORAS (2026-12-13): a run's LoRAs are handed to the runtime for that run alone (its "loras"
 * option); it applies them to the loaded model as it runs — for a quantized model (the standard
 * one) in each step's computation, for one it can merge into by a merged copy — so the model is
 * never loaded again for a LoRA, and a run without one is the model as it was. The runtime logs
 * how many of a LoRA's tensors it applied and how many it skipped as made for another model.
 *
 * Built only with -DPOSESTUDIO_WITH_AI_ENHANCE=ON (cmake/EnhanceEngine.cmake), in a build tree
 * of its own with stable-diffusion.cpp's flags.
 */

#include "helperloop.h"

#include <stable-diffusion.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace pose::enhance;

/// stable-diffusion.cpp's last error, or @p fallback when it has none.
std::string lastError(const char* fallback) {
    const char* text = sd_get_last_error();
    return text != nullptr && *text != '\0' ? std::string(text) : std::string(fallback);
}

bool fileExists(const std::string& path) {
    std::error_code code;
    return std::filesystem::is_regular_file(std::filesystem::u8path(path), code);
}

/// The runtime's log, to standard error (helperloop's logLine), its trailing line break taken.
void logCallback(sd_log_level_t level, const char* text, void* /*data*/) {
    static const bool all = [] {
        const char* lever = std::getenv("POSESTUDIO_ENHANCE_LOG");
        return lever != nullptr && std::strcmp(lever, "debug") == 0;
    }();
    if (text == nullptr || (!all && level < SD_LOG_INFO)) {
        return;
    }
    std::string line(text);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r')) {
        line.pop_back();
    }
    if (!line.empty()) {
        logLine(line);
    }
}

/// Frees a stable-diffusion.cpp option set when it goes.
struct OptFree {
    void operator()(sd_opt_t* options) const { sd_opt_free(options); }
};
using Options = std::unique_ptr<sd_opt_t, OptFree>;

struct TensorFree {
    void operator()(sd_tensor_t* tensor) const { sd_tensor_free(tensor); }
};
using Tensor = std::unique_ptr<sd_tensor_t, TensorFree>;

struct ResultFree {
    void operator()(sd_result_t* result) const { sd_result_free(result); }
};
using Result = std::unique_ptr<sd_result_t, ResultFree>;

/// FLUX.2's sampling schedule for a picture of @p width x @p height in @p steps steps, begun at
/// the share @p denoise of it (0..1]: the sigmas of the steps that are run, the last 0 — what
/// stable-diffusion.cpp's Flux2Scheduler makes (src/runtime/denoiser.hpp at the pinned commit: the
/// time t = i / steps shifted by e^mu / (e^mu + 1/t - 1), mu from the picture's token count and
/// the step count), with its first entry at t = denoise instead of at the next whole step up.
/// At a denoise that IS a whole step — 5/8 — these are the runtime's own numbers for the strength
/// just under it, and the picture is the same to the pixel (checked: the plan's record).
std::vector<float> flux2Sigmas(int steps, double denoise, int width, int height) {
    const int   tokens = ((width + 15) / 16) * ((height + 15) / 16);
    const float m200 = 0.00016927f * static_cast<float>(tokens) + 0.45666666f;
    const float m10 = 8.73809524e-05f * static_cast<float>(tokens) + 1.89833333f;
    const float slope = (m200 - m10) / 190.0f;
    const float mu = tokens > 4300 ? m200 : slope * static_cast<float>(steps) + (m200 - 200.0f * slope);
    const auto  shifted = [mu](float t) {
        return t >= 1.0f ? 1.0f : std::exp(mu) / (std::exp(mu) + (1.0f / t - 1.0f));
    };
    const float start = static_cast<float>(std::clamp(denoise, 0.5 / steps, 1.0));
    // (The whole steps under the start: a start a hair over one — rounding — is that step.)
    const int   below = std::clamp(static_cast<int>(std::ceil(start * static_cast<float>(steps) - 1.0e-4f)) - 1, 0, steps - 1);
    std::vector<float> sigmas;
    sigmas.reserve(static_cast<std::size_t>(below) + 2);
    sigmas.push_back(shifted(start));
    for (int i = below; i >= 1; --i) {
        const float sigma = shifted(static_cast<float>(i) / static_cast<float>(steps));
        if (sigma < sigmas.back()) {
            sigmas.push_back(sigma);
        }
    }
    sigmas.push_back(0.0f);
    return sigmas;
}

/// Whether @p family (the runtime's name of the loaded model) is one flux2Sigmas is the schedule of.
bool isFlux2(const std::string& family) {
    std::string lower;
    for (const char c : family) {
        if (c != ' ' && c != '.' && c != '-' && c != '_') {
            lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return lower.rfind("flux2", 0) == 0;
}

class SdEngine final : public HelperEngine {
public:
    ~SdEngine() override { unload(); }

    std::string name() const override {
        const char* version = sd_version();
        return std::string("PoseStudioEnhance (stable-diffusion.cpp ") + (version != nullptr ? version : "?") + ")";
    }

    nlohmann::json devices() const override {
        nlohmann::json list = nlohmann::json::array();
        const std::size_t size = sd_list_devices(nullptr, 0);
        if (size == 0) {
            return list;
        }
        std::vector<char> buffer(size + 1, '\0');
        sd_list_devices(buffer.data(), buffer.size());
        std::istringstream lines(std::string(buffer.data()));
        std::string line;
        while (std::getline(lines, line)) {
            if (line.empty()) {
                continue;
            }
            const std::size_t tab = line.find('\t');
            const std::string device = line.substr(0, tab);
            const std::string description = tab == std::string::npos ? std::string() : line.substr(tab + 1);
            std::size_t freeBytes = 0;
            std::size_t totalBytes = 0;
            sd_device_memory(device.c_str(), &freeBytes, &totalBytes);
            list.push_back({{"name", device}, {"description", description}, {"totalBytes", totalBytes}, {"freeBytes", freeBytes}});
        }
        return list;
    }

    bool probe(const std::string& file, const ModelFileInfo& /*info*/, std::string& family, std::string& error) override {
        if (!fileExists(file)) {
            error = "no such file: " + file;
            return false;
        }
        Options options(sd_ctx_opt_create());
        sd_opt_set_string(options.get(), "diffusion_model_path", file.c_str());
        sd_ctx_t* context = nullptr;
        if (sd_ctx_create(options.get(), &context) != SD_STATUS_OK) {
            error = lastError("the file is no model stable-diffusion.cpp reads");
            return false;
        }
        family = sd_get_model_version_name(context);
        const bool pictures = sd_ctx_supports_image_generation(context);
        sd_ctx_free(context);
        if (family.empty() || family == "Unknown") {
            error = "the file is no model stable-diffusion.cpp knows: " + file;
            return false;
        }
        if (!pictures) {
            error = "a model that makes no still pictures (" + family + "): " + file;
            return false;
        }
        return true;
    }

    bool load(const LoadRequest& request, std::string& family, std::string& error) override {
        unload();
        for (const std::string* path : {&request.diffusion, &request.textEncoder, &request.vae}) {
            if (!path->empty() && !fileExists(*path)) {
                error = "no such file: " + *path;
                return false;
            }
        }
        Options options(sd_ctx_opt_create());
        const auto set = [&](const char* key, const std::string& value) {
            if (!value.empty() && sd_opt_set_string(options.get(), key, value.c_str()) != SD_STATUS_OK) {
                error = lastError("a model option was refused");
                return false;
            }
            return true;
        };
        if (!set(modelFileOption(request), request.diffusion) || !set("llm_path", request.textEncoder)
            || !set("vae_path", request.vae) || !set("backend", request.backend)
            || !set("attn_type", request.flashAttention ? std::string("flash") : std::string())) {
            return false;
        }
        if (request.maxVramGiB > 0.0 && !set("max_vram", std::to_string(request.maxVramGiB))) {
            return false;
        }
        sd_ctx_t* context = nullptr;
        if (sd_ctx_create(options.get(), &context) != SD_STATUS_OK) {
            error = lastError("the model could not be loaded");
            return false;
        }
        if (!sd_ctx_supports_image_generation(context)) {
            error = lastError("the model makes no pictures, or a file it needs is missing");
            sd_ctx_free(context);
            return false;
        }
        family = sd_get_model_version_name(context);
        m_family = family;
        sd_progress_options_t progress{};
        progress.console_progress = false;
        sd_ctx_set_progress_callback(context, &SdEngine::progressCallback, this, &progress);
        m_context = context;
        return true;
    }

    bool run(const RunRequest& request, const Picture& input, Picture& output, const Progress& progress,
             std::string& error) override {
        if (m_context == nullptr) {
            error = "no model is loaded";
            return false;
        }
        const std::int64_t shape[3] = {3, input.width, input.height};
        Tensor picture(sd_tensor_create(SD_TENSOR_U8, 3, shape, input.rgb.data(), input.rgb.size()));
        if (!picture) {
            error = lastError("the picture could not be handed to the runtime");
            return false;
        }
        Options options(sd_img_gen_opt_create());
        sd_opt_t* o = options.get();
        // (The schedule begun at the share itself, where it is known: the file comment.)
        static const bool wholeSteps = std::getenv("POSESTUDIO_ENHANCE_WHOLE_STEPS") != nullptr;
        const bool ownSchedule = !wholeSteps && isFlux2(m_family) && request.steps >= 1 && request.denoise > 0.0
                                 && request.denoise < 1.0;
        bool ok = sd_opt_set_string(o, "prompt", request.prompt.c_str()) == SD_STATUS_OK
               && sd_opt_set_string(o, "negative_prompt", request.negative.c_str()) == SD_STATUS_OK
               && sd_opt_set_int(o, "width", input.width) == SD_STATUS_OK
               && sd_opt_set_int(o, "height", input.height) == SD_STATUS_OK
               && sd_opt_set_int(o, "seed", request.seed) == SD_STATUS_OK
               && sd_opt_set_float(o, "strength", ownSchedule ? 1.0 : request.denoise) == SD_STATUS_OK
               && sd_opt_set_tensor(o, "init_image", picture.get()) == SD_STATUS_OK
               && sd_opt_set_int(o, "sample.steps", request.steps) == SD_STATUS_OK
               && sd_opt_set_string(o, "sample.method", request.sampler.c_str()) == SD_STATUS_OK
               && sd_opt_set_float(o, "sample.guidance.txt_cfg", request.cfg) == SD_STATUS_OK;
        if (ok && ownSchedule) {
            const std::vector<float> sigmas = flux2Sigmas(request.steps, request.denoise, input.width, input.height);
            ok = sd_opt_set_floats(o, "sample.sigmas", sigmas.data(), sigmas.size()) == SD_STATUS_OK;
            std::string line = "the schedule begun at " + std::to_string(request.denoise) + ":";
            for (const float sigma : sigmas) {
                line += " " + std::to_string(sigma);
            }
            logLine(line);
        }
        if (ok && request.recipe == kRecipeEdit) {
            const sd_tensor_t* references[1] = {picture.get()};
            ok = sd_opt_set_tensors(o, "ref_images", references, 1) == SD_STATUS_OK;
        }
        if (ok && !request.loras.empty()) {
            // (The runtime copies the paths: the request outlives the call anyway.)
            std::vector<sd_lora_t> loras;
            loras.reserve(request.loras.size());
            for (const RunLora& lora : request.loras) {
                loras.push_back({false, static_cast<float>(lora.weight), lora.path.c_str()});
                logLine("with the LoRA " + lora.path + " at " + std::to_string(lora.weight));
            }
            ok = sd_opt_set_loras(o, "loras", loras.data(), loras.size()) == SD_STATUS_OK;
        }
        if (!ok) {
            error = lastError("a run option was refused");
            return false;
        }
        m_progress = &progress;
        sd_result_t* raw = nullptr;
        const sd_status_t status = sd_generate_image(m_context, o, &raw);
        m_progress = nullptr;
        Result result(raw);
        if (status != SD_STATUS_OK || !result || sd_result_get_image_count(result.get()) < 1) {
            error = lastError("the run failed");
            return false;
        }
        const sd_tensor_t* image = sd_result_get_image(result.get(), 0);
        if (image == nullptr || sd_tensor_rank(image) < 3 || sd_tensor_type(image) != SD_TENSOR_U8) {
            error = "the runtime gave no picture";
            return false;
        }
        const int channels = static_cast<int>(sd_tensor_dim(image, 0));
        const int width = static_cast<int>(sd_tensor_dim(image, 1));
        const int height = static_cast<int>(sd_tensor_dim(image, 2));
        if (channels < 3 || width <= 0 || height <= 0) {
            error = "the runtime gave no RGB picture";
            return false;
        }
        const auto* data = static_cast<const std::uint8_t*>(sd_tensor_data(image));
        output.width = width;
        output.height = height;
        output.rgb.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
        for (std::size_t pixel = 0, count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height); pixel < count; ++pixel) {
            for (int channel = 0; channel < 3; ++channel) {
                output.rgb[pixel * 3 + static_cast<std::size_t>(channel)] = data[pixel * static_cast<std::size_t>(channels) + static_cast<std::size_t>(channel)];
            }
        }
        return true;
    }

private:
    static void progressCallback(const sd_generation_progress_t* event, void* data) {
        auto* engine = static_cast<SdEngine*>(data);
        if (event == nullptr || engine == nullptr || engine->m_progress == nullptr || event->stage == nullptr) {
            return;
        }
        const auto clamp = [](std::int64_t value) {
            return static_cast<int>(std::max<std::int64_t>(0, std::min<std::int64_t>(value, 1 << 30)));
        };
        (*engine->m_progress)(event->stage, clamp(event->completed), clamp(event->total));
    }

    void unload() {
        if (m_context != nullptr) {
            sd_ctx_free(m_context);
            m_context = nullptr;
        }
    }

    sd_ctx_t* m_context = nullptr;
    std::string m_family; ///< the runtime's name of the loaded model (load)
    const Progress* m_progress = nullptr;
};

} // namespace

int main() {
    prepareHelperProcess();
    sd_set_log_callback(logCallback, nullptr, false);
    SdEngine engine;
    const int code = runHelperLoop(engine);
    sd_set_log_callback(nullptr, nullptr, false);
    return code;
}

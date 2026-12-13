// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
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
 * Built only with -DPOSESTUDIO_WITH_AI_ENHANCE=ON (cmake/EnhanceEngine.cmake), in a build tree
 * of its own with stable-diffusion.cpp's flags.
 */

#include "helperloop.h"

#include <stable-diffusion.h>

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
        bool ok = sd_opt_set_string(o, "prompt", request.prompt.c_str()) == SD_STATUS_OK
               && sd_opt_set_string(o, "negative_prompt", request.negative.c_str()) == SD_STATUS_OK
               && sd_opt_set_int(o, "width", input.width) == SD_STATUS_OK
               && sd_opt_set_int(o, "height", input.height) == SD_STATUS_OK
               && sd_opt_set_int(o, "seed", request.seed) == SD_STATUS_OK
               && sd_opt_set_float(o, "strength", request.denoise) == SD_STATUS_OK
               && sd_opt_set_tensor(o, "init_image", picture.get()) == SD_STATUS_OK
               && sd_opt_set_int(o, "sample.steps", request.steps) == SD_STATUS_OK
               && sd_opt_set_string(o, "sample.method", request.sampler.c_str()) == SD_STATUS_OK
               && sd_opt_set_float(o, "sample.guidance.txt_cfg", request.cfg) == SD_STATUS_OK;
        if (ok && request.recipe == kRecipeEdit) {
            const sd_tensor_t* references[1] = {picture.get()};
            ok = sd_opt_set_tensors(o, "ref_images", references, 1) == SD_STATUS_OK;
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

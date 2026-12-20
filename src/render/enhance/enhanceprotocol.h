// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file enhanceprotocol.h
 * @brief THE AI ENHANCE PROTOCOL: what the application and the enhance helper say to each other.
 *
 * The AI Enhance pass runs in a HELPER PROCESS (`PoseStudioEnhance`, engines/enhance/), not in
 * the application: its runtime (stable-diffusion.cpp, ggml) ends the process on an assert or a
 * failed allocation, and that must never take the scene down; killing the helper is also how a
 * run is cancelled and how its graphics memory is given back. This header is the one statement
 * of how the two talk. It is read by both sides — the application's LocalEnhanceBackend
 * (Qt), the helper's command loop (engines/enhance/helperloop.cpp, std only) and the test
 * helper (tools/enhance/fakehelper.cpp) — so it is Qt-free: std and nlohmann/json, header-only.
 *
 * THE WIRE. One JSON object a line, UTF-8, '\n' at the end (a '\r' before it is ignored): the
 * application writes COMMANDS to the helper's standard input, the helper writes EVENTS to its
 * standard output, and its standard error is log text for people (the application keeps the
 * last lines of it for a failure's message). Pictures never travel through the pipe: they are
 * PNG files in a folder of the run's own, named by path.
 *
 *   helper starts               -> {"event":"ready","protocol":2,"helper":"<name and version>",
 *                                   "devices":[{"name":"Vulkan0","description":…,"totalBytes":…,"freeBytes":…}]}
 *   {"cmd":"probe","id":1,"file":"<model file>"}
 *                               -> {"event":"probed","id":1,"kind":"model","family":"<the runtime's name
 *                                   for it>","complete":<bool>,"parts":{"diffusion":…,"vae":…,"textEncoder":…},
 *                                   "format":"gguf"|"safetensors","architecture":…,"tensors":…,
 *                                   "shapes":[[out,in],…]}
 *                                  (complete: the file carries its own text encoder and VAE —
 *                                  read from its tensors' names, engines/enhance/modelfile.h; a
 *                                  text encoder or a VAE alone is an error: no model)
 *                               -> {"event":"probed","id":1,"kind":"lora","family":"",…,"shapes":[[out,in],…]}
 *                                  (a LoRA: no model, read from its header alone, never by the runtime)
 *                                  SHAPES are the sizes of the layers — (outputs, inputs), distinct,
 *                                  sorted — a model's diffusion weights, or the layers a LoRA changes:
 *                                  a LoRA fits a model whose layers have its sizes (modelfile.h)
 *   {"cmd":"load","id":2,"files":{"diffusion":…,"textEncoder":…,"vae":…},
 *    "backend":"","flashAttention":true,"maxVramGiB":0}
 *                               -> {"event":"loaded","id":2,"family":…,"seconds":…}
 *   {"cmd":"run","id":3,"input":…,"output":…,"recipe":"edit","prompt":…,"negative":"",
 *    "denoise":0.6,"steps":8,"cfg":1,"sampler":"euler","seed":42,"maxPixels":1048576,
 *    "loras":[{"path":…,"weight":1.0},…]}
 *                                  (loras: applied to the loaded model for this run alone, each at
 *                                  its weight — the runtime's multiplier; none, or no field: none)
 *                               -> {"event":"progress","id":3,"stage":"sampling","step":2,"steps":5}
 *                                  … (none or many)
 *                               -> {"event":"done","id":3,"output":…,"width":…,"height":…,"seconds":…}
 *   {"cmd":"quit"}              -> the helper exits with code 0
 *
 * Any command that fails is answered by {"event":"error","id":<its id, or null>,
 * "code":"<one of kError*>","message":"<for a person>"} and the helper goes on reading: a bad
 * line is never the end of the helper. `id` is the application's own number for a command; the
 * helper echoes it in every event about that command and never reads it otherwise.
 *
 * WHAT THE HELPER STATE IS: at most one model is loaded (a `load` replaces it); a `run` before
 * any `load` is an error (kErrorNotLoaded). Commands are handled one at a time, in order — a
 * command sent during a run is read when the run has ended. There is no cancel command: the
 * application KILLS the helper (and starts it again for the next run).
 *
 * THE PICTURE. `input` is a PNG of the display picture (8 bit sRGB; an alpha channel is
 * ignored). The helper works at generationSize(width, height, maxPixels) below — scaled down to
 * at most maxPixels and to whole multiples of 16 — and writes `output` AT THAT SIZE (the
 * `done` event says it); the application scales it back to the render's size. Both helpers use
 * the same rule, from here.
 *
 * VERSIONS. kProtocolVersion is in the `ready` event; the application refuses a helper that
 * speaks another (an engine folder from another build). Change it whenever a field changes
 * meaning or a required one is added; an optional field may be added without a change (each
 * side ignores what it does not know, and a missing optional field takes the default below).
 */

#ifndef POSESTUDIO_ENHANCEPROTOCOL_H
#define POSESTUDIO_ENHANCEPROTOCOL_H

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

namespace pose::enhance {

/// The protocol's version, in the `ready` event. See the file comment. (2, 2026-12-13: a LoRA is
/// probed as one, every probe gives the layers' shapes, a run may name LoRAs.)
inline constexpr int kProtocolVersion = 2;

// ---- the names ------------------------------------------------------------------------------

inline constexpr const char* kCmdProbe = "probe";
inline constexpr const char* kCmdLoad = "load";
inline constexpr const char* kCmdRun = "run";
inline constexpr const char* kCmdQuit = "quit";

inline constexpr const char* kEventReady = "ready";
inline constexpr const char* kEventProbed = "probed";
inline constexpr const char* kEventLoaded = "loaded";
inline constexpr const char* kEventProgress = "progress";
inline constexpr const char* kEventDone = "done";
inline constexpr const char* kEventError = "error";

/// A line that is no JSON object.
inline constexpr const char* kErrorBadJson = "bad-json";
/// An object with no `cmd`, or a `cmd` the helper does not know.
inline constexpr const char* kErrorBadCommand = "bad-command";
/// A known command whose fields are missing or out of range.
inline constexpr const char* kErrorBadRequest = "bad-request";
/// A `run` before any `load` (or after a `load` that failed).
inline constexpr const char* kErrorNotLoaded = "not-loaded";
/// A model the runtime would not take (a missing file, a family it does not know).
inline constexpr const char* kErrorLoadFailed = "load-failed";
/// The input picture could not be read.
inline constexpr const char* kErrorInput = "input";
/// The output picture could not be written.
inline constexpr const char* kErrorOutput = "output";
/// The runtime failed during a run.
inline constexpr const char* kErrorRunFailed = "run-failed";
/// A LoRA a run names is not there.
inline constexpr const char* kErrorLora = "lora";

/// What a `probed` event says a file is.
inline constexpr const char* kKindModel = "model";
inline constexpr const char* kKindLora = "lora";

/// The most LoRAs one run may name, and the most a LoRA's weight may be either way.
inline constexpr std::size_t kMostLoras = 8;
inline constexpr double kMostLoraWeight = 4.0;

/// The recipes a `run` names. EDIT: the picture is the starting point AND a reference the
/// model sees beside the instruction (an edit model: what Milestone 0 chose). IMG2IMG: the
/// picture is the starting point only (any image model).
inline constexpr const char* kRecipeEdit = "edit";
inline constexpr const char* kRecipeImg2Img = "img2img";

// ---- the requests ---------------------------------------------------------------------------

/// What `load` names: the model's files and how to run it.
struct LoadRequest {
    std::string diffusion;    ///< the model file (GGUF or safetensors); required — a diffusion
                              ///< model alone, or with no textEncoder a whole checkpoint
    std::string textEncoder;  ///< the text encoder ("llm" in stable-diffusion.cpp); "" = the
                              ///< model file carries its own (engines/enhance/helperloop.h's
                              ///< modelFileOption)
    std::string vae;          ///< the VAE; may be "" (a single-file checkpoint carries its own)
    std::string backend;      ///< the runtime's device name; "" = its best device
    bool flashAttention = true;
    double maxVramGiB = 0.0;  ///< 0 = no limit (the runtime then fits what it can)
};

/// A LoRA a `run` applies: its file and its weight (the runtime's multiplier: 1 = as trained).
struct RunLora {
    std::string path;
    double weight = 1.0;
};

/// What `run` names: the pictures and the recipe's numbers.
struct RunRequest {
    std::string input;                ///< the PNG to enhance; required
    std::string output;               ///< where the result is written as PNG; required
    std::string recipe = kRecipeEdit; ///< kRecipeEdit or kRecipeImg2Img
    std::string prompt;               ///< the instruction or prompt
    std::string negative;             ///< the negative prompt ("" for none)
    double denoise = 0.6;             ///< how much of the picture is re-made, 0 < denoise <= 1
    int steps = 8;                    ///< sampling steps at a denoise of 1
    double cfg = 1.0;                 ///< classifier-free guidance on the text
    std::string sampler = "euler";    ///< the runtime's sampler name
    std::int64_t seed = 42;
    std::int64_t maxPixels = 1048576; ///< the largest picture the model is run at
    std::vector<RunLora> loras;       ///< applied for this run alone (at most kMostLoras)
};

// ---- JSON ---------------------------------------------------------------------------------------

/// One line of the wire: @p object as compact JSON and a '\n'.
inline std::string toLine(const nlohmann::json& object) {
    return object.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

inline nlohmann::json toJson(const LoadRequest& request) {
    return nlohmann::json{
        {"files", {{"diffusion", request.diffusion}, {"textEncoder", request.textEncoder}, {"vae", request.vae}}},
        {"backend", request.backend},
        {"flashAttention", request.flashAttention},
        {"maxVramGiB", request.maxVramGiB},
    };
}

inline nlohmann::json toJson(const RunRequest& request) {
    nlohmann::json loras = nlohmann::json::array();
    for (const RunLora& lora : request.loras) {
        loras.push_back({{"path", lora.path}, {"weight", lora.weight}});
    }
    return nlohmann::json{
        {"input", request.input},       {"output", request.output},   {"recipe", request.recipe},
        {"prompt", request.prompt},     {"negative", request.negative}, {"denoise", request.denoise},
        {"steps", request.steps},       {"cfg", request.cfg},         {"sampler", request.sampler},
        {"seed", request.seed},         {"maxPixels", request.maxPixels}, {"loras", loras},
    };
}

namespace detail {

/// Reads the optional field @p key of @p object into @p out when it is there and of @p out's
/// kind; false (and @p error says which field) when it is there and of another kind.
template <typename T>
inline bool optionalField(const nlohmann::json& object, const char* key, T& out, std::string& error) {
    const auto it = object.find(key);
    if (it == object.end() || it->is_null()) {
        return true;
    }
    bool kind = false;
    if constexpr (std::is_same_v<T, std::string>) {
        kind = it->is_string();
    } else if constexpr (std::is_same_v<T, bool>) {
        kind = it->is_boolean();
    } else {
        kind = it->is_number();
    }
    if (!kind) {
        error = std::string("the field \"") + key + "\" is of the wrong kind";
        return false;
    }
    out = it->get<T>();
    return true;
}

} // namespace detail

/// Reads a `load` command's fields. False, with @p error saying why, when one is missing or wrong.
inline bool fromJson(const nlohmann::json& command, LoadRequest& out, std::string& error) {
    LoadRequest request;
    const auto files = command.find("files");
    if (files == command.end() || !files->is_object()) {
        error = "load names no \"files\"";
        return false;
    }
    if (!detail::optionalField(*files, "diffusion", request.diffusion, error)
        || !detail::optionalField(*files, "textEncoder", request.textEncoder, error)
        || !detail::optionalField(*files, "vae", request.vae, error)
        || !detail::optionalField(command, "backend", request.backend, error)
        || !detail::optionalField(command, "flashAttention", request.flashAttention, error)
        || !detail::optionalField(command, "maxVramGiB", request.maxVramGiB, error)) {
        return false;
    }
    if (request.diffusion.empty()) {
        error = "load names no diffusion model";
        return false;
    }
    if (!std::isfinite(request.maxVramGiB) || request.maxVramGiB < 0.0) {
        error = "maxVramGiB must be 0 or more";
        return false;
    }
    out = request;
    return true;
}

/// Reads a `run` command's fields. False, with @p error saying why, when one is missing or out
/// of range.
inline bool fromJson(const nlohmann::json& command, RunRequest& out, std::string& error) {
    RunRequest request;
    if (!detail::optionalField(command, "input", request.input, error)
        || !detail::optionalField(command, "output", request.output, error)
        || !detail::optionalField(command, "recipe", request.recipe, error)
        || !detail::optionalField(command, "prompt", request.prompt, error)
        || !detail::optionalField(command, "negative", request.negative, error)
        || !detail::optionalField(command, "denoise", request.denoise, error)
        || !detail::optionalField(command, "steps", request.steps, error)
        || !detail::optionalField(command, "cfg", request.cfg, error)
        || !detail::optionalField(command, "sampler", request.sampler, error)
        || !detail::optionalField(command, "seed", request.seed, error)
        || !detail::optionalField(command, "maxPixels", request.maxPixels, error)) {
        return false;
    }
    if (request.input.empty() || request.output.empty()) {
        error = "run needs an \"input\" and an \"output\"";
        return false;
    }
    if (request.recipe != kRecipeEdit && request.recipe != kRecipeImg2Img) {
        error = "run names an unknown recipe \"" + request.recipe + "\"";
        return false;
    }
    if (!std::isfinite(request.denoise) || request.denoise <= 0.0 || request.denoise > 1.0) {
        error = "denoise must be above 0 and at most 1";
        return false;
    }
    if (request.steps < 1 || request.steps > 1000) {
        error = "steps must be 1 to 1000";
        return false;
    }
    if (!std::isfinite(request.cfg) || request.cfg < 0.0) {
        error = "cfg must be 0 or more";
        return false;
    }
    if (request.maxPixels < 64 * 64) {
        error = "maxPixels must be at least 4096";
        return false;
    }
    const auto loras = command.find("loras");
    if (loras != command.end() && !loras->is_null()) {
        if (!loras->is_array()) {
            error = "the field \"loras\" is of the wrong kind";
            return false;
        }
        if (loras->size() > kMostLoras) {
            error = "a run may name at most " + std::to_string(kMostLoras) + " LoRAs";
            return false;
        }
        for (const nlohmann::json& item : *loras) {
            RunLora lora;
            if (!item.is_object()) {
                error = "a LoRA of \"loras\" is no object";
                return false;
            }
            if (!detail::optionalField(item, "path", lora.path, error)
                || !detail::optionalField(item, "weight", lora.weight, error)) {
                return false;
            }
            if (lora.path.empty()) {
                error = "a LoRA of \"loras\" names no \"path\"";
                return false;
            }
            if (!std::isfinite(lora.weight) || std::abs(lora.weight) > kMostLoraWeight) {
                error = "a LoRA's weight must be within -4 and 4";
                return false;
            }
            request.loras.push_back(lora);
        }
    }
    out = request;
    return true;
}

/// An `error` event.
inline nlohmann::json errorEvent(const nlohmann::json& id, const char* code, const std::string& message) {
    return nlohmann::json{{"event", kEventError}, {"id", id}, {"code", code}, {"message", message}};
}

// ---- the picture's size -------------------------------------------------------------------------

struct PictureSize {
    int width = 0;
    int height = 0;
};

/// The size a picture of @p width × @p height is run at: scaled down (never up) to at most
/// @p maxPixels with its shape kept, then each side down to a whole multiple of 16 (the latent
/// grids of the models this runs want it), and never under 64. See the file comment.
inline PictureSize generationSize(int width, int height, std::int64_t maxPixels) {
    if (width <= 0 || height <= 0) {
        return {};
    }
    double scale = 1.0;
    const double pixels = static_cast<double>(width) * static_cast<double>(height);
    if (maxPixels > 0 && pixels > static_cast<double>(maxPixels)) {
        scale = std::sqrt(static_cast<double>(maxPixels) / pixels);
    }
    const auto side = [scale](int length) {
        const int scaled = static_cast<int>(std::floor(static_cast<double>(length) * scale));
        return std::max(64, scaled / 16 * 16);
    };
    return {side(width), side(height)};
}

} // namespace pose::enhance

#endif // POSESTUDIO_ENHANCEPROTOCOL_H

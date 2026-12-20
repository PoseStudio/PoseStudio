// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file helperloop.cpp
 * @brief The enhance helper's command loop and picture files (helperloop.h).
 *
 * stb's image reader, writer and resizer are compiled HERE, as static functions of this file
 * (STB_*_STATIC): the runtime the real helper links compiles stb's reader and writer too, and
 * two copies of the same external names would not link — static ones never meet.
 */

#include "helperloop.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <system_error>
#include <iostream>
#include <mutex>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif

// stb, compiled here (see the file comment). UTF-8 paths on Windows: stb converts them itself.
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_WINDOWS_UTF8
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBIW_WINDOWS_UTF8
#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
// (Third-party code compiled in this file: its warnings are not ours. The application's build
// marks stb's folder a system one; the helper's own build tree cannot, since stable-diffusion.cpp
// puts a folder of its own with an stb in it on the include path before it — so here, too.)
#if defined(_MSC_VER)
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wall"
#pragma GCC diagnostic ignored "-Wextra"
#endif
#include <stb_image.h>
#include <stb_image_resize2.h>
#include <stb_image_write.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace pose::enhance {

namespace {

std::mutex& outputLock() {
    static std::mutex lock;
    return lock;
}

/// Writes one event line to standard output, whole, and flushes it: the application reads the
/// line the moment it is written.
void sendEvent(const nlohmann::json& event) {
    const std::string line = toLine(event);
    std::lock_guard<std::mutex> guard(outputLock());
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fflush(stdout);
}

/// @p text cut to a length a message can carry.
std::string clipped(const std::string& text, std::size_t most = 160) {
    if (text.size() <= most) {
        return text;
    }
    return text.substr(0, most) + "...";
}

double secondsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

bool fileThere(const std::string& path) {
    std::error_code code;
    return std::filesystem::is_regular_file(std::filesystem::u8path(path), code);
}

/// A header's shapes as the `probed` event gives them: [[out, in], ...].
nlohmann::json shapesJson(const ModelFileInfo& info) {
    nlohmann::json shapes = nlohmann::json::array();
    for (const LayerShape& shape : info.shapes) {
        shapes.push_back({shape[0], shape[1]});
    }
    return shapes;
}

void handleProbe(HelperEngine& engine, const nlohmann::json& command, const nlohmann::json& id) {
    const auto file = command.find("file");
    if (file == command.end() || !file->is_string() || file->get<std::string>().empty()) {
        sendEvent(errorEvent(id, kErrorBadRequest, "probe names no \"file\""));
        return;
    }
    const std::string path = file->get<std::string>();
    std::string family;
    std::string error;
    ModelFileInfo info;
    bool read = false;
    try {
        read = readModelFile(path, info, error);
    } catch (const std::exception& exception) {
        // (No room for a header, a path the file system will not take: this file is no model, and
        // the helper goes on to the next — uncaught, it ended the helper and cost a new one.)
        error = exception.what();
    }
    if (!read) {
        sendEvent(errorEvent(id, kErrorLoadFailed, error.empty() ? "the file could not be read" : error));
        return;
    }
    if (info.lora) {
        // A LoRA: no model, read from its header alone (the runtime is never asked: it takes a
        // LoRA only with a model). Its shapes say which models it fits (modelfile.h).
        sendEvent({{"event", kEventProbed}, {"id", id}, {"kind", kKindLora}, {"family", ""}, {"complete", false},
                   {"parts", {{"diffusion", false}, {"vae", false}, {"textEncoder", false}}}, {"format", info.format},
                   {"architecture", info.architecture}, {"tensors", info.tensors}, {"shapes", shapesJson(info)}});
        return;
    }
    if (info.partOnly()) {
        const char* what = info.textEncoder ? "a text encoder" : "a VAE";
        sendEvent(errorEvent(id, kErrorLoadFailed, std::string(what) + ", not a model: " + path));
        return;
    }
    bool ok = false;
    try {
        ok = engine.probe(path, info, family, error);
    } catch (const std::exception& exception) {
        error = exception.what();
    }
    if (!ok) {
        sendEvent(errorEvent(id, kErrorLoadFailed, error.empty() ? "the file is no model this helper reads" : error));
        return;
    }
    sendEvent({{"event", kEventProbed}, {"id", id}, {"kind", kKindModel}, {"family", family}, {"complete", info.complete()},
               {"parts", {{"diffusion", info.diffusion}, {"vae", info.vae}, {"textEncoder", info.textEncoder}}},
               {"format", info.format}, {"architecture", info.architecture}, {"tensors", info.tensors},
               {"shapes", shapesJson(info)}});
}

/// @p loaded becomes whether a model is loaded — unless the command is malformed, which leaves
/// the engine (and the model it has) untouched.
void handleLoad(HelperEngine& engine, const nlohmann::json& command, const nlohmann::json& id, bool& loaded) {
    LoadRequest request;
    std::string error;
    if (!fromJson(command, request, error)) {
        sendEvent(errorEvent(id, kErrorBadRequest, error));
        return;
    }
    loaded = false;
    const auto start = std::chrono::steady_clock::now();
    std::string family;
    bool ok = false;
    try {
        ok = engine.load(request, family, error);
    } catch (const std::exception& exception) {
        error = exception.what();
    }
    if (!ok) {
        sendEvent(errorEvent(id, kErrorLoadFailed, error.empty() ? "the model could not be loaded" : error));
        return;
    }
    loaded = true;
    logLine("loaded " + family + " (" + request.diffusion + ")");
    sendEvent({{"event", kEventLoaded}, {"id", id}, {"family", family}, {"seconds", secondsSince(start)}});
}

void handleRun(HelperEngine& engine, const nlohmann::json& command, const nlohmann::json& id) {
    RunRequest request;
    std::string error;
    if (!fromJson(command, request, error)) {
        sendEvent(errorEvent(id, kErrorBadRequest, error));
        return;
    }
    for (const RunLora& lora : request.loras) {
        if (!fileThere(lora.path)) {
            sendEvent(errorEvent(id, kErrorLora, "no such LoRA file: " + lora.path));
            return;
        }
    }
    const auto start = std::chrono::steady_clock::now();
    Picture input;
    if (!readPicture(request.input, input, error)) {
        sendEvent(errorEvent(id, kErrorInput, error));
        return;
    }
    const PictureSize size = generationSize(input.width, input.height, request.maxPixels);
    if (size.width != input.width || size.height != input.height) {
        input = resizePicture(input, size.width, size.height);
    }
    Picture output;
    bool ok = false;
    try {
        ok = engine.run(request, input, output,
                        [&id](const std::string& stage, int step, int steps) {
                            sendEvent({{"event", kEventProgress}, {"id", id}, {"stage", stage},
                                       {"step", step}, {"steps", steps}});
                        },
                        error);
    } catch (const std::exception& exception) {
        error = exception.what();
    }
    if (!ok) {
        sendEvent(errorEvent(id, kErrorRunFailed, error.empty() ? "the run failed" : error));
        return;
    }
    if (!writePicture(request.output, output, error)) {
        sendEvent(errorEvent(id, kErrorOutput, error));
        return;
    }
    sendEvent({{"event", kEventDone}, {"id", id}, {"output", request.output}, {"width", output.width},
               {"height", output.height}, {"seconds", secondsSince(start)}});
}

} // namespace

bool readPicture(const std::string& path, Picture& out, std::string& error) {
    int width = 0;
    int height = 0;
    int channels = 0;
    stbi_uc* pixels = stbi_load(path.c_str(), &width, &height, &channels, 3);
    if (pixels == nullptr) {
        const char* reason = stbi_failure_reason();
        error = "could not read the picture " + path + (reason != nullptr ? std::string(" (") + reason + ")" : std::string());
        return false;
    }
    out.width = width;
    out.height = height;
    out.rgb.assign(pixels, pixels + static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
    stbi_image_free(pixels);
    return true;
}

bool writePicture(const std::string& path, const Picture& picture, std::string& error) {
    if (picture.width <= 0 || picture.height <= 0
        || picture.rgb.size() != static_cast<std::size_t>(picture.width) * static_cast<std::size_t>(picture.height) * 3) {
        error = "the result is no picture";
        return false;
    }
    if (stbi_write_png(path.c_str(), picture.width, picture.height, 3, picture.rgb.data(), picture.width * 3) == 0) {
        error = "could not write the picture " + path;
        return false;
    }
    return true;
}

Picture resizePicture(const Picture& picture, int width, int height) {
    Picture out;
    out.width = width;
    out.height = height;
    out.rgb.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 3);
    stbir_resize_uint8_srgb(picture.rgb.data(), picture.width, picture.height, picture.width * 3, out.rgb.data(),
                            width, height, width * 3, STBIR_RGB);
    return out;
}

void logLine(const std::string& text) {
    const std::string line = text + "\n";
    std::lock_guard<std::mutex> guard(outputLock());
    std::fwrite(line.data(), 1, line.size(), stderr);
    std::fflush(stderr);
}

void prepareHelperProcess() {
#if defined(_WIN32)
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    // No dialog when the helper fails: not the system's for a crash, not the C runtime's for an
    // abort (the runtime aborts on an assert or a failed allocation). The application sees the
    // process end and reports it.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
}

int runHelperLoop(HelperEngine& engine, int protocolVersion) {
    sendEvent({{"event", kEventReady}, {"protocol", protocolVersion}, {"helper", engine.name()}, {"devices", engine.devices()}});
    bool loaded = false;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.find_first_not_of(" \t") == std::string::npos) {
            continue;
        }
        const nlohmann::json command = nlohmann::json::parse(line, nullptr, false);
        if (command.is_discarded() || !command.is_object()) {
            sendEvent(errorEvent(nullptr, kErrorBadJson, "not a JSON object: " + clipped(line)));
            continue;
        }
        const nlohmann::json id = command.contains("id") ? command["id"] : nlohmann::json();
        const auto name = command.find("cmd");
        if (name == command.end() || !name->is_string()) {
            sendEvent(errorEvent(id, kErrorBadCommand, "the line names no \"cmd\""));
            continue;
        }
        const std::string cmd = name->get<std::string>();
        if (cmd == kCmdQuit) {
            break;
        } else if (cmd == kCmdProbe) {
            handleProbe(engine, command, id);
        } else if (cmd == kCmdLoad) {
            handleLoad(engine, command, id, loaded);
        } else if (cmd == kCmdRun) {
            if (!loaded) {
                sendEvent(errorEvent(id, kErrorNotLoaded, "no model is loaded"));
                continue;
            }
            handleRun(engine, command, id);
        } else {
            sendEvent(errorEvent(id, kErrorBadCommand, "unknown command \"" + clipped(cmd, 40) + "\""));
        }
    }
    return 0;
}

} // namespace pose::enhance

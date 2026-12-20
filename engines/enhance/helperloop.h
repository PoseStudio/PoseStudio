// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file helperloop.h
 * @brief The enhance helper's command loop and picture files, shared by the real helper and the
 *        test helper.
 *
 * Both helper programs — PoseStudioEnhance (engines/enhance/enhancehelper.cpp: the pass made by
 * stable-diffusion.cpp) and PoseStudioEnhanceFake (tools/enhance/fakehelper.cpp: a stand-in for
 * the tests, which only alters the picture) — are this loop over an ENGINE of their own. So the
 * tests exercise the real helper's protocol code (src/render/enhance/enhanceprotocol.h): the
 * reading of a line, the answer to a bad one, the order of the events, the picture's size and
 * files — everything but the generation itself.
 *
 * Std only (with nlohmann/json and stb, compiled here): no Qt. One thread — a run blocks the
 * loop, and is cancelled by killing the process.
 */

#ifndef POSESTUDIO_ENHANCE_HELPERLOOP_H
#define POSESTUDIO_ENHANCE_HELPERLOOP_H

#include "enhanceprotocol.h"
#include "modelfile.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace pose::enhance {

/// A picture in memory: 8-bit RGB, three bytes a pixel, rows top first.
struct Picture {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgb;
};

/// Reads the PNG (or any picture stb reads) at the UTF-8 @p path as RGB; an alpha channel is
/// dropped. False, with @p error saying why, on failure.
bool readPicture(const std::string& path, Picture& out, std::string& error);
/// Writes @p picture to the UTF-8 @p path as PNG. False, with @p error saying why, on failure.
bool writePicture(const std::string& path, const Picture& picture, std::string& error);
/// @p picture scaled to @p width × @p height (sRGB-correct filtering).
Picture resizePicture(const Picture& picture, int width, int height);

/// Writes one line to the helper's log (its standard error).
void logLine(const std::string& text);

/// The runtime's option for the model file of @p request. A file that comes with NO text encoder
/// carries its own (the model store hands one over only for such a file: a whole checkpoint,
/// with its text encoders and usually its VAE) and is stable-diffusion.cpp's "model_path" —
/// every part read from it, a VAE given beside it taking the place of its own. One that comes
/// with a text encoder is a diffusion model alone: "diffusion_model_path", the text encoder its
/// "llm_path". (Handed over as a diffusion model alone, a whole checkpoint has no text encoder
/// at all, and the runtime refuses it at the first run: "a checkpoint or text encoder path is
/// required".) The real helper and the stand-in read the one rule.
inline const char* modelFileOption(const LoadRequest& request) {
    return request.textEncoder.empty() ? "model_path" : "diffusion_model_path";
}

/// What makes the picture: the runtime, or the tests' stand-in.
class HelperEngine {
public:
    virtual ~HelperEngine() = default;

    /// Names the helper in the `ready` event ("<program> <version>").
    virtual std::string name() const = 0;
    /// The devices it can run on, for the `ready` event: an array of {"name", "description",
    /// "totalBytes", "freeBytes"} (empty when it cannot say).
    virtual nlohmann::json devices() const { return nlohmann::json::array(); }
    /// The family of the model file @p file (`probed`'s), whose header — @p info — has been read
    /// and holds no LoRA (a LoRA is answered from its header, never by the engine). False, with
    /// @p error, when it is no model the engine runs.
    virtual bool probe(const std::string& file, const ModelFileInfo& info, std::string& family, std::string& error) = 0;
    /// Makes @p request the loaded model (the one before is let go of first). @p family says
    /// what was loaded. False, with @p error, on failure — then no model is loaded.
    virtual bool load(const LoadRequest& request, std::string& family, std::string& error) = 0;
    /// Called with (stage, step, steps) as a run goes on.
    using Progress = std::function<void(const std::string& stage, int step, int steps)>;
    /// Makes @p output from @p input — already at the run's size — as @p request says, with its
    /// LoRAs applied for this run alone (their files are there: the loop has looked). False, with
    /// @p error, on failure.
    virtual bool run(const RunRequest& request, const Picture& input, Picture& output,
                     const Progress& progress, std::string& error) = 0;
};

/// Prepares the process for being a helper: standard input and output in binary mode (a line
/// is '\n'-ended on every platform), and on Windows no error dialog for a crash or an abort —
/// a helper that dies says so by dying, and the application reports it.
void prepareHelperProcess();

/// The command loop: announces `ready` (with @p protocolVersion — a test may give another),
/// then reads commands from standard input and answers them until `quit` or the end of the
/// input. Returns the process's exit code (0).
int runHelperLoop(HelperEngine& engine, int protocolVersion = kProtocolVersion);

} // namespace pose::enhance

#endif // POSESTUDIO_ENHANCE_HELPERLOOP_H

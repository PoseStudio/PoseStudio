// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file modelfile.cpp
 * @brief Reading a model file's header (modelfile.h).
 *
 * GGUF (version 2 and 3): "GGUF", a version, the tensor count and the metadata count (64 bit),
 * then the metadata — a key, a type and a value each; the values are skipped, but for
 * general.architecture — then the tensor table: a name, its dimensions, a type and an offset
 * each. safetensors: an 8-byte little-endian length and that many bytes of JSON, one key a
 * tensor (and "__metadata__"). Every count and length is checked against a bound before it is
 * believed: a damaged file is refused, never read past its end or into gigabytes of memory.
 */

#include "modelfile.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace pose::enhance {

namespace {

constexpr std::uint64_t kMostTensors = 1u << 20;
constexpr std::uint64_t kMostMetadata = 1u << 16;
constexpr std::uint64_t kMostString = 1u << 20;
constexpr std::uint64_t kMostArray = 1ull << 28;
constexpr std::uint64_t kMostDimensions = 8;
constexpr std::uint64_t kMostSafetensorsHeader = 256ull << 20;
constexpr std::size_t kMostShapes = 4096;

bool startsWith(const std::string& text, const char* prefix) {
    return text.rfind(prefix, 0) == 0;
}

bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

/// A little-endian reader over a stream that remembers whether everything read was there.
class Reader {
public:
    explicit Reader(std::ifstream& in) : m_in(in) {}
    bool ok() const { return m_ok; }

    template <typename T>
    T read() {
        std::array<unsigned char, sizeof(T)> bytes{};
        m_in.read(reinterpret_cast<char*>(bytes.data()), sizeof(T));
        if (!m_in) {
            m_ok = false;
            return T{};
        }
        std::uint64_t value = 0;
        for (std::size_t i = sizeof(T); i-- > 0;) {
            value = (value << 8) | bytes[i];
        }
        return static_cast<T>(value);
    }

    std::string readString() {
        const std::uint64_t length = read<std::uint64_t>();
        if (!m_ok || length > kMostString) {
            m_ok = false;
            return {};
        }
        std::string text(static_cast<std::size_t>(length), '\0');
        m_in.read(text.data(), static_cast<std::streamsize>(length));
        if (!m_in) {
            m_ok = false;
            return {};
        }
        return text;
    }

    void skip(std::uint64_t bytes) {
        if (!m_ok) {
            return;
        }
        m_in.seekg(static_cast<std::streamoff>(bytes), std::ios::cur);
        if (!m_in) {
            m_ok = false;
        }
    }

    /// Skips one GGUF metadata value of type @p type.
    void skipValue(std::uint32_t type, int depth = 0) {
        switch (type) {
        case 0: case 1: case 7: skip(1); break;            // u8, i8, bool
        case 2: case 3: skip(2); break;                    // u16, i16
        case 4: case 5: case 6: skip(4); break;            // u32, i32, f32
        case 10: case 11: case 12: skip(8); break;         // u64, i64, f64
        case 8: {                                          // string
            const std::uint64_t length = read<std::uint64_t>();
            if (!m_ok || length > kMostString) {
                m_ok = false;
                return;
            }
            skip(length);
            break;
        }
        case 9: {                                          // array
            const std::uint32_t element = read<std::uint32_t>();
            const std::uint64_t count = read<std::uint64_t>();
            if (!m_ok || count > kMostArray || depth > 2) {
                m_ok = false;
                return;
            }
            const int width = element == 0 || element == 1 || element == 7 ? 1
                            : element == 2 || element == 3                  ? 2
                            : element == 4 || element == 5 || element == 6 ? 4
                            : element == 10 || element == 11 || element == 12 ? 8
                                                                                : 0;
            if (width > 0) {
                skip(count * static_cast<std::uint64_t>(width));
            } else {
                for (std::uint64_t i = 0; i < count && m_ok; ++i) {
                    skipValue(element, depth + 1);
                }
            }
            break;
        }
        default:
            m_ok = false;
        }
    }

private:
    std::ifstream& m_in;
    bool m_ok = true;
};

bool readGguf(std::ifstream& in, ModelFileInfo& info, std::vector<TensorInfo>& tensorsOut, std::string& error) {
    Reader reader(in);
    const std::uint32_t version = reader.read<std::uint32_t>();
    const std::uint64_t tensors = reader.read<std::uint64_t>();
    const std::uint64_t metadata = reader.read<std::uint64_t>();
    if (!reader.ok() || version < 2 || version > 3 || tensors > kMostTensors || metadata > kMostMetadata) {
        error = "a GGUF header this reader does not take (version " + std::to_string(version) + ")";
        return false;
    }
    for (std::uint64_t i = 0; i < metadata && reader.ok(); ++i) {
        const std::string key = reader.readString();
        const std::uint32_t type = reader.read<std::uint32_t>();
        if (key == "general.architecture" && type == 8) {
            info.architecture = reader.readString();
        } else {
            reader.skipValue(type);
        }
    }
    tensorsOut.reserve(static_cast<std::size_t>(tensors));
    for (std::uint64_t i = 0; i < tensors && reader.ok(); ++i) {
        TensorInfo tensor;
        tensor.name = reader.readString();
        const std::uint32_t dimensions = reader.read<std::uint32_t>();
        if (dimensions > kMostDimensions) {
            error = "a damaged GGUF tensor table";
            return false;
        }
        // (GGUF gives the innermost dimension first: turned round to safetensors' order.)
        for (std::uint32_t d = 0; d < dimensions; ++d) {
            tensor.dims.insert(tensor.dims.begin(), reader.read<std::uint64_t>());
        }
        reader.skip(4 + 8); // type, offset
        tensorsOut.push_back(std::move(tensor));
    }
    if (!reader.ok()) {
        error = "a damaged or cut-short GGUF header";
        return false;
    }
    info.format = "gguf";
    return true;
}

bool readSafetensors(std::ifstream& in, std::uint64_t fileBytes, ModelFileInfo& info, std::vector<TensorInfo>& tensors,
                     std::string& error) {
    Reader reader(in);
    const std::uint64_t length = reader.read<std::uint64_t>();
    if (!reader.ok() || length < 2 || length > kMostSafetensorsHeader) {
        error = "not a safetensors file";
        return false;
    }
    // (Against the file's own size BEFORE the header's room is made: any file's first eight bytes
    // read as some length, and a text file's as hundreds of megabytes — made and zeroed, for a
    // header a few bytes of file could never hold.)
    if (fileBytes > 0 && length > fileBytes - std::min<std::uint64_t>(fileBytes, 8)) {
        error = "a cut-short safetensors header";
        return false;
    }
    std::string header(static_cast<std::size_t>(length), '\0');
    in.read(header.data(), static_cast<std::streamsize>(length));
    if (!in) {
        error = "a cut-short safetensors header";
        return false;
    }
    const nlohmann::json json = nlohmann::json::parse(header, nullptr, false);
    if (json.is_discarded() || !json.is_object()) {
        error = "a damaged safetensors header";
        return false;
    }
    tensors.reserve(json.size());
    for (auto it = json.begin(); it != json.end(); ++it) {
        if (it.key() == "__metadata__") {
            continue;
        }
        TensorInfo tensor;
        tensor.name = it.key();
        if (it->is_object()) {
            const auto shape = it->find("shape");
            if (shape != it->end() && shape->is_array() && shape->size() <= kMostDimensions) {
                for (const nlohmann::json& dim : *shape) {
                    if (dim.is_number_unsigned() || (dim.is_number_integer() && dim.get<std::int64_t>() >= 0)) {
                        tensor.dims.push_back(dim.get<std::uint64_t>());
                    }
                }
            }
        }
        tensors.push_back(std::move(tensor));
    }
    info.format = "safetensors";
    return true;
}

} // namespace

namespace {

/// What part of a model one tensor belongs to, by its name (the file comment's rules).
enum class Part { Lora, Vae, TextEncoder, StandaloneTextEncoder, StandaloneVae, Diffusion, Other };

Part partOf(const std::string& name) {
    // Every naming a pair of LoRA matrices is filed under (kDownMarkers / kUpMarkers below read
    // the same ones: a naming told here and not there would be a LoRA with no layers).
    if (startsWith(name, "lora_unet_") || startsWith(name, "lora_te") || contains(name, ".lora_up.")
        || contains(name, ".lora_down.") || contains(name, ".lora_A.") || contains(name, ".lora_B.")
        || contains(name, ".lora.up.") || contains(name, ".lora.down.") || contains(name, "_lora.up.")
        || contains(name, "_lora.down.")) {
        return Part::Lora;
    }
    if (startsWith(name, "first_stage_model.") || startsWith(name, "vae.")) {
        return Part::Vae;
    }
    if (startsWith(name, "cond_stage_model.") || startsWith(name, "conditioner.") || startsWith(name, "text_encoders.")
        || startsWith(name, "te.")) {
        return Part::TextEncoder;
    }
    if (startsWith(name, "text_model.") || startsWith(name, "encoder.block.") || startsWith(name, "model.embed_tokens.")
        || startsWith(name, "token_embd.") || startsWith(name, "blk.")) {
        // A text encoder file of its own (CLIP, T5, a language model as Hugging Face or a GGUF
        // names it): not a part of a checkpoint, and no model.
        return Part::StandaloneTextEncoder;
    }
    if (startsWith(name, "decoder.conv_in.") || startsWith(name, "encoder.conv_in.") || startsWith(name, "decoder.up_blocks.")
        || startsWith(name, "encoder.down_blocks.") || startsWith(name, "quant_conv.") || startsWith(name, "post_quant_conv.")) {
        // A VAE file of its own.
        return Part::StandaloneVae;
    }
    if (startsWith(name, "model.diffusion_model.") || startsWith(name, "diffusion_model.") || startsWith(name, "double_blocks.")
        || startsWith(name, "single_blocks.") || startsWith(name, "transformer_blocks.") || startsWith(name, "joint_blocks.")
        || startsWith(name, "input_blocks.") || startsWith(name, "middle_block.") || startsWith(name, "output_blocks.")
        || startsWith(name, "down_blocks.") || startsWith(name, "up_blocks.") || startsWith(name, "mid_block.")) {
        return Part::Diffusion;
    }
    return Part::Other;
}

/// Whether a LoRA's layer @p base (its name up to the pair's marker) is one of a TEXT ENCODER:
/// LoRAs may change the text encoder too, whose layers are none of the diffusion model's.
bool textEncoderLayer(const std::string& base) {
    std::string lower;
    lower.reserve(base.size());
    for (const char c : base) {
        lower.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c));
    }
    for (const char* prefix : {"lora_te", "text_encoder", "te.", "te1", "te2", "te_", "cond_stage_model", "conditioner",
                               "text_model", "clip_l", "clip_g", "t5xxl", "llm."}) {
        if (startsWith(lower, prefix)) {
            return true;
        }
    }
    return contains(lower, "text_model") || contains(lower, "text_encoder");
}

/// The markers a LoRA's pair of matrices are filed under: the down (inputs) and the up (outputs).
constexpr const char* kDownMarkers[] = {".lora_down.", ".lora_A.", ".lora.down.", "_lora.down."};
constexpr const char* kUpMarkers[] = {".lora_up.", ".lora_B.", ".lora.up.", "_lora.up."};

/// The layer @p name is one matrix of (its name up to the marker), or "" when it is neither.
std::string pairBase(const std::string& name, const char* const (&markers)[4]) {
    for (const char* marker : markers) {
        const std::size_t at = name.find(marker);
        if (at != std::string::npos) {
            return name.substr(0, at);
        }
    }
    return std::string();
}

/// The distinct sizes of @p shapes, sorted.
void distinctShapes(std::vector<LayerShape>& shapes) {
    std::sort(shapes.begin(), shapes.end());
    shapes.erase(std::unique(shapes.begin(), shapes.end()), shapes.end());
}

/// Adds one layer's size. The limit is on the DISTINCT sizes, so the list is thinned as it fills:
/// counted before thinning, a model of more layers than the limit lost the sizes of its last ones
/// (a checkpoint has thousands of layers and a few dozen sizes).
void addShape(std::vector<LayerShape>& shapes, std::uint64_t out, std::uint64_t in) {
    if (out == 0 || in == 0) {
        return;
    }
    if (shapes.size() >= 2 * kMostShapes) {
        distinctShapes(shapes);
        if (shapes.size() >= kMostShapes) {
            return;
        }
    }
    shapes.push_back({out, in});
}

} // namespace

void classifyTensorNames(const std::vector<std::string>& names, ModelFileInfo& info) {
    info.tensors = names.size();
    for (const std::string& name : names) {
        switch (partOf(name)) {
        case Part::Lora: info.lora = true; break;
        case Part::Vae: info.vae = true; break;
        case Part::TextEncoder: info.textEncoder = true; break;
        case Part::StandaloneTextEncoder:
            info.textEncoder = true;
            info.standalonePart = true;
            break;
        case Part::StandaloneVae:
            info.vae = true;
            info.standalonePart = true;
            break;
        case Part::Diffusion: info.diffusion = true; break;
        case Part::Other: break;
        }
    }
    if (info.lora || (info.standalonePart && !info.diffusion)) {
        info.diffusion = false;
    }
}

void classifyTensors(const std::vector<TensorInfo>& tensors, ModelFileInfo& info) {
    std::vector<std::string> names;
    names.reserve(tensors.size());
    for (const TensorInfo& tensor : tensors) {
        names.push_back(tensor.name);
    }
    classifyTensorNames(names, info);

    std::vector<LayerShape> shapes;
    if (info.lora) {
        // A LoRA's layers: each pair's up outputs and down inputs, matched by the layer's name.
        std::vector<std::pair<std::string, const TensorInfo*>> downs;
        std::vector<std::pair<std::string, const TensorInfo*>> ups;
        for (const TensorInfo& tensor : tensors) {
            if (tensor.dims.size() < 2) {
                continue;
            }
            std::string base = pairBase(tensor.name, kDownMarkers);
            if (!base.empty()) {
                if (!textEncoderLayer(base)) {
                    downs.emplace_back(base, &tensor);
                }
                continue;
            }
            base = pairBase(tensor.name, kUpMarkers);
            if (!base.empty()) {
                if (!textEncoderLayer(base)) {
                    ups.emplace_back(base, &tensor);
                }
                continue;
            }
            const std::string suffix = ".diff";
            if (tensor.name.size() > suffix.size()
                && tensor.name.compare(tensor.name.size() - suffix.size(), suffix.size(), suffix) == 0
                && !textEncoderLayer(tensor.name)) {
                addShape(shapes, tensor.dims[0], tensor.dims[1]);
            }
        }
        std::sort(ups.begin(), ups.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [base, down] : downs) {
            const auto up = std::lower_bound(ups.begin(), ups.end(), base,
                                             [](const auto& entry, const std::string& key) { return entry.first < key; });
            if (up != ups.end() && up->first == base) {
                addShape(shapes, up->second->dims[0], down->dims[1]);
            }
        }
    } else {
        // A model's diffusion layers: every weight of two dimensions or more, less a checkpoint's
        // text encoder and VAE.
        for (const TensorInfo& tensor : tensors) {
            if (tensor.dims.size() < 2) {
                continue;
            }
            const Part part = partOf(tensor.name);
            if (part == Part::Diffusion || part == Part::Other) {
                addShape(shapes, tensor.dims[0], tensor.dims[1]);
            }
        }
    }
    distinctShapes(shapes);
    if (shapes.size() > kMostShapes) {
        shapes.resize(kMostShapes);
    }
    info.shapes = std::move(shapes);
}

bool readModelFile(const std::string& path, ModelFileInfo& info, std::string& error) {
    info = ModelFileInfo();
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) {
        error = "could not open " + path;
        return false;
    }
    std::array<char, 4> magic{};
    in.read(magic.data(), 4);
    if (!in) {
        error = "not a model file (too short): " + path;
        return false;
    }
    std::vector<TensorInfo> tensors;
    bool ok = false;
    if (magic[0] == 'G' && magic[1] == 'G' && magic[2] == 'U' && magic[3] == 'F') {
        ok = readGguf(in, info, tensors, error);
    } else {
        in.seekg(0);
        std::error_code sizeError;
        const std::uintmax_t fileBytes = std::filesystem::file_size(std::filesystem::u8path(path), sizeError);
        ok = readSafetensors(in, sizeError ? 0 : static_cast<std::uint64_t>(fileBytes), info, tensors, error);
    }
    if (!ok) {
        error += ": " + path;
        return false;
    }
    classifyTensors(tensors, info);
    return true;
}

} // namespace pose::enhance

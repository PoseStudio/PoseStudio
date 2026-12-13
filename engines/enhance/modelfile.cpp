// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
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

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>

namespace pose::enhance {

namespace {

constexpr std::uint64_t kMostTensors = 1u << 20;
constexpr std::uint64_t kMostMetadata = 1u << 16;
constexpr std::uint64_t kMostString = 1u << 20;
constexpr std::uint64_t kMostArray = 1ull << 28;
constexpr std::uint64_t kMostDimensions = 8;
constexpr std::uint64_t kMostSafetensorsHeader = 256ull << 20;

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

bool readGguf(std::ifstream& in, ModelFileInfo& info, std::vector<std::string>& names, std::string& error) {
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
    names.reserve(static_cast<std::size_t>(tensors));
    for (std::uint64_t i = 0; i < tensors && reader.ok(); ++i) {
        names.push_back(reader.readString());
        const std::uint32_t dimensions = reader.read<std::uint32_t>();
        if (dimensions > kMostDimensions) {
            error = "a damaged GGUF tensor table";
            return false;
        }
        reader.skip(8ull * dimensions + 4 + 8); // dimensions, type, offset
    }
    if (!reader.ok()) {
        error = "a damaged or cut-short GGUF header";
        return false;
    }
    info.format = "gguf";
    return true;
}

bool readSafetensors(std::ifstream& in, ModelFileInfo& info, std::vector<std::string>& names, std::string& error) {
    Reader reader(in);
    const std::uint64_t length = reader.read<std::uint64_t>();
    if (!reader.ok() || length < 2 || length > kMostSafetensorsHeader) {
        error = "not a safetensors file";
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
    names.reserve(json.size());
    for (auto it = json.begin(); it != json.end(); ++it) {
        if (it.key() != "__metadata__") {
            names.push_back(it.key());
        }
    }
    info.format = "safetensors";
    return true;
}

} // namespace

void classifyTensorNames(const std::vector<std::string>& names, ModelFileInfo& info) {
    info.tensors = names.size();
    for (const std::string& name : names) {
        if (startsWith(name, "lora_unet_") || startsWith(name, "lora_te") || contains(name, ".lora_up.")
            || contains(name, ".lora_down.") || contains(name, ".lora_A.") || contains(name, ".lora_B.")) {
            info.lora = true;
        } else if (startsWith(name, "first_stage_model.") || startsWith(name, "vae.")) {
            info.vae = true;
        } else if (startsWith(name, "cond_stage_model.") || startsWith(name, "conditioner.")
                   || startsWith(name, "text_encoders.") || startsWith(name, "te.")) {
            info.textEncoder = true;
        } else if (startsWith(name, "text_model.") || startsWith(name, "encoder.block.")
                   || startsWith(name, "model.embed_tokens.") || startsWith(name, "token_embd.")
                   || startsWith(name, "blk.")) {
            // A text encoder file of its own (CLIP, T5, a language model as Hugging Face or a
            // GGUF names it): not a part of a checkpoint, and no model.
            info.textEncoder = true;
            info.standalonePart = true;
        } else if (startsWith(name, "decoder.conv_in.") || startsWith(name, "encoder.conv_in.")
                   || startsWith(name, "decoder.up_blocks.") || startsWith(name, "encoder.down_blocks.")
                   || startsWith(name, "quant_conv.") || startsWith(name, "post_quant_conv.")) {
            // A VAE file of its own.
            info.vae = true;
            info.standalonePart = true;
        } else if (startsWith(name, "model.diffusion_model.") || startsWith(name, "diffusion_model.")
                   || startsWith(name, "double_blocks.") || startsWith(name, "single_blocks.")
                   || startsWith(name, "transformer_blocks.") || startsWith(name, "joint_blocks.")
                   || startsWith(name, "input_blocks.") || startsWith(name, "middle_block.")
                   || startsWith(name, "output_blocks.") || startsWith(name, "down_blocks.")
                   || startsWith(name, "up_blocks.") || startsWith(name, "mid_block.")) {
            info.diffusion = true;
        }
    }
    if (info.lora || (info.standalonePart && !info.diffusion)) {
        info.diffusion = false;
    }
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
    std::vector<std::string> names;
    bool ok = false;
    if (magic[0] == 'G' && magic[1] == 'G' && magic[2] == 'U' && magic[3] == 'F') {
        ok = readGguf(in, info, names, error);
    } else {
        in.seekg(0);
        ok = readSafetensors(in, info, names, error);
    }
    if (!ok) {
        error += ": " + path;
        return false;
    }
    classifyTensorNames(names, info);
    return true;
}

} // namespace pose::enhance

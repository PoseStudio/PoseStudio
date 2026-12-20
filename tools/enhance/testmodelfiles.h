// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file testmodelfiles.h
 * @brief Tiny model files for the AI Enhance checks: a GGUF or a safetensors file whose header
 *        names the tensors a check asks for, with no weights worth the name.
 *
 * The helper's `probe` reads a file's header (engines/enhance/modelfile.h) to tell a whole
 * checkpoint from a diffusion model alone, a text encoder, a VAE or a LoRA; these files are
 * each of those, by their tensor names alone. Header-only, std only.
 */

#ifndef POSESTUDIO_TESTMODELFILES_H
#define POSESTUDIO_TESTMODELFILES_H

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace testmodels {

namespace detail {

inline void put(std::string& out, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    }
}

inline void putString(std::string& out, const std::string& text) {
    put(out, text.size(), 8);
    out += text;
}

inline bool write(const std::filesystem::path& path, const std::string& bytes) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    return static_cast<bool>(file);
}

} // namespace detail

/// A GGUF (version 3) whose tensor table names @p names (one 4-element f32 tensor each), with a
/// general.architecture of @p architecture when it is not empty, and a few other metadata values
/// (a number, a string array) for the reader to skip.
inline bool writeGguf(const std::filesystem::path& path, const std::vector<std::string>& names,
                      const std::string& architecture = std::string()) {
    std::string out = "GGUF";
    detail::put(out, 3, 4);
    detail::put(out, names.size(), 8);
    detail::put(out, architecture.empty() ? 2 : 3, 8);
    detail::putString(out, "general.file_type");
    detail::put(out, 4, 4); // u32
    detail::put(out, 1, 4);
    detail::putString(out, "tokenizer.ggml.tokens");
    detail::put(out, 9, 4); // array
    detail::put(out, 8, 4); // of strings
    detail::put(out, 3, 8);
    for (const char* token : {"a", "bb", "ccc"}) {
        detail::putString(out, token);
    }
    if (!architecture.empty()) {
        detail::putString(out, "general.architecture");
        detail::put(out, 8, 4); // string
        detail::putString(out, architecture);
    }
    std::uint64_t offset = 0;
    for (const std::string& name : names) {
        detail::putString(out, name);
        detail::put(out, 1, 4); // dimensions
        detail::put(out, 4, 8);
        detail::put(out, 0, 4); // f32
        detail::put(out, offset, 8);
        offset += 16;
    }
    out.append(static_cast<std::size_t>(offset), '\0');
    return detail::write(path, out);
}

/// A safetensors file whose header names @p names (one 4-element f32 tensor each).
inline bool writeSafetensors(const std::filesystem::path& path, const std::vector<std::string>& names) {
    std::string header = "{\"__metadata__\":{\"format\":\"pt\"}";
    std::uint64_t offset = 0;
    for (const std::string& name : names) {
        header += ",\"" + name + "\":{\"dtype\":\"F32\",\"shape\":[4],\"data_offsets\":[" + std::to_string(offset) + ","
                  + std::to_string(offset + 16) + "]}";
        offset += 16;
    }
    header += "}";
    std::string out;
    detail::put(out, header.size(), 8);
    out += header;
    out.append(static_cast<std::size_t>(offset), '\0');
    return detail::write(path, out);
}

/// A tensor with a shape: its name and its dimensions, outermost first (as safetensors orders them).
struct Shaped {
    std::string name;
    std::vector<std::uint64_t> shape;
};

/// A GGUF (version 3) of @p tensors at their shapes — written innermost dimension first, as GGUF
/// orders them — and the architecture @p architecture.
inline bool writeGgufShaped(const std::filesystem::path& path, const std::vector<Shaped>& tensors,
                            const std::string& architecture = std::string()) {
    std::string out = "GGUF";
    detail::put(out, 3, 4);
    detail::put(out, tensors.size(), 8);
    detail::put(out, architecture.empty() ? 0 : 1, 8);
    if (!architecture.empty()) {
        detail::putString(out, "general.architecture");
        detail::put(out, 8, 4); // string
        detail::putString(out, architecture);
    }
    std::uint64_t offset = 0;
    for (const Shaped& tensor : tensors) {
        detail::putString(out, tensor.name);
        detail::put(out, tensor.shape.size(), 4);
        std::uint64_t elements = 1;
        for (auto d = tensor.shape.rbegin(); d != tensor.shape.rend(); ++d) {
            detail::put(out, *d, 8);
            elements *= *d;
        }
        detail::put(out, 0, 4); // f32
        detail::put(out, offset, 8);
        offset += 4 * elements;
    }
    out.append(static_cast<std::size_t>(offset), '\0');
    return detail::write(path, out);
}

/// A safetensors file of @p tensors at their shapes (its data all zeros).
inline bool writeSafetensorsShaped(const std::filesystem::path& path, const std::vector<Shaped>& tensors) {
    std::string header = "{\"__metadata__\":{\"format\":\"pt\"}";
    std::uint64_t offset = 0;
    for (const Shaped& tensor : tensors) {
        std::string dims;
        std::uint64_t elements = 1;
        for (const std::uint64_t d : tensor.shape) {
            dims += (dims.empty() ? "" : ",") + std::to_string(d);
            elements *= d;
        }
        header += ",\"" + tensor.name + "\":{\"dtype\":\"F32\",\"shape\":[" + dims + "],\"data_offsets\":["
                  + std::to_string(offset) + "," + std::to_string(offset + 4 * elements) + "]}";
        offset += 4 * elements;
    }
    header += "}";
    std::string out;
    detail::put(out, header.size(), 8);
    out += header;
    out.append(static_cast<std::size_t>(offset), '\0');
    return detail::write(path, out);
}

/// A small diffusion model of a given width: three layers, (3w, w), (w, w) and (2w, w) — the kind
/// a LoRA is matched to by its layers' sizes (engines/enhance/modelfile.h's THE SHAPES).
inline std::vector<Shaped> shapedModel(std::uint64_t width) {
    return {{"double_blocks.0.img_attn.qkv.weight", {3 * width, width}},
            {"double_blocks.0.img_attn.proj.weight", {width, width}},
            {"double_blocks.0.img_mlp.0.weight", {2 * width, width}},
            {"double_blocks.0.img_attn.norm.query_norm.scale", {width}}};
}

/// A LoRA of rank 4 for shapedModel(@p width): a pair for each of its three layers, kohya's names,
/// and an alpha each (one number: no layer).
inline std::vector<Shaped> shapedLora(std::uint64_t width) {
    std::vector<Shaped> out;
    const std::pair<const char*, std::uint64_t> layers[] = {{"lora_unet_double_blocks_0_img_attn_qkv", 3 * width},
                                                             {"lora_unet_double_blocks_0_img_attn_proj", width},
                                                             {"lora_unet_double_blocks_0_img_mlp_0", 2 * width}};
    for (const auto& [name, outputs] : layers) {
        out.push_back({std::string(name) + ".lora_down.weight", {4, width}});
        out.push_back({std::string(name) + ".lora_up.weight", {outputs, 4}});
        out.push_back({std::string(name) + ".alpha", {}});
    }
    return out;
}

/// The tensor names of each kind of file, for the writers above.
inline std::vector<std::string> diffusionOnly() {
    return {"model.diffusion_model.double_blocks.0.img_attn.qkv.weight", "model.diffusion_model.final_layer.linear.weight"};
}
inline std::vector<std::string> wholeCheckpoint() {
    return {"model.diffusion_model.input_blocks.0.0.weight", "first_stage_model.decoder.conv_in.weight",
            "conditioner.embedders.0.transformer.text_model.embeddings.position_ids"};
}
inline std::vector<std::string> textEncoderAlone() {
    return {"text_model.encoder.layers.0.mlp.fc1.weight", "text_model.final_layer_norm.weight"};
}
inline std::vector<std::string> vaeAlone() {
    return {"decoder.conv_in.weight", "encoder.down_blocks.0.resnets.0.conv1.weight", "quant_conv.weight"};
}
inline std::vector<std::string> lora() {
    return {"lora_unet_double_blocks_0_img_attn_qkv.lora_up.weight", "lora_unet_double_blocks_0_img_attn_qkv.lora_down.weight"};
}

} // namespace testmodels

#endif // POSESTUDIO_TESTMODELFILES_H

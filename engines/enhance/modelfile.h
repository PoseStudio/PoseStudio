// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file modelfile.h
 * @brief What a model file holds, read from its header: the parts of a model its tensors belong
 *        to. Used by the helper's `probe` (helperloop.cpp).
 *
 * A model the user drops into a folder is ONE of: a whole checkpoint (the diffusion model with
 * its text encoder and VAE in one file — an SDXL or SD 1.5 checkpoint, an all-in-one FLUX file),
 * a diffusion model alone (FLUX.2 klein's GGUF: it borrows the text encoder and the VAE of its
 * family's standard model), or something that is no model at all — a text encoder, a VAE, a
 * LoRA. stable-diffusion.cpp says which family a file is, but not which parts it carries; the
 * header says that, by the names its tensors are filed under:
 *
 *   the diffusion model  model.diffusion_model.…, diffusion_model.…, and the block names the
 *                        families' own files use (double_blocks.…, input_blocks.…, down_blocks.…)
 *   the VAE              first_stage_model.… (a checkpoint's), vae.… (an all-in-one file's)
 *   the text encoder     cond_stage_model.… (SD 1.x), conditioner.… (SDXL), text_encoders.…, te.…
 *   a LoRA               lora_unet_…, lora_te…, ….lora_up / lora_down / lora_A / lora_B …
 *
 * and a file that is a text encoder or a VAE of its own — text_model.… (CLIP), encoder.block.…
 * (T5), model.embed_tokens / token_embd / blk.… (a language model), decoder.up_blocks.… /
 * quant_conv.… (a VAE) — is a PART, never a model: stable-diffusion.cpp takes a CLIP text encoder
 * for a family of its own ("SDXS"), which is why this is read at all. A diffusion model whose
 * tensors match none of the names above (Z-Image's) is still a model: the runtime knows its family.
 *
 * Two formats: GGUF (its tensor table, after its metadata, which is skipped value by value) and
 * safetensors (an 8-byte length and a JSON header). Only the header is read, never the weights.
 * Std and nlohmann/json only.
 *
 * THE SHAPES (2026-12-13, for the LoRAs): which model a LoRA is for is said in no standard place
 * of its file, and the names its tensors are filed under differ from one trainer to the next — but
 * a LoRA changes LAYERS, and a layer has a size: (outputs, inputs). A model's shapes are those of
 * its diffusion weights (every weight of two dimensions or more, less a checkpoint's text encoder
 * and VAE: the first two dimensions as safetensors orders them, GGUF's turned round); a LoRA's are
 * the layers it changes — a pair's up and down (lora_up / lora_B with lora_down / lora_A: the up's
 * outputs, the down's inputs), a full difference's own (.diff) — less the text encoder's. A LoRA
 * FITS a model whose layers have its sizes (the application asks: enhancemodelstore.h). The
 * product kinds of adapter (LoHa, LoKr) give no shapes: such a LoRA's model is not known.
 */

#ifndef POSESTUDIO_ENHANCE_MODELFILE_H
#define POSESTUDIO_ENHANCE_MODELFILE_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pose::enhance {

/// A layer's size: (outputs, inputs).
using LayerShape = std::array<std::uint64_t, 2>;

/// One tensor of a header: its name and its dimensions, outermost first (as safetensors orders
/// them — a GGUF's are turned round when read).
struct TensorInfo {
    std::string name;
    std::vector<std::uint64_t> dims;
};

struct ModelFileInfo {
    std::string format;        ///< "gguf" or "safetensors"
    std::string architecture;  ///< a GGUF file's general.architecture ("" when it has none)
    std::size_t tensors = 0;
    bool diffusion = false;    ///< it holds a diffusion model's tensors
    bool vae = false;          ///< it holds a VAE's (filed as a checkpoint's part)
    bool textEncoder = false;  ///< it holds a text encoder's (filed as a checkpoint's part)
    bool lora = false;         ///< it is a LoRA (an adapter, no model)
    bool standalonePart = false; ///< it holds a text encoder or a VAE filed as a file of its own
    /// THE SHAPES (the file comment): a model's diffusion layers, a LoRA's changed ones — distinct,
    /// sorted. Empty when the header says none (a LoRA of a product kind).
    std::vector<LayerShape> shapes;

    /// Whether the file is a PART of a model alone — a text encoder, a VAE, a LoRA — and no model.
    bool partOnly() const { return lora || (standalonePart && !diffusion); }

    /// Whether the file makes pictures on its own: the three parts in one file.
    bool complete() const { return diffusion && vae && textEncoder; }
};

/// Sorts the tensor names @p names into @p info's parts (the rules of the file comment).
void classifyTensorNames(const std::vector<std::string>& names, ModelFileInfo& info);
/// Sorts @p tensors into @p info's parts and gives its shapes (the file comment).
void classifyTensors(const std::vector<TensorInfo>& tensors, ModelFileInfo& info);

/// Reads the header of the model file at the UTF-8 @p path. False, with @p error saying why, for
/// a file that is no GGUF or safetensors file, or whose header is damaged.
bool readModelFile(const std::string& path, ModelFileInfo& info, std::string& error);

} // namespace pose::enhance

#endif // POSESTUDIO_ENHANCE_MODELFILE_H

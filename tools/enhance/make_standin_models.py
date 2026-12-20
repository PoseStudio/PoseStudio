# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
# Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
"""Writes STAND-IN AI Enhance models for the in-app scripts (tools/ikscripts/render/enhance.txt):
a model description and its three files, a few bytes each, which the test helper
(PoseStudioEnhanceFake) "runs" by altering the picture.

    python make_standin_models.py <folder>

makes <folder>/manifests (the descriptions: POSESTUDIO_ENHANCE_MANIFESTS) and <folder>/standard
(THE MODELS FOLDER: POSESTUDIO_ENHANCE_MODELS_DIR). A standard model counts as installed when its
files are there at their sizes (src/render/enhance/enhancemodelstore.h); nothing here is a real
model. The standard stand-in makes close-ups and takes a negative prompt at a little guidance, as
the real standard model does. The models folder also holds, as a user's would, a model of the
user's own (a header naming a whole checkpoint's tensors, which the test helper reads as a model,
with a settings file giving it a prompt and a negative prompt of its own, run with guidance; it
makes no close-ups) and a VAE alone (which it reads as no model); its loras folder holds two LoRAs
and another VAE alone (the LoRA lists' greyed line). THE FOLDER IS LAID OUT AS A COMFYUI MODELS
FOLDER IS (2026-12-13; src/render/enhance/enhancemodels.h): the standard model's files in
diffusion_models, text_encoders and vae, the user's model in checkpoints, the LoRAs in loras — and a
model left at the top, where no model is looked for.

THE LORAS (2026-12-13) are matched to a model by the sizes of their layers, so the standard
stand-in's diffusion file is a small model whose layers have sizes (a GGUF header of three
layers, width 32, which the test helper reads as a model; its manifest's "bytes" is its size):
"stand-in style" is made for it (and has a settings file: its name, trigger words and weight),
"another model's lora" for a model of width 48 — the LoRA pickers grey it, and a run leaves it out.
"""

import json
import os
import struct
import sys

FILES = [
    ("diffusion", "standin-diffusion.gguf", 64),
    ("textEncoder", "standin-encoder.gguf", 48),
    ("vae", "standin-vae.safetensors", 32),
]

# Where a standard model's file of each role goes (src/render/enhance/enhancemodels.h).
ROLE_FOLDERS = {"diffusion": "diffusion_models", "textEncoder": "text_encoders", "vae": "vae"}


# (Tensor names as tools/enhance/testmodelfiles.h writes them.)
WHOLE_CHECKPOINT = [
    "model.diffusion_model.input_blocks.0.0.weight",
    "first_stage_model.decoder.conv_in.weight",
    "conditioner.embedders.0.transformer.text_model.embeddings.position_ids",
]
VAE_ALONE = ["decoder.conv_in.weight", "encoder.down_blocks.0.resnets.0.conv1.weight", "quant_conv.weight"]


def shaped_model(width):
    """A small diffusion model's layers: (name, shape outermost first), as testmodelfiles.h's shapedModel."""
    return [
        ("double_blocks.0.img_attn.qkv.weight", [3 * width, width]),
        ("double_blocks.0.img_attn.proj.weight", [width, width]),
        ("double_blocks.0.img_mlp.0.weight", [2 * width, width]),
        ("double_blocks.0.img_attn.norm.query_norm.scale", [width]),
    ]


def shaped_lora(width):
    """A LoRA of rank 4 for shaped_model(width), kohya's names, as testmodelfiles.h's shapedLora."""
    out = []
    for name, outputs in (
        ("lora_unet_double_blocks_0_img_attn_qkv", 3 * width),
        ("lora_unet_double_blocks_0_img_attn_proj", width),
        ("lora_unet_double_blocks_0_img_mlp_0", 2 * width),
    ):
        out.append((name + ".lora_down.weight", [4, width]))
        out.append((name + ".lora_up.weight", [outputs, 4]))
        out.append((name + ".alpha", []))
    return out


def gguf_string(text):
    data = text.encode("utf-8")
    return struct.pack("<Q", len(data)) + data


def write_gguf_shaped(path, tensors, architecture):
    """A GGUF (version 3) of `tensors` at their shapes, written innermost dimension first, as GGUF orders them."""
    out = b"GGUF" + struct.pack("<I", 3) + struct.pack("<Q", len(tensors)) + struct.pack("<Q", 1)
    out += gguf_string("general.architecture") + struct.pack("<I", 8) + gguf_string(architecture)
    offset = 0
    for name, shape in tensors:
        out += gguf_string(name) + struct.pack("<I", len(shape))
        elements = 1
        for d in reversed(shape):
            out += struct.pack("<Q", d)
            elements *= d
        out += struct.pack("<I", 0) + struct.pack("<Q", offset)
        offset += 4 * elements
    out += b"\0" * offset
    with open(path, "wb") as f:
        f.write(out)
    return len(out)


def write_safetensors_shaped(path, tensors):
    """A safetensors file of `tensors` at their shapes (its data all zeros)."""
    header = {"__metadata__": {"format": "pt"}}
    offset = 0
    for name, shape in tensors:
        elements = 1
        for d in shape:
            elements *= d
        header[name] = {"dtype": "F32", "shape": shape, "data_offsets": [offset, offset + 4 * elements]}
        offset += 4 * elements
    text = json.dumps(header, separators=(",", ":")).encode("utf-8")
    with open(path, "wb") as f:
        f.write(struct.pack("<Q", len(text)))
        f.write(text)
        f.write(b"\0" * offset)


def write_safetensors(path, names):
    """A safetensors file whose header names `names` (one 4-element f32 tensor each)."""
    header = {"__metadata__": {"format": "pt"}}
    offset = 0
    for name in names:
        header[name] = {"dtype": "F32", "shape": [4], "data_offsets": [offset, offset + 16]}
        offset += 16
    text = json.dumps(header, separators=(",", ":")).encode("utf-8")
    with open(path, "wb") as f:
        f.write(struct.pack("<Q", len(text)))
        f.write(text)
        f.write(b"\0" * offset)


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    root = sys.argv[1]
    manifests = os.path.join(root, "manifests")
    standard = os.path.join(root, "standard")
    os.makedirs(manifests, exist_ok=True)
    os.makedirs(standard, exist_ok=True)
    # (The diffusion file first: its size is the manifest's.)
    sizes = {name: size for _role, name, size in FILES}
    for folder in ROLE_FOLDERS.values():
        os.makedirs(os.path.join(standard, folder), exist_ok=True)
    sizes["standin-diffusion.gguf"] = write_gguf_shaped(
        os.path.join(standard, ROLE_FOLDERS["diffusion"], "standin-diffusion.gguf"), shaped_model(32), "flux"
    )
    manifest = {
        "format": "posestudio.enhance-model",
        "version": 1,
        "id": "standin",
        "name": "Stand-in Model",
        "family": "Flux.2 klein",
        "about": "A stand-in for the scripted tests: the test helper alters the picture, nothing more.",
        "files": [
            {
                "role": role,
                "name": name,
                "url": "https://example.invalid/" + name,
                "sha256": "0" * 64,
                "bytes": sizes[name],
                "license": "Apache-2.0",
                "source": "https://example.invalid",
            }
            for role, name, _size in FILES
        ],
        "defaults": {
            "recipe": "edit",
            "steps": 8,
            "cfg": 1.0,
            "sampler": "euler",
            "prompt": "a stand-in",
            "negative": "",
            "negativeCfg": 1.5,
            "denoise": [0.4, 0.8],
            "strength": 50,
            "maxPixels": 1048576,
            "flashAttention": True,
            "closeups": {"hand": "a stand-in hand", "foot": "a stand-in foot", "face": "a stand-in face",
                         "denoise": [0.4, 0.6], "faceDenoise": [0.3, 0.4], "size": 512},
        },
    }
    with open(os.path.join(manifests, "standin.json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
    families = {
        "format": "posestudio.enhance-families",
        "version": 1,
        "families": {},
        "default": {k: v for k, v in manifest["defaults"].items() if k not in ("closeups", "negativeCfg")},
    }
    with open(os.path.join(manifests, "families.json"), "w", encoding="utf-8") as f:
        json.dump(families, f, indent=2)
    for role, name, size in FILES:
        if name == "standin-diffusion.gguf":
            continue  # (written above)
        with open(os.path.join(standard, ROLE_FOLDERS[role], name), "wb") as f:
            f.write(b"s" * size)
    # A model of the user's own, in a folder of its own in checkpoints, with a prompt of its own; in
    # loras two LoRAs and a VAE alone (no LoRA: the LoRA lists' greyed line); a VAE alone among the
    # checkpoints (the Model list's "no model" line); and a model left at the folder's top, where no
    # model is looked for (the Model list's "in no model folder" line).
    mine = os.path.join(standard, "checkpoints", "mine")
    os.makedirs(mine, exist_ok=True)
    write_safetensors(os.path.join(mine, "My Own Model.safetensors"), WHOLE_CHECKPOINT)
    with open(os.path.join(mine, "My Own Model.json"), "w", encoding="utf-8") as f:
        json.dump({"prompt": "my own model's prompt", "negative": "my own model's negative", "cfg": 4.0}, f)
    loras = os.path.join(standard, "loras")
    os.makedirs(loras, exist_ok=True)
    write_safetensors_shaped(os.path.join(loras, "stand-in style.safetensors"), shaped_lora(32))
    with open(os.path.join(loras, "stand-in style.json"), "w", encoding="utf-8") as f:
        json.dump({"name": "Stand-in Style", "triggerWords": "stand-in style", "weight": 80}, f)
    write_safetensors_shaped(os.path.join(loras, "another model's lora.safetensors"), shaped_lora(48))
    write_safetensors(os.path.join(loras, "not a lora.safetensors"), VAE_ALONE)
    write_safetensors(os.path.join(standard, "checkpoints", "stray vae.safetensors"), VAE_ALONE)
    write_safetensors(os.path.join(standard, "left at the top.safetensors"), WHOLE_CHECKPOINT)
    return 0


if __name__ == "__main__":
    sys.exit(main())

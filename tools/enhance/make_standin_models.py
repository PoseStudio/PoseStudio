# SPDX-License-Identifier: AGPL-3.0-only
# Copyright (C) 2026 Ion Hatzithomas and the PoseStudio contributors.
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
makes no close-ups) and a LoRA (which it reads as no model).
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


# (Tensor names as tools/enhance/testmodelfiles.h writes them.)
WHOLE_CHECKPOINT = [
    "model.diffusion_model.input_blocks.0.0.weight",
    "first_stage_model.decoder.conv_in.weight",
    "conditioner.embedders.0.transformer.text_model.embeddings.position_ids",
]
LORA = [
    "lora_unet_double_blocks_0_img_attn_qkv.lora_up.weight",
    "lora_unet_double_blocks_0_img_attn_qkv.lora_down.weight",
]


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
                "bytes": size,
                "license": "Apache-2.0",
                "source": "https://example.invalid",
            }
            for role, name, size in FILES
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
            "closeups": {"hand": "a stand-in hand", "foot": "a stand-in foot", "denoise": [0.4, 0.6], "size": 512},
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
    for _role, name, size in FILES:
        with open(os.path.join(standard, name), "wb") as f:
            f.write(b"s" * size)
    # A model of the user's own, in a folder of its own, with a prompt of its own; and a LoRA.
    mine = os.path.join(standard, "mine")
    os.makedirs(mine, exist_ok=True)
    write_safetensors(os.path.join(mine, "My Own Model.safetensors"), WHOLE_CHECKPOINT)
    with open(os.path.join(mine, "My Own Model.json"), "w", encoding="utf-8") as f:
        json.dump({"prompt": "my own model's prompt", "negative": "my own model's negative", "cfg": 4.0}, f)
    write_safetensors(os.path.join(standard, "a style lora.safetensors"), LORA)
    return 0


if __name__ == "__main__":
    sys.exit(main())

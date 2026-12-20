// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gltfimages.cpp
 * @brief The glTF reader's images. See gltfimages.h.
 */

#include "gltfimages.h"

#include "gltfaccess.h" // spanInBuffer: an embedded image is checked against its buffer too

#include <algorithm>
#include <cstring>
#include <string>

namespace pose {
namespace gltf {

/// A base64 data URI's payload (the part after the comma), decoded: characters outside the
/// alphabet (line breaks, spaces) are passed over, and decoding ends at the padding, a closing
/// quote or the string's end.
std::vector<uint8_t> decodeBase64(const char* text) {
    static const auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    std::vector<uint8_t> out;
    out.reserve(std::strlen(text) / 4 * 3 + 3); // (four characters give three bytes)
    int                  bits = 0;
    unsigned             acc = 0;
    for (const char* p = text; *p != '\0' && *p != '"'; ++p) {
        if (*p == '=') {
            break;
        }
        const int v = value(*p);
        if (v < 0) {
            continue; // whitespace
        }
        acc = (acc << 6) | static_cast<unsigned>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFFu));
        }
    }
    return out;
}

/// A glTF image: embedded in a buffer view (GLB, or a .gltf whose buffer holds it), a base64 data
/// URI, or a file beside the glTF (its URI percent-decoded), found through the shared finder.
TextureSource resolveImage(TextureFinder& finder, const cgltf_image* image, RiggedImportInfo* info) {
    TextureSource out;
    if (image == nullptr) {
        // (Called for a texture that exists: it has no image this reader can hand on — only a
        // Basis Universal one, which a file may carry without REQUIRING the extension, or none.)
        if (info != nullptr) {
            ++info->missingTextures;
            const std::string note = "a texture has no image this reader can decode (Basis Universal / KTX2 only, or no source): left out";
            if (std::find(info->notes.begin(), info->notes.end(), note) == info->notes.end()) {
                info->notes.push_back(note);
            }
        }
        return out;
    }
    if (image->buffer_view != nullptr) {
        const cgltf_buffer_view* view = image->buffer_view;
        const uint8_t*           base = view->data != nullptr ? static_cast<const uint8_t*>(view->data)
                                                              : (view->buffer != nullptr && view->buffer->data != nullptr
                                                                     ? static_cast<const uint8_t*>(view->buffer->data) + view->offset
                                                                     : nullptr);
        if (base != nullptr && view->size > 0) {
            if (!spanInBuffer(view, 0, 0, 1, view->size)) {
                if (info != nullptr) {
                    ++info->missingTextures;
                    info->notes.push_back("an embedded image reaches past the end of its buffer (the file is damaged or cut short): left out");
                }
                return out;
            }
            out.encoded = finder.embedded(base, view->size); // (one buffer an image, whatever asks for it)
            if (info != nullptr) {
                ++info->embeddedTextures;
            }
            return out;
        }
    }
    if (image->uri != nullptr) {
        if (std::strncmp(image->uri, "data:", 5) == 0) {
            const char* comma = std::strchr(image->uri, ',');
            if (comma != nullptr) {
                out.encoded = finder.embedded(image->uri, [comma] { return decodeBase64(comma + 1); }); // (decoded once an image)
                if (!out.encoded->empty()) {
                    if (info != nullptr) {
                        ++info->embeddedTextures;
                    }
                    return out;
                }
                out.encoded.reset(); // (nothing came of the text: no source)
            }
            if (info != nullptr) {
                ++info->missingTextures;
                info->notes.push_back("an embedded (data URI) image could not be decoded");
            }
            return out;
        }
        std::string uri(image->uri);
        cgltf_decode_uri(uri.data()); // ("%20" and friends; shortens in place)
        uri.resize(std::strlen(uri.c_str()));
        return finder.resolve({uri}, info, uri);
    }
    if (info != nullptr) {
        ++info->missingTextures;
    }
    return out;
}

/// The image a texture samples. A texture that only carries a Basis Universal or WebP image
/// through its extension has no image the viewport can decode; WebP decodes when Qt's image
/// formats add-on is present, so it is taken as a fallback.
const cgltf_image* imageOf(const cgltf_texture* texture) {
    if (texture == nullptr) {
        return nullptr;
    }
    if (texture->image != nullptr) {
        return texture->image;
    }
    if (texture->has_webp && texture->webp_image != nullptr) {
        return texture->webp_image;
    }
    return nullptr;
}

} // namespace gltf
} // namespace pose

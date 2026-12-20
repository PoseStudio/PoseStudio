// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gltfaccess.cpp
 * @brief The glTF reader's bounds checks and safe reads. See gltfaccess.h.
 */

#include "gltfaccess.h"

#include <glm/gtc/type_ptr.hpp>

#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>

namespace pose {
namespace gltf {

const char* resultName(cgltf_result r) {
    switch (r) {
    case cgltf_result_success: return "success";
    case cgltf_result_data_too_short: return "the file is truncated";
    case cgltf_result_unknown_format: return "not a glTF or GLB file";
    case cgltf_result_invalid_json: return "the JSON is malformed";
    case cgltf_result_invalid_gltf: return "the glTF is invalid";
    case cgltf_result_invalid_options: return "invalid options";
    case cgltf_result_file_not_found: return "a file it refers to was not found";
    case cgltf_result_io_error: return "the file could not be read";
    case cgltf_result_out_of_memory: return "out of memory";
    case cgltf_result_legacy_gltf: return "a glTF 1.0 file (only glTF 2.0 is supported)";
    default: return "unknown error";
    }
}

glm::mat4 worldOf(const cgltf_node* node) {
    float m[16];
    cgltf_node_transform_world(node, m);
    return glm::make_mat4(m);
}

/// WHAT cgltf's PARSER LEAVES UNCHECKED and this reader's own reads depend on. The library
/// validates a file's structure in a separate pass (cgltf_validate), which also refuses a file for
/// data this reader never touches — animation samplers, morph weights, material variants — so the
/// two things that would otherwise read out of bounds or never return are checked here, narrowly,
/// where they are used: an accessor or an embedded image that reaches past the bytes its buffer
/// holds (cgltf's accessor readers do no bounds check of their own), and a skin joint that is its
/// own ancestor (requireJointsInATree).
///
/// Whether @p count elements of @p elementSize bytes, @p stride apart from @p offset into
/// @p view, lie inside the bytes the view's buffer holds. True for a view whose buffer was not
/// loaded: nothing is read from one (cgltf's readers return "no data").
bool spanInBuffer(const cgltf_buffer_view* view, cgltf_size offset, cgltf_size stride, cgltf_size count, cgltf_size elementSize) {
    if (view == nullptr || count == 0) {
        return true;
    }
    cgltf_size available = view->size; // the bytes that can be read from the view's start
    if (view->data == nullptr) {
        const cgltf_buffer* buffer = view->buffer;
        if (buffer == nullptr || buffer->data == nullptr) {
            return true;
        }
        if (view->offset > buffer->size) {
            return false;
        }
        available = std::min(view->size, buffer->size - view->offset);
    }
    if (elementSize > available || offset > available - elementSize) {
        return false;
    }
    if (count == 1 || stride == 0) {
        return true;
    }
    return count - 1 <= (available - elementSize - offset) / stride;
}

/// The most elements an accessor may name WHERE THE FILE'S BYTES DO NOT HOLD ITS COUNT TO A SIZE.
/// A file's `count` is whatever its JSON says (the parser takes any number up to 2^63), and what
/// the reader allocates from it — an index array, a sparse accessor's unpacked copy — is sized by
/// it before any byte of data is looked at. A dense accessor over loaded data is as large as its
/// buffer (the bounds check is its cap: a mesh of fifty million triangles is a file of that size,
/// and is read); a SPARSE accessor (whose base may be no array at all), one with no buffer view
/// (all zeros, by the format's rule) and one whose buffer was not loaded have nothing behind
/// their count, and no mesh needs a hundred million elements of nothing. Under the cap no
/// product of a count and an element's size can wrap.
constexpr cgltf_size kMaxAccessorElements = 100'000'000;

/// Throws when reading @p acc element by element would run past its buffer; when its component
/// type is none the format has (such an accessor has an element size of zero, which no bounds
/// check can hold to a buffer); or when nothing holds its count to a size and it names more
/// elements than kMaxAccessorElements. The bounds check itself passes a sparse accessor over —
/// cgltf's per-element readers refuse one without reading anything, and requireSparseReadable is
/// what checks its three arrays.
void requireReadable(const cgltf_accessor* acc, const char* what) {
    if (acc == nullptr) {
        return;
    }
    if (cgltf_calc_size(acc->type, acc->component_type) == 0) {
        throw std::runtime_error(std::string("glTF: the ") + what + " data has no readable component type (the file is damaged)");
    }
    const bool held = !acc->is_sparse && acc->buffer_view != nullptr && cgltf_buffer_view_data(acc->buffer_view) != nullptr;
    if (!held && acc->count > kMaxAccessorElements) {
        throw std::runtime_error(std::string("glTF: the ") + what + " data names more elements than this reader takes (the file is damaged)");
    }
    if (acc->is_sparse) {
        return;
    }
    if (!spanInBuffer(acc->buffer_view, acc->offset, acc->stride, acc->count, cgltf_calc_size(acc->type, acc->component_type))) {
        throw std::runtime_error(std::string("glTF: the ") + what + " data reaches past the end of its buffer (the file is damaged or cut short)");
    }
}

/// Throws when a SPARSE accessor cannot be unpacked safely: its base array, its index array and
/// its value array must each lie inside their buffers, and every index must name an element the
/// accessor has (cgltf's unpacking writes through the indices unchecked).
void requireSparseReadable(const cgltf_accessor* acc, const char* what) {
    const cgltf_accessor_sparse& sparse = acc->sparse;
    const cgltf_size             elementSize = cgltf_calc_size(acc->type, acc->component_type);
    const cgltf_component_type   indexType = sparse.indices_component_type;
    const cgltf_size             indexSize = cgltf_component_size(indexType);
    bool sound = (indexType == cgltf_component_type_r_8u || indexType == cgltf_component_type_r_16u || indexType == cgltf_component_type_r_32u) &&
                 spanInBuffer(acc->buffer_view, acc->offset, acc->stride, acc->count, elementSize) &&
                 spanInBuffer(sparse.indices_buffer_view, sparse.indices_byte_offset, indexSize, sparse.count, indexSize) &&
                 spanInBuffer(sparse.values_buffer_view, sparse.values_byte_offset, acc->stride, sparse.count, elementSize);
    const uint8_t* indices = sound && sparse.indices_buffer_view != nullptr ? cgltf_buffer_view_data(sparse.indices_buffer_view) : nullptr;
    for (cgltf_size i = 0; indices != nullptr && sound && i < sparse.count; ++i) {
        const uint8_t* at = indices + sparse.indices_byte_offset + i * indexSize;
        cgltf_size     index = 0;
        if (indexSize == 1) {
            index = *at;
        } else if (indexSize == 2) {
            uint16_t v16;
            std::memcpy(&v16, at, 2);
            index = v16;
        } else {
            uint32_t v32;
            std::memcpy(&v32, at, 4);
            index = v32;
        }
        sound = index < acc->count;
    }
    // (What is unpacked is count x components floats: the indices above are checked against the
    // count, so the count itself must be one whose byte size does not wrap. requireReadable's cap
    // on a sparse accessor already holds it far below that; this states the condition where the
    // unpacking depends on it.)
    sound = sound && acc->count <= std::numeric_limits<cgltf_size>::max() / (cgltf_num_components(acc->type) * sizeof(float));
    if (!sound) {
        throw std::runtime_error(std::string("glTF: the sparse ") + what + " data reaches past its buffer or its element count (the file is damaged)");
    }
}

/// Whether the accessor has anything to read: a loaded buffer behind it, or sparse values. One
/// without a buffer view is all zeros by the format's rule — which is also what is left of a mesh
/// whose real data sits in a compression extension this reader does not decode.
bool hasData(const cgltf_accessor* acc) {
    if (acc == nullptr) {
        return false;
    }
    if (acc->is_sparse) {
        return true;
    }
    return acc->buffer_view != nullptr && cgltf_buffer_view_data(acc->buffer_view) != nullptr;
}

bool readFloats(const cgltf_accessor* acc, cgltf_size i, float* out, cgltf_size n) {
    return acc != nullptr && i < acc->count && cgltf_accessor_read_float(acc, i, out, n);
}

/// Throws when a skin's joint is its own ancestor. The parser gives every node one parent at most,
/// so two nodes that name each other as children pass it; no walk down from the scene reaches
/// them (a scene's nodes have no parent), but a skin may name them as joints, and every walk UP a
/// joint's parents — the skeleton's ancestors, a joint's world transform — would then never end.
void requireJointsInATree(const cgltf_data* data) {
    std::vector<char> sound(data->nodes_count, 0); // the nodes whose parents are known to end at a root
    for (cgltf_size s = 0; s < data->skins_count; ++s) {
        const cgltf_skin& skin = data->skins[s];
        for (cgltf_size j = 0; j < skin.joints_count; ++j) {
            cgltf_size steps = 0;
            for (const cgltf_node* n = skin.joints[j]; n != nullptr && !sound[static_cast<std::size_t>(n - data->nodes)]; n = n->parent) {
                if (++steps > data->nodes_count) {
                    throw std::runtime_error("glTF: the node hierarchy loops back on itself (a joint is its own ancestor)");
                }
            }
            for (const cgltf_node* n = skin.joints[j]; n != nullptr && !sound[static_cast<std::size_t>(n - data->nodes)]; n = n->parent) {
                sound[static_cast<std::size_t>(n - data->nodes)] = 1;
            }
        }
    }
}

} // namespace gltf
} // namespace pose

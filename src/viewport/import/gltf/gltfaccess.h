// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file gltfaccess.h
 * @brief The glTF reader's access to a parsed file's data: WHAT cgltf's PARSER LEAVES UNCHECKED
 *        and this reader's own reads depend on. Qt-free (std + GLM + cgltf).
 *
 * cgltf validates a file's structure in a separate pass (cgltf_validate), which also refuses a
 * file for data this reader never touches — animation samplers, morph weights, material
 * variants — so what would otherwise read out of bounds or never return is checked here,
 * narrowly, where it is used: an accessor or an embedded image that reaches past the bytes its
 * buffer holds (cgltf's accessor readers do no bounds check of their own), a sparse accessor's
 * indices, and a skin joint that is its own ancestor. Every accessor the reader reads goes
 * through requireReadable (or one of the two attribute classes, which call it) FIRST.
 *
 * In namespace pose::gltf: the names are short and general, and are the glTF reader's alone
 * (gltffigureimporter.cpp, gltfimages.cpp, gltfmaterial.cpp).
 */

#ifndef GLTFACCESS_H
#define GLTFACCESS_H

#include <cgltf.h>

#include <glm/glm.hpp>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace pose {
namespace gltf {

/// cgltf's result code as the words an import's failure message uses.
const char* resultName(cgltf_result r);

/// A node's world transform (the product of its ancestors' and its own), as a GLM matrix.
glm::mat4 worldOf(const cgltf_node* node);

/// Whether @p count elements of @p elementSize bytes, @p stride apart from @p offset into
/// @p view, lie inside the bytes the view's buffer holds. True for a view whose buffer was not
/// loaded: nothing is read from one (cgltf's readers return "no data").
bool spanInBuffer(const cgltf_buffer_view* view, cgltf_size offset, cgltf_size stride, cgltf_size count, cgltf_size elementSize);

/// Throws when reading @p acc element by element would run past its buffer; when its component
/// type is none the format has; or when it names more than a hundred million elements with
/// nothing behind the count — a sparse accessor, one with no buffer view, one whose buffer was
/// not loaded (what the reader allocates is sized by the count before any data is read; a dense
/// accessor over loaded data is as large as its buffer, and the bounds check is its cap). The
/// bounds check passes a sparse accessor over (cgltf's per-element readers refuse one without
/// reading anything; requireSparseReadable checks its arrays).
void requireReadable(const cgltf_accessor* acc, const char* what);

/// Throws when a SPARSE accessor cannot be unpacked safely: its base array, its index array and
/// its value array must each lie inside their buffers, and every index must name an element the
/// accessor has (cgltf's unpacking writes through the indices unchecked). Call requireReadable
/// first: it is what bounds the count the unpacked copy is sized by.
void requireSparseReadable(const cgltf_accessor* acc, const char* what);

/// Whether the accessor has anything to read: a loaded buffer behind it, or sparse values. One
/// without a buffer view is all zeros by the format's rule — which is also what is left of a mesh
/// whose real data sits in a compression extension this reader does not decode.
bool hasData(const cgltf_accessor* acc);

/// Element @p i of @p acc as @p n floats; false for no accessor or no such element. For an
/// accessor that requireReadable has passed (the inverse bind matrices).
bool readFloats(const cgltf_accessor* acc, cgltf_size i, float* out, cgltf_size n);

/// Throws when a skin's joint is its own ancestor. The parser gives every node one parent at most,
/// so two nodes that name each other as children pass it; no walk down from the scene reaches
/// them (a scene's nodes have no parent), but a skin may name them as joints, and every walk UP a
/// joint's parents — the skeleton's ancestors, a joint's world transform — would then never end.
void requireJointsInATree(const cgltf_data* data);

/// One vertex attribute as floats, read element by element. cgltf's per-element reader gives
/// nothing for a SPARSE accessor (a base array, or zeros, with some elements replaced), so one is
/// checked (requireSparseReadable) and unpacked whole, and read from the copy; any other accessor
/// is read in place through cgltf_accessor_read_float, after the bounds check (requireReadable).
class FloatAttribute {
public:
    FloatAttribute(const cgltf_accessor* acc, const char* what) : m_acc(acc) {
        if (acc == nullptr) {
            return;
        }
        requireReadable(acc, what);
        if (acc->is_sparse) {
            requireSparseReadable(acc, what);
            m_components = cgltf_num_components(acc->type);
            m_unpacked.resize(acc->count * m_components);
            if (cgltf_accessor_unpack_floats(acc, m_unpacked.data(), m_unpacked.size()) != m_unpacked.size()) {
                m_unpacked.clear(); // (a buffer that was not loaded: nothing to read)
            }
        }
    }

    /// Element @p i into @p out (room for @p n floats). False, @p out untouched, when there is no
    /// such element or it has more components than @p n.
    bool read(cgltf_size i, float* out, cgltf_size n) const {
        if (m_acc == nullptr || i >= m_acc->count) {
            return false;
        }
        if (!m_acc->is_sparse) {
            return cgltf_accessor_read_float(m_acc, i, out, n) != 0;
        }
        if (m_unpacked.empty() || n < m_components) {
            return false;
        }
        std::copy(m_unpacked.begin() + static_cast<std::ptrdiff_t>(i * m_components),
                  m_unpacked.begin() + static_cast<std::ptrdiff_t>((i + 1) * m_components), out);
        return true;
    }

private:
    const cgltf_accessor* m_acc = nullptr;
    cgltf_size            m_components = 0;
    std::vector<float>    m_unpacked; ///< a sparse accessor's elements, base and sparse values combined
};

/// A JOINTS_n attribute, four indices an element: through cgltf_accessor_read_uint, or — sparse —
/// through the float copy (joint indices are small whole numbers, exact as floats).
class JointAttribute {
public:
    JointAttribute(const cgltf_accessor* acc, const char* what) : m_acc(acc), m_floats(acc != nullptr && acc->is_sparse ? acc : nullptr, what) {
        requireReadable(acc, what);
    }

    bool read(cgltf_size i, cgltf_uint* out) const {
        if (m_acc == nullptr || i >= m_acc->count) {
            return false;
        }
        if (!m_acc->is_sparse) {
            return cgltf_accessor_read_uint(m_acc, i, out, 4) != 0;
        }
        float f[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        if (!m_floats.read(i, f, 4)) {
            return false;
        }
        for (int k = 0; k < 4; ++k) {
            out[k] = static_cast<cgltf_uint>(std::max(0.0f, f[k]) + 0.5f);
        }
        return true;
    }

private:
    const cgltf_accessor* m_acc = nullptr;
    FloatAttribute        m_floats;
};

} // namespace gltf
} // namespace pose

#endif // GLTFACCESS_H

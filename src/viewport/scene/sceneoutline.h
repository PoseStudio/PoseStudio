// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.

// THE SCENE OUTLINE - how the scene's objects are ORGANIZED: the collections they are filed in,
// the order they are listed in, and whether each is shown in the viewport and in a render. It is
// what the Scene panel (src/outliner/) shows as a tree, and plain data: std only, no Qt, no Vulkan.
//
//  * A COLLECTION is a named group of objects. COLLECTIONS ARE FLAT: every one stands at the same
//    level, none inside another. Collection 0 is the FIRST one: it always exists, cannot be
//    removed, is always listed first, and may be renamed. The others follow it in their own order
//    (OutlineCollection::order), which the user changes by dragging.
//  * AN OBJECT - a figure, a static object, a null, a Gaussian splat scene, a light, a camera -
//    carries its place itself, as an OutlineSlot: the collection it is in and its order there. (A
//    hair fitted onto a figure is listed under its figure and has no place of its own, only its
//    two switches.) Lights and cameras have no identity but their index, and their undo restores
//    whole lists, so a slot that travels WITH the object is what keeps the two in step.
//  * TWO SWITCHES each, on objects and collections alike: hidden in the viewport, hidden in a
//    render. An object is hidden when its own switch says so OR its collection's does
//    (collectionHidden) - the switches of what is in a hidden collection keep their own values.
//
// The functions here are the rules every reader shares (the window's edits, the project file's
// reader, the check tool): none of them touches a Model, a light or a camera.
#pragma once

#include <algorithm>
#include <string>
#include <vector>

namespace pose {

/// The FIRST collection's id: always there, never removed, always listed first.
inline constexpr int kRootCollection = 0;

/// An object's place in the outline, and its three switches (its OWN: its collection's may hide
/// it, or keep the viewport from selecting it, all the same).
struct OutlineSlot {
    int  collection = kRootCollection; // the collection it is filed in
    int  order = 0;                    // its place among that collection's children (ascending)
    bool hiddenViewport = false;       // not drawn in the viewport (nor picked, nor lighting it)
    bool hiddenRender = false;         // left out of a render
    bool unselectable = false;         // no click in the viewport selects it (its row still does)

    bool operator==(const OutlineSlot& o) const {
        return collection == o.collection && order == o.order && hiddenViewport == o.hiddenViewport &&
               hiddenRender == o.hiddenRender && unselectable == o.unselectable;
    }
    bool operator!=(const OutlineSlot& o) const { return !(*this == o); }
};

/// A collection: a named group of objects.
struct OutlineCollection {
    int         id = kRootCollection;
    std::string name;
    int         order = 0; // its place among the collections (the first collection is first whatever this says)
    bool        hiddenViewport = false;
    bool        hiddenRender = false;
    bool        unselectable = false; // nothing filed in it is selected by a click in the viewport

    bool operator==(const OutlineCollection& o) const {
        return id == o.id && name == o.name && order == o.order && hiddenViewport == o.hiddenViewport &&
               hiddenRender == o.hiddenRender && unselectable == o.unselectable;
    }
    bool operator!=(const OutlineCollection& o) const { return !(*this == o); }
};

/// The first collection's name in a new scene.
inline const char* defaultCollectionName() { return "Collection"; }

/// A new scene's collections: the first one alone.
inline std::vector<OutlineCollection> defaultCollections() {
    OutlineCollection root;
    root.id = kRootCollection;
    root.name = defaultCollectionName();
    return {root};
}

/// The collection of that id, or null.
inline const OutlineCollection* findCollection(const std::vector<OutlineCollection>& collections, int id) {
    for (const OutlineCollection& c : collections) {
        if (c.id == id) {
            return &c;
        }
    }
    return nullptr;
}
inline OutlineCollection* findCollection(std::vector<OutlineCollection>& collections, int id) {
    for (OutlineCollection& c : collections) {
        if (c.id == id) {
            return &c;
        }
    }
    return nullptr;
}

/// Whether what is filed in collection @p id is hidden by it - in a render (@p forRender) or in
/// the viewport. A collection that does not exist hides nothing.
inline bool collectionHidden(const std::vector<OutlineCollection>& collections, int id, bool forRender) {
    const OutlineCollection* c = findCollection(collections, id);
    return c != nullptr && (forRender ? c->hiddenRender : c->hiddenViewport);
}

/// Whether an object in @p slot is hidden: by its own switch or by its collection's.
inline bool slotHidden(const std::vector<OutlineCollection>& collections, const OutlineSlot& slot, bool forRender) {
    return (forRender ? slot.hiddenRender : slot.hiddenViewport) ||
           collectionHidden(collections, slot.collection, forRender);
}

/// Whether what is filed in collection @p id is kept from being selected in the viewport by it.
inline bool collectionUnselectable(const std::vector<OutlineCollection>& collections, int id) {
    const OutlineCollection* c = findCollection(collections, id);
    return c != nullptr && c->unselectable;
}

/// Whether a click in the viewport passes over an object in @p slot: its own switch, or its
/// collection's. (Its row in the Scene panel selects it all the same.)
inline bool slotUnselectable(const std::vector<OutlineCollection>& collections, const OutlineSlot& slot) {
    return slot.unselectable || collectionUnselectable(collections, slot.collection);
}

/// The three switches a row of the Scene panel has.
enum class OutlineSwitch { Viewport, Render, Select };

/// An id no collection of the list has.
inline int nextCollectionId(const std::vector<OutlineCollection>& collections) {
    int next = kRootCollection + 1;
    for (const OutlineCollection& c : collections) {
        next = std::max(next, c.id + 1);
    }
    return next;
}

/// "Collection 2", "Collection 3", …: the first such name no collection has.
inline std::string nextCollectionName(const std::vector<OutlineCollection>& collections) {
    for (int n = 2;; ++n) {
        const std::string name = std::string(defaultCollectionName()) + " " + std::to_string(n);
        bool taken = false;
        for (const OutlineCollection& c : collections) {
            taken = taken || c.name == name;
        }
        if (!taken) {
            return name;
        }
    }
}

/// The place a collection added now is listed at: after every other.
inline int nextCollectionOrder(const std::vector<OutlineCollection>& collections) {
    int next = 1;
    for (const OutlineCollection& c : collections) {
        if (c.id != kRootCollection) {
            next = std::max(next, c.order + 1);
        }
    }
    return next;
}

/// The collections in the order they are LISTED: the first collection, then the others by their
/// order (equal orders by id).
inline std::vector<OutlineCollection> collectionsAsListed(std::vector<OutlineCollection> collections) {
    std::stable_sort(collections.begin(), collections.end(), [](const OutlineCollection& a, const OutlineCollection& b) {
        if ((a.id == kRootCollection) != (b.id == kRootCollection)) {
            return a.id == kRootCollection;
        }
        return a.order != b.order ? a.order < b.order : a.id < b.id;
    });
    return collections;
}

/// Makes a list of collections SOUND, whatever it was (a hand-edited project, an undo entry met
/// out of its order): the first collection exists, with id 0 and order 0; no id twice (a repeat
/// is dropped) and none negative; no name is empty.
inline void sanitizeCollections(std::vector<OutlineCollection>& collections) {
    std::vector<OutlineCollection> sound;
    sound.reserve(collections.size() + 1);
    for (const OutlineCollection& c : collections) {
        if (c.id >= kRootCollection && findCollection(sound, c.id) == nullptr) {
            sound.push_back(c);
        }
    }
    if (findCollection(sound, kRootCollection) == nullptr) {
        sound.insert(sound.begin(), defaultCollections().front());
    }
    for (OutlineCollection& c : sound) {
        if (c.id == kRootCollection) {
            c.order = 0;
        }
        if (c.name.empty()) {
            c.name = defaultCollectionName();
        }
    }
    collections = std::move(sound);
}

/// A slot made sound against a list of collections: one that names no collection goes to the first.
inline OutlineSlot soundSlot(const std::vector<OutlineCollection>& collections, OutlineSlot slot) {
    if (findCollection(collections, slot.collection) == nullptr) {
        slot.collection = kRootCollection;
    }
    return slot;
}

/// Takes collection @p id out of the list. Returns the collection its objects go to - the first
/// one (the caller files them there) - or -1 when nothing was removed (the first collection, or
/// no such collection).
inline int removeCollection(std::vector<OutlineCollection>& collections, int id) {
    if (id == kRootCollection || findCollection(collections, id) == nullptr) {
        return -1;
    }
    collections.erase(std::remove_if(collections.begin(), collections.end(),
                                     [id](const OutlineCollection& c) { return c.id == id; }),
                      collections.end());
    return kRootCollection;
}

// ---- the outline as one value (an undo entry's, the project file's) -------------------------------

/// Everything an outline edit can change. A model is named by its serial (Model::serial: an
/// index may be another model's by the time an entry is undone); lights and cameras by index.
struct OutlineState {
    struct ModelEntry {
        unsigned long long serial = 0;
        std::string        name;
        OutlineSlot        slot;
        bool operator==(const ModelEntry& o) const { return serial == o.serial && name == o.name && slot == o.slot; }
    };
    std::vector<OutlineCollection> collections;
    std::vector<ModelEntry>        models;
    std::vector<OutlineSlot>       lights;
    std::vector<OutlineSlot>       cameras;

    bool operator==(const OutlineState& o) const {
        return collections == o.collections && models == o.models && lights == o.lights && cameras == o.cameras;
    }
    bool operator!=(const OutlineState& o) const { return !(*this == o); }
};

// ---- what the Scene panel is shown (filled by the window: vulkanwindow_outline.cpp) -------------

/// What a row of the outline is. (Its icon, and what a click on it selects.)
/// (Null comes LAST: the scripts read a kind as a number, and the numbers before it stand.)
enum class OutlineKind { Collection, Figure, Object, Splat, Hair, Light, Camera, Bone, Null };

/// One row: a collection or an object. Bones are not listed here (a figure has hundreds: the
/// panel asks for them when the figure is opened — OutlineBone).
struct OutlineItem {
    OutlineKind kind = OutlineKind::Object;
    /// A collection's id; a model's, a light's or a camera's INDEX in its list (good for as long
    /// as the view it came with: the panel acts on a view at once, on the GUI thread).
    int         id = 0;
    std::string name;
    /// The collection it is filed in (-1 for a collection: collections are filed in nothing); for a
    /// hair, the collection of its figure.
    int         collection = kRootCollection;
    /// A hair's figure (a model index); -1 for everything else.
    int         parentModel = -1;
    int         order = 0;
    bool        hiddenViewport = false; // its own switches
    bool        hiddenRender = false;
    bool        dimmedViewport = false; // hidden by its collection (a hair: by its figure), whatever its own switch says
    bool        dimmedRender = false;
    bool        unselectable = false;   // its own third switch: no click in the viewport selects it
    bool        dimmedSelect = false;   // … by its collection (a hair: by its figure)
    int         detail = 0;             // a light's kind (LightKind); a figure's bone count
    bool        active = false;         // the camera the viewport looks through
    /// A model's own number for the session (Model::serial; 0 for anything else): what a row
    /// is known by ACROSS a change of the list, where an index moves (the panel's open rows).
    unsigned long long serial = 0;

    bool operator==(const OutlineItem& o) const {
        return kind == o.kind && id == o.id && name == o.name && collection == o.collection &&
               parentModel == o.parentModel && order == o.order && hiddenViewport == o.hiddenViewport &&
               hiddenRender == o.hiddenRender && dimmedViewport == o.dimmedViewport &&
               dimmedRender == o.dimmedRender && unselectable == o.unselectable &&
               dimmedSelect == o.dimmedSelect && detail == o.detail && active == o.active && serial == o.serial;
    }
};

/// What is selected, as the outline names it. kind Bone: @p id is the figure's model index,
/// @p bone the selected joint's bone index and @p group the OTHER joints selected with it (the
/// joint group: Armature::groupBones — bone indices of the same figure, never @p bone itself).
/// Nothing selected: valid false.
struct OutlineSelection {
    bool             valid = false;
    OutlineKind      kind = OutlineKind::Object;
    int              id = -1;
    int              bone = -1;
    std::vector<int> group;

    bool operator==(const OutlineSelection& o) const {
        return valid == o.valid && (!valid || (kind == o.kind && id == o.id && bone == o.bone && group == o.group));
    }
};

/// A row named to the window: what it is and its id (OutlineItem::id). What the panel hands over
/// when an edit is of SEVERAL rows at once (its multi-selection).
struct OutlineRef {
    OutlineKind kind = OutlineKind::Object;
    int         id = 0;
};

/// The whole outline as the panel shows it.
struct OutlineView {
    std::vector<OutlineItem> items;
    OutlineSelection         selection;
};

/// One bone of a figure, for the rows under it. Every bone has an entry (a row is known by its
/// bone's index); one that is not LISTED gets no row — the figure's own node above her hips, which
/// the figure's row already stands for — and what hangs from it is listed in its place.
struct OutlineBone {
    std::string name;
    int         parent = -1; // a bone index; -1 for a root
    bool        listed = true;
};

/// Where the panel asks for a row to go (after a drag): into @p collection at @p order. A
/// COLLECTION's placement is its @p order among the collections alone (@p collection is not read).
struct OutlinePlacement {
    OutlineKind kind = OutlineKind::Object;
    int         id = 0;
    int         collection = kRootCollection;
    int         order = 0;
};

/// Whether a row of that kind is a model's (a figure, an object, a null, a splat scene, a hair).
inline bool outlineKindIsModel(OutlineKind kind) {
    return kind == OutlineKind::Figure || kind == OutlineKind::Object || kind == OutlineKind::Splat ||
           kind == OutlineKind::Hair || kind == OutlineKind::Null;
}

} // namespace pose

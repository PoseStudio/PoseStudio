// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file check_outline.cpp
 * @brief Checks of the scene outline's RULES (scene/sceneoutline.h) — the collections the Scene
 *        panel shows, and what it means for an object to be hidden. Header only: no Qt, no device.
 *
 * What the panel's words promise, as rules: a new scene has one collection, the first, which is
 * always there and always listed first; COLLECTIONS ARE FLAT - each stands beside the others,
 * none inside another, in an order of their own; a collection hides what is in it, in the
 * viewport and in a render SEPARATELY, and an object's own switch is kept under it; removing a
 * collection sends what was in it to the first one; new collections get names nobody has and go
 * after the last; and a list of collections that is not sound - a hand-edited project file's,
 * with a missing first collection, a repeated id, an empty name - is MADE sound. Registered with
 * CTest (`ctest -R outline-check`).
 *
 * Exit code = number of failed checks (0 = green).
 */

#include "sceneoutline.h"

#include "checktool.h"

#include <string>
#include <vector>

using pose::kRootCollection;
using pose::OutlineCollection;
using pose::OutlineSlot;

namespace {

using checktool::check;

OutlineCollection collection(int id, int order, const std::string& name = std::string()) {
    OutlineCollection c;
    c.id = id;
    c.order = order;
    c.name = name.empty() ? "C" + std::to_string(id) : name;
    return c;
}

/// The first collection and four more, listed 0, 3, 1, 4, 2 by their orders.
std::vector<OutlineCollection> several() {
    std::vector<OutlineCollection> list = pose::defaultCollections();
    list.push_back(collection(1, 2));
    list.push_back(collection(2, 4));
    list.push_back(collection(3, 1));
    list.push_back(collection(4, 3));
    return list;
}

OutlineSlot slotIn(int collectionId) {
    OutlineSlot slot;
    slot.collection = collectionId;
    return slot;
}

std::vector<int> idsOf(const std::vector<OutlineCollection>& list) {
    std::vector<int> ids;
    for (const OutlineCollection& c : list) {
        ids.push_back(c.id);
    }
    return ids;
}

void checkNewScene() {
    checktool::section("a new scene");
    const std::vector<OutlineCollection> list = pose::defaultCollections();
    check(list.size() == 1 && list[0].id == kRootCollection && list[0].order == 0, "one collection, the first: id 0");
    check(list[0].name == pose::defaultCollectionName() && !list[0].name.empty(), "it has the default name");
    check(!list[0].hiddenViewport && !list[0].hiddenRender, "it is shown, and in renders");
    const OutlineSlot slot;
    check(slot.collection == kRootCollection && !slot.hiddenViewport && !slot.hiddenRender,
          "an object starts in the first collection, shown, and in renders");
}

void checkListed() {
    checktool::section("the order collections are listed in");
    std::vector<OutlineCollection> list = several();
    check(idsOf(pose::collectionsAsListed(list)) == std::vector<int>({0, 3, 1, 4, 2}),
          "the first collection, then the others by their order");
    pose::findCollection(list, kRootCollection)->order = 99;
    check(idsOf(pose::collectionsAsListed(list)).front() == kRootCollection,
          "the first collection is listed first whatever its order says");
    pose::findCollection(list, 4)->order = 1; // the same as collection 3's
    check(idsOf(pose::collectionsAsListed(list)) == std::vector<int>({0, 3, 4, 1, 2}),
          "two collections with one order are listed by id (never at random)");
    check(pose::nextCollectionOrder(several()) == 5, "a new collection's place is after the last");
    check(pose::nextCollectionOrder(pose::defaultCollections()) == 1, "... after the first collection, where it is alone");
    std::vector<OutlineCollection> added = several();
    added.push_back(collection(5, pose::nextCollectionOrder(added)));
    check(idsOf(pose::collectionsAsListed(added)).back() == 5, "so it is listed last");
}

void checkHidden() {
    checktool::section("hidden by a collection");
    std::vector<OutlineCollection> list = several();
    check(!pose::slotHidden(list, slotIn(4), false) && !pose::slotHidden(list, slotIn(4), true),
          "nothing hidden: an object is shown, and in renders");

    pose::findCollection(list, 1)->hiddenViewport = true;
    check(pose::slotHidden(list, slotIn(1), false), "a collection hidden in the viewport hides what is in it");
    check(!pose::slotHidden(list, slotIn(2), false) && !pose::slotHidden(list, slotIn(3), false) &&
              !pose::slotHidden(list, slotIn(kRootCollection), false),
          "... and nothing of any other collection: collections stand beside each other");
    check(!pose::slotHidden(list, slotIn(1), true), "the viewport's switch says nothing about renders");

    pose::findCollection(list, 1)->hiddenViewport = false;
    pose::findCollection(list, 3)->hiddenRender = true;
    check(pose::slotHidden(list, slotIn(3), true) && !pose::slotHidden(list, slotIn(3), false),
          "a collection left out of renders leaves out what is in it, and hides nothing in the viewport");

    OutlineSlot own = slotIn(2);
    own.hiddenViewport = true;
    check(pose::slotHidden(list, own, false) && !pose::slotHidden(list, own, true),
          "an object's own switch hides it, in the viewport alone");
    OutlineSlot lost = slotIn(77);
    check(!pose::slotHidden(list, lost, false) && !pose::collectionHidden(list, 77, true),
          "a collection that does not exist hides nothing");
    check(pose::soundSlot(list, lost).collection == kRootCollection && pose::soundSlot(list, slotIn(3)).collection == 3,
          "an object filed in a collection that does not exist goes to the first; any other stays");

    pose::findCollection(list, kRootCollection)->hiddenRender = true;
    check(pose::slotHidden(list, slotIn(kRootCollection), true) && !pose::slotHidden(list, slotIn(2), true),
          "the first collection's switch goes for what is in IT, not for the other collections");
}

/// THE THIRD SWITCH: whether a click in the viewport may select it — an object's own, or its
/// collection's; it says nothing about what is drawn.
void checkUnselectable() {
    checktool::section("selectable in the viewport");
    std::vector<OutlineCollection> list = several();
    check(!pose::slotUnselectable(list, slotIn(1)) && !pose::slotUnselectable(list, slotIn(kRootCollection)),
          "as made, everything may be selected by a click");

    pose::findCollection(list, 1)->unselectable = true;
    check(pose::slotUnselectable(list, slotIn(1)) && pose::collectionUnselectable(list, 1),
          "a collection made unselectable makes what is in it unselectable");
    check(!pose::slotUnselectable(list, slotIn(2)) && !pose::slotUnselectable(list, slotIn(kRootCollection)),
          "... and nothing of any other collection");
    check(!pose::slotHidden(list, slotIn(1), false) && !pose::slotHidden(list, slotIn(1), true),
          "an unselectable collection hides nothing, in the viewport or in renders");

    pose::findCollection(list, 1)->unselectable = false;
    OutlineSlot own = slotIn(2);
    own.unselectable = true;
    check(pose::slotUnselectable(list, own) && !pose::slotHidden(list, own, false),
          "an object's own switch makes it unselectable, and it is still drawn");
    check(!(own == slotIn(2)), "the switch is part of an object's place (an undo step and a project see it change)");
    OutlineCollection a = *pose::findCollection(list, 1);
    OutlineCollection b = a;
    b.unselectable = true;
    check(!(a == b), "... and of a collection");
    check(!pose::slotUnselectable(list, slotIn(77)) && !pose::collectionUnselectable(list, 77),
          "a collection that does not exist makes nothing unselectable");

    pose::findCollection(list, 3)->unselectable = true;
    const int into = pose::removeCollection(list, 3);
    OutlineSlot moved = slotIn(into);
    check(into == kRootCollection && !pose::slotUnselectable(list, moved),
          "what was in a removed unselectable collection is selectable again in the first");
}

void checkRemove() {
    checktool::section("removing a collection");
    std::vector<OutlineCollection> list = several();
    check(pose::removeCollection(list, kRootCollection) == -1 && list.size() == 5, "the first collection is never removed");
    check(pose::removeCollection(list, 99) == -1 && list.size() == 5, "nor one that does not exist");
    const int to = pose::removeCollection(list, 3);
    check(to == kRootCollection && pose::findCollection(list, 3) == nullptr && list.size() == 4,
          "a removed collection is gone, and says where what was in it goes: the first collection");
    check(idsOf(pose::collectionsAsListed(list)) == std::vector<int>({0, 1, 4, 2}),
          "the others keep their order among themselves");
    check(pose::soundSlot(list, slotIn(3)).collection == kRootCollection,
          "an object still naming the removed collection is in the first");
}

void checkNames() {
    checktool::section("new collections");
    std::vector<OutlineCollection> list = pose::defaultCollections();
    check(pose::nextCollectionId(list) == 1, "the first new collection's id is 1");
    check(pose::nextCollectionName(list) == "Collection 2", "and its name \"Collection 2\"");
    list.push_back(collection(1, 1, "Collection 2"));
    list.push_back(collection(7, 2, "Props"));
    check(pose::nextCollectionId(list) == 8, "an id is one past the highest there is (never one in use)");
    check(pose::nextCollectionName(list) == "Collection 3", "a name is the first of its kind nobody has");
    list.push_back(collection(8, 3, "Collection 4"));
    check(pose::nextCollectionName(list) == "Collection 3", "... a gap in the numbers is filled first");
}

void checkSanitize() {
    checktool::section("a list that is not sound");
    std::vector<OutlineCollection> empty;
    pose::sanitizeCollections(empty);
    check(empty.size() == 1 && empty[0].id == kRootCollection && !empty[0].name.empty(),
          "an empty list becomes the first collection alone");

    std::vector<OutlineCollection> noRoot = {collection(2, 5), collection(3, 2)};
    pose::sanitizeCollections(noRoot);
    check(noRoot.size() == 3 && pose::findCollection(noRoot, kRootCollection) != nullptr,
          "a list with no first collection is given one");
    check(idsOf(pose::collectionsAsListed(noRoot)) == std::vector<int>({0, 3, 2}), "... listed first, the others as they were");

    std::vector<OutlineCollection> twice = pose::defaultCollections();
    twice.push_back(collection(1, 1, "kept"));
    twice.push_back(collection(1, 2, "dropped"));
    twice.push_back(collection(-4, 3));
    pose::sanitizeCollections(twice);
    check(twice.size() == 2 && pose::findCollection(twice, 1)->name == "kept",
          "an id met twice is kept once (the first), a negative id not at all");

    std::vector<OutlineCollection> wrongRoot = {collection(kRootCollection, 9, "Mine"), collection(3, 1)};
    wrongRoot.push_back(collection(4, 2));
    wrongRoot[2].name.clear();
    pose::sanitizeCollections(wrongRoot);
    check(pose::findCollection(wrongRoot, kRootCollection)->order == 0 &&
              pose::findCollection(wrongRoot, kRootCollection)->name == "Mine",
          "the first collection's order is 0 whatever the list says, and it keeps its name");
    check(!pose::findCollection(wrongRoot, 4)->name.empty(), "no collection is left without a name");

    std::vector<OutlineCollection> sound = several();
    pose::findCollection(sound, 3)->hiddenRender = true;
    pose::findCollection(sound, 2)->order = 5;
    std::vector<OutlineCollection> same = sound;
    pose::sanitizeCollections(same);
    check(same == sound, "a sound list is left exactly as it is");
}

const char* const kUsage =
    "usage: PoseStudioOutlineCheck    the checks of the scene outline's rules: collections, and what hides what\n"
    "                                 (CTest outline-check); it takes no arguments\n";

} // namespace

int main(int argc, char** argv) {
    if (const int code = checktool::argumentsExit(argc, argv, {}, kUsage); code >= 0) {
        return code;
    }
    checkNewScene();
    checkListed();
    checkHidden();
    checkUnselectable();
    checkRemove();
    checkNames();
    checkSanitize();
    return checktool::finish();
}

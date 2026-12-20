// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialxml.h
 * @brief A SMALL XML READER — elements and attributes, which is all a MaterialX document
 *        (materialxfile.h) is made of. Comments, processing instructions, a doctype and character
 *        data are passed over.
 *
 * It is a file of its own because it is the part of the MaterialX reader that meets a file's
 * bytes first, and so the part with the rules for a damaged or hostile one:
 *   - the elements nest no deeper than kMaxXmlDepth (the tree is torn down by its destructors,
 *     one call a level: without a limit a file of unclosed tags overflowed the stack);
 *   - NO entity is expanded but the five XML names and numeric character references — there is
 *     no doctype processing, so no entity can expand into more entities — and a reference that
 *     is no character XML can hold (0, half a surrogate pair, past the last code point) stays as
 *     written: no NUL and no invalid UTF-8 ever reaches a name or a path;
 *   - every scan is linear in the text (an entity is looked for within the few characters one
 *     can be long, never to the end of the attribute);
 *   - malformed markup is an error with its line, never a guess.
 * No external library joins the build for it: a MaterialX document needs nothing else.
 * Qt-free: std alone.
 */

#ifndef MATERIALXML_H
#define MATERIALXML_H

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pose::xml {

/// One element: its name, its attributes in the file's order, its child elements, and the
/// element it lies in (null for the nameless document node a parse returns).
struct Xml {
    std::string                                      name;
    std::vector<std::pair<std::string, std::string>> attributes;
    std::vector<std::unique_ptr<Xml>>                children;
    const Xml*                                       parent = nullptr;

    const std::string* find(const char* key) const {
        for (const auto& attribute : attributes) {
            if (attribute.first == key) {
                return &attribute.second;
            }
        }
        return nullptr;
    }
    std::string get(const char* key, const std::string& fallback = std::string()) const {
        const std::string* value = find(key);
        return value != nullptr ? *value : fallback;
    }
    /// Whether attribute @p key is @p value — an attribute the element does not have being the
    /// empty value, as get() reads it — without the copy get() makes (what a lookup among many
    /// elements asks of each).
    bool is(const char* key, std::string_view value) const {
        const std::string* own = find(key);
        return own != nullptr ? *own == value : value.empty();
    }
};

/// Whether @p c is XML white space.
bool isSpace(char c);

/// An attribute value with its entities resolved: the five XML names (amp, lt, gt, quot, apos)
/// and numeric character references (as UTF-8). Anything else stays as written.
std::string decodeEntities(const std::string& text);

/// How deep the elements of a document may nest (the nameless document node counted).
inline constexpr std::size_t kMaxXmlDepth = 64;

/// Parses @p text into a tree under a nameless document node. Null with @p error on malformed
/// markup (an unclosed tag, a closing tag that closes nothing, an attribute without its quotes,
/// elements nested past kMaxXmlDepth).
std::unique_ptr<Xml> parseXml(const std::string& text, std::string& error);

/// The nearest value of an attribute that elements INHERIT (MaterialX's fileprefix and
/// colorspace): the element's own, else its parent's, and so on up to the document.
std::string inherited(const Xml& from, const char* key);

} // namespace pose::xml

#endif // MATERIALXML_H

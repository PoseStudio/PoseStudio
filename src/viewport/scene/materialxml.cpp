// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file materialxml.cpp
 * @brief Implementation of the small XML reader. See materialxml.h.
 */

#include "materialxml.h"

#include <algorithm>
#include <cstdlib>

namespace pose::xml {

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string decodeEntities(const std::string& text) {
    if (text.find('&') == std::string::npos) {
        return text;
    }
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '&') {
            out += text[i];
            continue;
        }
        // The entity's end, looked for no further than an entity can be long ("&#x10FFFF;" ends
        // ten characters past its '&'). Searched to the END of the value for every '&', a value
        // of many ampersands and no semicolon was read in quadratic time: megabytes of them kept
        // the reader busy for minutes.
        const std::size_t limit = std::min(text.size(), i + 11);
        std::size_t       end = i + 1;
        while (end < limit && text[end] != ';') {
            ++end;
        }
        if (end >= limit) {
            out += '&';
            continue;
        }
        const std::string entity = text.substr(i + 1, end - i - 1);
        if (entity == "amp") {
            out += '&';
        } else if (entity == "lt") {
            out += '<';
        } else if (entity == "gt") {
            out += '>';
        } else if (entity == "quot") {
            out += '"';
        } else if (entity == "apos") {
            out += '\'';
        } else if (entity.size() > 1 && entity[0] == '#') {
            const bool hex = entity[1] == 'x' || entity[1] == 'X';
            const long code = std::strtol(entity.c_str() + (hex ? 2 : 1), nullptr, hex ? 16 : 10);
            // Only a character XML can hold: a tab, a line end, or anything from the space up
            // that is not half of a surrogate pair. Anything else (0, a negative number, a
            // surrogate, a value past the last code point) would put a NUL or bytes that are
            // not UTF-8 into a name or a path: it stays as written.
            const bool character = code == 0x9 || code == 0xA || code == 0xD || (code >= 0x20 && code < 0xD800) ||
                                   (code >= 0xE000 && code <= 0x10FFFF);
            // (UTF-8: a path may hold any character.)
            if (!character) {
                out += text.substr(i, end - i + 1);
            } else if (code < 0x80) {
                out += static_cast<char>(code);
            } else if (code < 0x800) {
                out += static_cast<char>(0xC0 | (code >> 6));
                out += static_cast<char>(0x80 | (code & 0x3F));
            } else if (code < 0x10000) {
                out += static_cast<char>(0xE0 | (code >> 12));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            } else {
                out += static_cast<char>(0xF0 | (code >> 18));
                out += static_cast<char>(0x80 | ((code >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (code & 0x3F));
            }
        } else {
            out += text.substr(i, end - i + 1); // an entity this reader does not know: as written
        }
        i = end;
    }
    return out;
}

/// Parses @p text into a tree under a nameless document node. Null with @p error on malformed
/// markup (an unclosed tag, a closing tag that closes nothing, an attribute without its quotes,
/// elements nested past kMaxXmlDepth).
std::unique_ptr<Xml> parseXml(const std::string& text, std::string& error) {
    auto                document = std::make_unique<Xml>();
    std::vector<Xml*>   open{document.get()};
    const std::size_t   size = text.size();
    std::size_t         i = 0;
    const auto          fail = [&](std::size_t at, const std::string& what) {
        const long line = 1 + static_cast<long>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(std::min(at, size)), '\n'));
        error = "line " + std::to_string(line) + ": " + what;
        return std::unique_ptr<Xml>();
    };
    while (i < size) {
        const std::size_t tag = text.find('<', i);
        if (tag == std::string::npos) {
            break;
        }
        i = tag;
        if (text.compare(i, 4, "<!--") == 0) {
            const std::size_t end = text.find("-->", i + 4);
            if (end == std::string::npos) {
                return fail(i, "a comment is not closed");
            }
            i = end + 3;
            continue;
        }
        if (text.compare(i, 9, "<![CDATA[") == 0) {
            const std::size_t end = text.find("]]>", i + 9);
            if (end == std::string::npos) {
                return fail(i, "a CDATA section is not closed");
            }
            i = end + 3;
            continue;
        }
        if (text.compare(i, 2, "<?") == 0 || text.compare(i, 2, "<!") == 0) {
            const std::size_t end = text.find('>', i + 2);
            if (end == std::string::npos) {
                return fail(i, "a declaration is not closed");
            }
            i = end + 1;
            continue;
        }
        if (text.compare(i, 2, "</") == 0) {
            const std::size_t end = text.find('>', i + 2);
            if (end == std::string::npos) {
                return fail(i, "a closing tag is not closed");
            }
            std::string name = text.substr(i + 2, end - i - 2);
            while (!name.empty() && isSpace(name.back())) {
                name.pop_back();
            }
            if (open.size() < 2 || open.back()->name != name) {
                return fail(i, "</" + name + "> closes nothing");
            }
            open.pop_back();
            i = end + 1;
            continue;
        }
        // An element: its name, its attributes, and whether it stays open.
        std::size_t p = i + 1;
        const std::size_t nameStart = p;
        while (p < size && !isSpace(text[p]) && text[p] != '/' && text[p] != '>') {
            ++p;
        }
        if (p == nameStart) {
            return fail(i, "a tag has no name");
        }
        auto element = std::make_unique<Xml>();
        element->name = text.substr(nameStart, p - nameStart);
        element->parent = open.back();
        bool stays = false;
        for (;;) {
            while (p < size && isSpace(text[p])) {
                ++p;
            }
            if (p >= size) {
                return fail(i, "<" + element->name + "> is not closed");
            }
            if (text[p] == '>') {
                ++p;
                stays = true;
                break;
            }
            if (text[p] == '/' && p + 1 < size && text[p + 1] == '>') {
                p += 2;
                break;
            }
            const std::size_t keyStart = p;
            while (p < size && !isSpace(text[p]) && text[p] != '=' && text[p] != '>' && text[p] != '/') {
                ++p;
            }
            if (p == keyStart) {
                return fail(p, "unexpected '" + std::string(1, text[p]) + "' in <" + element->name + ">");
            }
            const std::string key = text.substr(keyStart, p - keyStart);
            while (p < size && isSpace(text[p])) {
                ++p;
            }
            if (p >= size || text[p] != '=') {
                element->attributes.emplace_back(key, std::string());
                continue;
            }
            ++p;
            while (p < size && isSpace(text[p])) {
                ++p;
            }
            if (p >= size || (text[p] != '"' && text[p] != '\'')) {
                return fail(p, "the value of " + key + " in <" + element->name + "> is not quoted");
            }
            const char        quote = text[p];
            const std::size_t end = text.find(quote, p + 1);
            if (end == std::string::npos) {
                return fail(p, "the value of " + key + " in <" + element->name + "> is not closed");
            }
            element->attributes.emplace_back(key, decodeEntities(text.substr(p + 1, end - p - 1)));
            p = end + 1;
        }
        Xml* raw = element.get();
        open.back()->children.push_back(std::move(element));
        if (stays) {
            // (A MaterialX document nests four deep. The tree is torn down by its destructors,
            // one call per level: without a limit a file of a hundred thousand unclosed tags
            // overflowed the stack on its way to the "is not closed" error.)
            if (open.size() > kMaxXmlDepth) {
                return fail(i, "the document is nested too deeply");
            }
            open.push_back(raw);
        }
        i = p;
    }
    if (open.size() > 1) {
        return fail(size, "<" + open.back()->name + "> is not closed");
    }
    return document;
}

/// The nearest value of an attribute that elements INHERIT (fileprefix, colorspace): the
/// element's own, else its parent's, and so on up to the document.
std::string inherited(const Xml& from, const char* key) {
    for (const Xml* at = &from; at != nullptr; at = at->parent) {
        if (const std::string* value = at->find(key)) {
            return *value;
        }
    }
    return std::string();
}

} // namespace pose::xml

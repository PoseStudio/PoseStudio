// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file colorlut.cpp
 * @brief Implements the color LUT (see colorlut.h): the `.cube` reader, the lookup, the cache.
 */

#include "colorlut.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <system_error>
#include <unordered_map>

namespace pose {

namespace {

/// The largest table a file may declare (a 3D LUT of 256 a side is 50 million numbers: nothing a
/// grading tool writes is larger).
constexpr int kMostDeclaredSize3D = 256;
constexpr int kMostDeclaredSize1D = 65536;

inline std::size_t cell(int size, int r, int g, int b) {
    return (static_cast<std::size_t>(b) * static_cast<std::size_t>(size) + static_cast<std::size_t>(g)) *
               static_cast<std::size_t>(size) * 3u +
           static_cast<std::size_t>(r) * 3u;
}

/// The next whitespace-separated word of @p line from @p at on (empty at the line's end).
std::string nextWord(const std::string& line, std::size_t& at) {
    while (at < line.size() && (line[at] == ' ' || line[at] == '\t' || line[at] == '\r')) {
        ++at;
    }
    const std::size_t begin = at;
    while (at < line.size() && line[at] != ' ' && line[at] != '\t' && line[at] != '\r') {
        ++at;
    }
    return line.substr(begin, at - begin);
}

bool numberOf(const std::string& word, float& value) {
    if (word.empty()) {
        return false;
    }
    char*        end = nullptr;
    const double parsed = std::strtod(word.c_str(), &end);
    if (end == word.c_str() || *end != '\0' || !std::isfinite(parsed)) {
        return false;
    }
    value = static_cast<float>(parsed);
    return true;
}

bool threeNumbers(const std::string& line, std::size_t at, float out[3]) {
    for (int k = 0; k < 3; ++k) {
        if (!numberOf(nextWord(line, at), out[k])) {
            return false;
        }
    }
    return nextWord(line, at).empty();
}

std::string atLine(int line, const std::string& what) {
    return "line " + std::to_string(line) + ": " + what;
}

struct Cached {
    std::shared_ptr<const ColorLut> lut;
    std::string                     error;
    std::uintmax_t                  bytes = 0;
    std::filesystem::file_time_type written{};
};

std::mutex& cacheMutex() {
    static std::mutex mutex;
    return mutex;
}

std::unordered_map<std::string, Cached>& cache() {
    static std::unordered_map<std::string, Cached> entries;
    return entries;
}

} // namespace

glm::vec3 ColorLut::at(const glm::vec3& e) const {
    if (empty()) {
        return e;
    }
    const float most = static_cast<float>(size - 1);
    const float fr = std::clamp(e.r, 0.0f, 1.0f) * most;
    const float fg = std::clamp(e.g, 0.0f, 1.0f) * most;
    const float fb = std::clamp(e.b, 0.0f, 1.0f) * most;
    const int   r0 = std::min(static_cast<int>(fr), size - 2);
    const int   g0 = std::min(static_cast<int>(fg), size - 2);
    const int   b0 = std::min(static_cast<int>(fb), size - 2);
    const float tr = fr - static_cast<float>(r0);
    const float tg = fg - static_cast<float>(g0);
    const float tb = fb - static_cast<float>(b0);
    glm::vec3   out(0.0f);
    for (int k = 0; k < 8; ++k) {
        const int   dr = k & 1;
        const int   dg = (k >> 1) & 1;
        const int   db = (k >> 2) & 1;
        const float w = (dr ? tr : 1.0f - tr) * (dg ? tg : 1.0f - tg) * (db ? tb : 1.0f - tb);
        const float* p = rgb.data() + cell(size, r0 + dr, g0 + dg, b0 + db);
        out += glm::vec3(p[0], p[1], p[2]) * w;
    }
    return out;
}

bool readColorLut(const std::string& text, ColorLut& lut, std::string& error) {
    lut = ColorLut();
    int                size3 = 0;
    int                size1 = 0;
    float              low[3] = {0.0f, 0.0f, 0.0f};
    float              high[3] = {1.0f, 1.0f, 1.0f};
    std::vector<float> rows;
    std::string        title;
    std::size_t        wanted = 0;
    int                lineNumber = 0;
    // (A byte-order mark some editors put before the text is no part of it.)
    std::size_t begin = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    while (begin <= text.size()) {
        std::size_t end = text.find('\n', begin);
        if (end == std::string::npos) {
            end = text.size();
        }
        const std::string line = text.substr(begin, end - begin);
        begin = end + 1;
        ++lineNumber;
        std::size_t       at = 0;
        const std::string first = nextWord(line, at);
        if (first.empty() || first[0] == '#') {
            continue;
        }
        if (first == "TITLE") {
            const std::size_t open = line.find('"', at);
            const std::size_t close = open == std::string::npos ? open : line.find('"', open + 1);
            if (close != std::string::npos) {
                title = line.substr(open + 1, close - open - 1);
            }
            continue;
        }
        if (first == "LUT_3D_SIZE" || first == "LUT_1D_SIZE") {
            float size = 0.0f;
            if (!numberOf(nextWord(line, at), size) || size != std::floor(size)) {
                error = atLine(lineNumber, "the table's size is not a whole number");
                return false;
            }
            const bool three = first == "LUT_3D_SIZE";
            if (size < 2.0f || size > static_cast<float>(three ? kMostDeclaredSize3D : kMostDeclaredSize1D)) {
                error = atLine(lineNumber, "a table of " + std::to_string(static_cast<long long>(size)) +
                                               " points a side is out of range");
                return false;
            }
            if (size3 != 0 || size1 != 0) {
                error = atLine(lineNumber, "the table's size is given twice");
                return false;
            }
            (three ? size3 : size1) = static_cast<int>(size);
            wanted = three ? static_cast<std::size_t>(size3) * static_cast<std::size_t>(size3) * static_cast<std::size_t>(size3)
                           : static_cast<std::size_t>(size1);
            rows.reserve(wanted * 3u);
            continue;
        }
        if (first == "DOMAIN_MIN" || first == "DOMAIN_MAX") {
            if (!threeNumbers(line, at, first == "DOMAIN_MIN" ? low : high)) {
                error = atLine(lineNumber, first + " is not three numbers");
                return false;
            }
            continue;
        }
        if (first == "LUT_3D_INPUT_RANGE" || first == "LUT_1D_INPUT_RANGE") {
            float a = 0.0f;
            float b = 1.0f;
            if (!numberOf(nextWord(line, at), a) || !numberOf(nextWord(line, at), b)) {
                error = atLine(lineNumber, first + " is not two numbers");
                return false;
            }
            low[0] = low[1] = low[2] = a;
            high[0] = high[1] = high[2] = b;
            continue;
        }
        // A keyword this reader does not know (a word that begins with a letter) is passed over:
        // programs write a few of their own.
        if ((first[0] >= 'A' && first[0] <= 'Z') || (first[0] >= 'a' && first[0] <= 'z')) {
            continue;
        }
        // A row of the table: three numbers.
        float row[3];
        if (!threeNumbers(line, 0, row)) {
            error = atLine(lineNumber, "expected three numbers");
            return false;
        }
        if (wanted == 0) {
            error = atLine(lineNumber, "a row of numbers before the table's size");
            return false;
        }
        if (rows.size() >= wanted * 3u) {
            error = atLine(lineNumber, "more rows than the table's size says");
            return false;
        }
        rows.insert(rows.end(), row, row + 3);
    }
    if (wanted == 0) {
        error = "no table size (LUT_3D_SIZE or LUT_1D_SIZE): not a .cube color LUT";
        return false;
    }
    if (rows.size() != wanted * 3u) {
        error = "the table has " + std::to_string(rows.size() / 3u) + " rows where its size says " + std::to_string(wanted);
        return false;
    }
    for (int k = 0; k < 3; ++k) {
        if (!(high[k] > low[k])) {
            error = "the input range is empty (DOMAIN_MIN is not under DOMAIN_MAX)";
            return false;
        }
    }

    ColorLut read;
    read.title = title;
    if (size3 != 0) {
        read.size = size3;
        read.rgb = std::move(rows);
    } else {
        // One curve a channel: the 3D table it stands for (each channel's output depends on that
        // channel alone).
        const int n = std::min(size1, 33);
        read.size = n;
        read.rgb.resize(static_cast<std::size_t>(n) * static_cast<std::size_t>(n) * static_cast<std::size_t>(n) * 3u);
        const auto curve = [&](int channel, float x) {
            const float f = std::clamp(x, 0.0f, 1.0f) * static_cast<float>(size1 - 1);
            const int   i = std::min(static_cast<int>(f), size1 - 2);
            const float t = f - static_cast<float>(i);
            return rows[static_cast<std::size_t>(i) * 3u + static_cast<std::size_t>(channel)] * (1.0f - t) +
                   rows[static_cast<std::size_t>(i + 1) * 3u + static_cast<std::size_t>(channel)] * t;
        };
        const float step = 1.0f / static_cast<float>(n - 1);
        for (int b = 0; b < n; ++b) {
            for (int g = 0; g < n; ++g) {
                for (int r = 0; r < n; ++r) {
                    const std::size_t i = cell(n, r, g, b);
                    read.rgb[i] = curve(0, static_cast<float>(r) * step);
                    read.rgb[i + 1] = curve(1, static_cast<float>(g) * step);
                    read.rgb[i + 2] = curve(2, static_cast<float>(b) * step);
                }
            }
        }
    }
    const bool unitDomain = low[0] == 0.0f && low[1] == 0.0f && low[2] == 0.0f && high[0] == 1.0f && high[1] == 1.0f && high[2] == 1.0f;
    if (!unitDomain || read.size > kColorLutMostSize) {
        // A table over another input range, or a larger one than is kept: the table it is over
        // 0..1 at a size that is kept. (A color outside the file's range reads its edge.)
        const int size = std::min(read.size, kColorLutMostSize);
        ColorLut  over;
        over.size = size;
        over.title = read.title;
        over.rgb.resize(static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * static_cast<std::size_t>(size) * 3u);
        const float step = 1.0f / static_cast<float>(size - 1);
        for (int b = 0; b < size; ++b) {
            for (int g = 0; g < size; ++g) {
                for (int r = 0; r < size; ++r) {
                    const glm::vec3 in((static_cast<float>(r) * step - low[0]) / (high[0] - low[0]),
                                       (static_cast<float>(g) * step - low[1]) / (high[1] - low[1]),
                                       (static_cast<float>(b) * step - low[2]) / (high[2] - low[2]));
                    const glm::vec3   c = read.at(in);
                    const std::size_t i = cell(size, r, g, b);
                    over.rgb[i] = c.r;
                    over.rgb[i + 1] = c.g;
                    over.rgb[i + 2] = c.b;
                }
            }
        }
        read = std::move(over);
    }
    // (What a LUT gives is a display color: held to what a display shows.)
    for (float& v : read.rgb) {
        v = std::clamp(v, 0.0f, 1.0f);
    }
    lut = std::move(read);
    return true;
}

std::shared_ptr<const ColorLut> colorLutFor(const std::string& pathUtf8, std::string* error) {
    if (error != nullptr) {
        error->clear();
    }
    if (pathUtf8.empty()) {
        return nullptr;
    }
    std::error_code             failed;
    const std::filesystem::path path = std::filesystem::u8path(pathUtf8);
    const std::uintmax_t        bytes = std::filesystem::file_size(path, failed);
    if (failed) {
        if (error != nullptr) {
            *error = "the file is not there";
        }
        return nullptr;
    }
    const std::filesystem::file_time_type written = std::filesystem::last_write_time(path, failed);

    std::lock_guard<std::mutex> lock(cacheMutex());
    Cached&                     entry = cache()[pathUtf8];
    if ((entry.lut != nullptr || !entry.error.empty()) && entry.bytes == bytes && entry.written == written) {
        if (error != nullptr) {
            *error = entry.error;
        }
        return entry.lut;
    }
    entry = Cached();
    entry.bytes = bytes;
    entry.written = written;
    // (A .cube of 65 points a side is some 8 MB of text; anything far larger is no LUT.)
    if (bytes > 512u * 1024u * 1024u) {
        entry.error = "the file is too large to be a color LUT";
    } else {
        std::ifstream in(path, std::ios::binary);
        if (!in) {
            entry.error = "the file cannot be read";
        } else {
            std::ostringstream text;
            text << in.rdbuf();
            ColorLut read;
            if (readColorLut(text.str(), read, entry.error)) {
                entry.lut = std::make_shared<const ColorLut>(std::move(read));
            }
        }
    }
    if (error != nullptr) {
        *error = entry.error;
    }
    return entry.lut;
}

ColorLut identityColorLut(int size) {
    ColorLut lut;
    lut.size = std::clamp(size, kColorLutLeastSize, kColorLutMostSize);
    const int n = lut.size;
    lut.rgb.resize(static_cast<std::size_t>(n) * static_cast<std::size_t>(n) * static_cast<std::size_t>(n) * 3u);
    const float step = 1.0f / static_cast<float>(n - 1);
    for (int b = 0; b < n; ++b) {
        for (int g = 0; g < n; ++g) {
            for (int r = 0; r < n; ++r) {
                const std::size_t i = cell(n, r, g, b);
                lut.rgb[i] = static_cast<float>(r) * step;
                lut.rgb[i + 1] = static_cast<float>(g) * step;
                lut.rgb[i + 2] = static_cast<float>(b) * step;
            }
        }
    }
    return lut;
}

std::string colorLutText(const ColorLut& lut) {
    std::ostringstream out;
    out.precision(6);
    out << std::fixed;
    if (!lut.title.empty()) {
        out << "TITLE \"" << lut.title << "\"\n";
    }
    out << "LUT_3D_SIZE " << lut.size << "\n";
    for (std::size_t i = 0; i + 2 < lut.rgb.size(); i += 3) {
        out << lut.rgb[i] << ' ' << lut.rgb[i + 1] << ' ' << lut.rgb[i + 2] << "\n";
    }
    return out.str();
}

} // namespace pose

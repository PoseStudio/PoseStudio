// SPDX-License-Identifier: AGPL-3.0-only
// Copyright (C) 2026 PoseFoundation LLC and the PoseStudio contributors.
// Licensed under the GNU AGPL v3 with the additional terms in LICENSE-ADDITIONAL-TERMS.txt.
/**
 * @file vulkancommon.h
 * @brief Small, header-only utilities shared across every Vulkan module.
 *
 * Deliberately tiny: just the things every rendering file needs (error checking,
 * a human-readable VkResult string, the global frames-in-flight constant). Keep
 * heavyweight helpers in their own translation units so this stays cheap to include.
 * (Colors don't belong here either — the selection's are in selectionstyle.h, the viewport's
 * background in viewportcolors.h.)
 *
 * NOTE: This subsystem links the Vulkan loader directly (CMake's Vulkan::Vulkan),
 * so we call vkXxx functions normally. QVulkanInstance is used only to create the
 * VkInstance and the per-window VkSurfaceKHR — see VulkanContext / VulkanWindow.
 */

#ifndef VULKANCOMMON_H
#define VULKANCOMMON_H

#include <vulkan/vulkan.h>

#include <stdexcept>
#include <string>

namespace pose {

/// How many frames the CPU is allowed to record ahead of the GPU. Two gives good
/// overlap without the input latency of triple-buffering the command stream.
inline constexpr int kMaxFramesInFlight = 2;

/// Maps a VkResult to its enum name for diagnostics. Only the codes this app can
/// realistically hit are spelled out; anything else falls back to the raw integer.
inline std::string vkResultString(VkResult result) {
    switch (result) {
        case VK_SUCCESS:                        return "VK_SUCCESS";
        case VK_NOT_READY:                      return "VK_NOT_READY";
        case VK_TIMEOUT:                        return "VK_TIMEOUT";
        case VK_SUBOPTIMAL_KHR:                 return "VK_SUBOPTIMAL_KHR";
        case VK_ERROR_OUT_OF_HOST_MEMORY:       return "VK_ERROR_OUT_OF_HOST_MEMORY";
        case VK_ERROR_OUT_OF_DEVICE_MEMORY:     return "VK_ERROR_OUT_OF_DEVICE_MEMORY";
        case VK_ERROR_INITIALIZATION_FAILED:    return "VK_ERROR_INITIALIZATION_FAILED";
        case VK_ERROR_DEVICE_LOST:              return "VK_ERROR_DEVICE_LOST";
        case VK_ERROR_SURFACE_LOST_KHR:         return "VK_ERROR_SURFACE_LOST_KHR";
        case VK_ERROR_OUT_OF_DATE_KHR:          return "VK_ERROR_OUT_OF_DATE_KHR";
        case VK_ERROR_EXTENSION_NOT_PRESENT:    return "VK_ERROR_EXTENSION_NOT_PRESENT";
        case VK_ERROR_FEATURE_NOT_PRESENT:      return "VK_ERROR_FEATURE_NOT_PRESENT";
        case VK_ERROR_INCOMPATIBLE_DRIVER:      return "VK_ERROR_INCOMPATIBLE_DRIVER";
        default:                                return "VkResult(" + std::to_string(static_cast<int>(result)) + ")";
    }
}

/// Thrown by VK_CHECK on any non-success VkResult. Caught at the VulkanWindow boundaries —
/// initializeVulkan() for setup failures, renderFrame() and the environment-bake apply for
/// runtime failures (e.g. device lost) — each of which tears the renderer down and reports
/// the failure rather than letting the exception escape Qt's event loop and abort the app.
class VulkanError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

/// The file NAME of a source path (what follows its last '/' or '\\'). __FILE__ is, with most
/// compilers, the path the build machine compiled the file at — a CI runner's checkout folder, a
/// developer's home directory — and a VulkanError's text is shown to the USER (a Cartoon render
/// that does not fit the device, a headset whose targets cannot be made, a lost device): the
/// name and the line are what a bug report needs, the rest of the path means nothing to its
/// reader and says something about the machine that built the program.
inline const char* sourceFileName(const char* path) {
    const char* name = path;
    for (const char* p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') {
            name = p + 1;
        }
    }
    return name;
}

/**
 * @brief Aborts the current operation (by throwing VulkanError) if @p result is not
 *        VK_SUCCESS, tagging the message with the call site (the failed expression, the result's
 *        name, the source file's name and the line).
 *
 * Use the VK_CHECK macro rather than calling this directly so __FILE__/__LINE__ are
 * captured automatically.
 */
inline void vkCheckImpl(VkResult result, const char* expr, const char* file, int line) {
    if (result != VK_SUCCESS) {
        throw VulkanError(std::string("Vulkan call failed: ") + expr + " -> " + vkResultString(result) + " (" +
                          sourceFileName(file) + ":" + std::to_string(line) + ")");
    }
}

} // namespace pose

// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): a macro is the only way to capture the call site.
#define VK_CHECK(expr) ::pose::vkCheckImpl((expr), #expr, __FILE__, __LINE__)

#endif // VULKANCOMMON_H

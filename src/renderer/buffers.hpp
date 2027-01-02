// Buffers of values that shaders read and write, whose structs are laid out as their C++ twins are.
#pragma once

#include "device.hpp"
#include "memory.hpp"
#include "vulkan.hpp"
#include <wulfhilde/renderer/device_error.hpp>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <expected>
#include <span>

namespace wulfhilde::detail {

/// What a buffer that shaders read and write is used for.
inline constexpr VkBufferUsageFlags shader_buffer_usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;

/// Makes a buffer for shaders to read and write that holds a number of values of a type, and at
/// least one.
template <typename T>
[[nodiscard]] std::expected<Buffer, DeviceError> buffer_of(const Device& device,
                                                           std::size_t count) {
    return Buffer::create(device.allocator(), device.get(),
                          std::max<std::size_t>(count, 1) * sizeof(T), shader_buffer_usage);
}

/// Makes a buffer for shaders that holds some values.
template <typename T>
[[nodiscard]] std::expected<Buffer, DeviceError> upload(const Device& device,
                                                        std::span<const T> values) {
    auto buffer = buffer_of<T>(device, values.size());
    if (buffer && !values.empty()) {
        std::memcpy(buffer->memory().data(), values.data(), values.size_bytes());
    }
    return buffer;
}

} // namespace wulfhilde::detail

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

namespace gvfg::internal
{
// Smallest struct_size each API accepts: the 4.0 size. When a later version
// appends fields to T, specialize this with the offset of the first appended
// field, e.g.
//   template <> inline constexpr size_t kMinStructSize<gvfg_frame_t> = offsetof(gvfg_frame_t, new_field);
// so 4.0 callers keep working with the newer DLL. Read an appended field only
// when the caller's struct_size covers it.
template <typename T>
inline constexpr size_t kMinStructSize = sizeof(T);

// Every public structure starts with struct_size.
template <typename T>
bool has_valid_struct_size(const T *value)
{
    return value && value->struct_size >= kMinStructSize<T>;
}

// Error detail for a failed has_valid_struct_size() check. Callers upgrading
// from SDK 3.x commonly zero-initialize structures, so name the actual cause
// instead of a combined "null or struct_size" message.
template <typename T>
std::string struct_size_rejection(const char *api, const char *param,
                                  const char *type_name, const T *value)
{
    std::string message = std::string(api) + " rejected: " + param;
    if (!value)
        return message + " is null";
    return message + "->struct_size is " + std::to_string(value->struct_size) +
           ", expected at least " + std::to_string(kMinStructSize<T>) +
           "; set it to sizeof(" + type_name + ") before the call";
}

// Writes no more than the caller's struct_size or this DLL's sizeof(T),
// and reports the number of bytes written back in struct_size.
template <typename T>
void store_sized(T *destination, T value, size_t callerSize)
{
    const size_t written = (std::min)(callerSize, sizeof(T));
    value.struct_size = static_cast<uint32_t>(written);
    std::memcpy(destination, &value, written);
}

template <typename T>
void store_sized(T *destination, T value)
{
    store_sized(destination, value, destination->struct_size);
}
} // namespace gvfg::internal

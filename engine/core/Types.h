#pragma once
#include <cstdint>
#include <cstddef>

namespace hz {
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using f32 = float;
using f64 = double;

struct NonCopyable {
    NonCopyable() = default;
    NonCopyable(const NonCopyable&) = delete;
    NonCopyable& operator=(const NonCopyable&) = delete;
};
} // namespace hz

#if defined(_MSC_VER)
#define HZ_FORCEINLINE __forceinline
#else
#define HZ_FORCEINLINE inline __attribute__((always_inline))
#endif

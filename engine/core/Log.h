#pragma once
#include <cstdio>
#include <cstdlib>

namespace hz::log {
enum class Level { Trace, Info, Warn, Error };
void write(Level level, const char* fmt, ...);
void setMinLevel(Level level);
} // namespace hz::log

#define HZ_TRACE(...) ::hz::log::write(::hz::log::Level::Trace, __VA_ARGS__)
#define HZ_INFO(...) ::hz::log::write(::hz::log::Level::Info, __VA_ARGS__)
#define HZ_WARN(...) ::hz::log::write(::hz::log::Level::Warn, __VA_ARGS__)
#define HZ_ERROR(...) ::hz::log::write(::hz::log::Level::Error, __VA_ARGS__)

#define HZ_ASSERT(cond, ...)                                                                    \
    do {                                                                                        \
        if (!(cond)) {                                                                          \
            ::hz::log::write(::hz::log::Level::Error, "ASSERT FALLIDO: %s (%s:%d)", #cond,      \
                             __FILE__, __LINE__);                                               \
            ::hz::log::write(::hz::log::Level::Error, "" __VA_ARGS__);                          \
            std::abort();                                                                       \
        }                                                                                       \
    } while (0)

#define HZ_FATAL(...)                                                                           \
    do {                                                                                        \
        ::hz::log::write(::hz::log::Level::Error, __VA_ARGS__);                                 \
        std::abort();                                                                           \
    } while (0)

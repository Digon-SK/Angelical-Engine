#include "Log.h"
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <mutex>

namespace hz::log {
static std::atomic<Level> g_min{Level::Info};
static std::mutex g_mutex;

void setMinLevel(Level level) { g_min = level; }

void write(Level level, const char* fmt, ...) {
    if (level < g_min.load(std::memory_order_relaxed) || !fmt || !*fmt) return;
    char buffer[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof(buffer), fmt, args);
    va_end(args);
    static const char* tags[] = {"TRACE", "INFO ", "WARN ", "ERROR"};
    static const auto start = std::chrono::steady_clock::now();
    double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::lock_guard lock(g_mutex);
    FILE* out = level >= Level::Warn ? stderr : stdout;
    std::fprintf(out, "[%8.3f][%s] %s\n", t, tags[int(level)], buffer);
    std::fflush(out);  // sin esto, con la salida redirigida a un pipe, el log llega a trozos
}
} // namespace hz::log

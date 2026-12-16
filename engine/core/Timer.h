#pragma once
#include <chrono>

namespace hz {
class Timer {
public:
    Timer() { reset(); }
    void reset() { m_start = Clock::now(); }
    double seconds() const { return std::chrono::duration<double>(Clock::now() - m_start).count(); }
    double millis() const { return seconds() * 1000.0; }

private:
    using Clock = std::chrono::steady_clock;
    Clock::time_point m_start;
};
} // namespace hz

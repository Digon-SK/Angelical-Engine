#include "JobSystem.h"
#include "Log.h"
#include <algorithm>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace hz {

static thread_local u32 t_threadIndex = 0;

JobSystem& JobSystem::get() {
    static JobSystem instance;
    return instance;
}

u32 JobSystem::threadIndex() { return t_threadIndex; }

void JobSystem::init(u32 workerCount) {
    if (m_running) return;
    u32 hw = std::max(1u, std::thread::hardware_concurrency());
    if (workerCount == 0) workerCount = hw > 1 ? hw - 1 : 1;
    workerCount = std::clamp(workerCount, 1u, 63u);
    m_running = true;
    m_workers.reserve(workerCount);
    for (u32 i = 0; i < workerCount; ++i) {
        m_workers.emplace_back([this, i] { workerLoop(i + 1); });
    }
    HZ_INFO("JobSystem: %u hilos trabajadores (%u hilos de hardware)", workerCount, hw);
}

void JobSystem::shutdown() {
    if (!m_running) return;
    {
        std::lock_guard lock(m_mutex);
        m_running = false;
    }
    m_cv.notify_all();
    for (auto& t : m_workers) t.join();
    m_workers.clear();
    m_queues[0].clear();
    m_queues[1].clear();
}

void JobSystem::submit(Job job, JobCounter* counter, JobPriority prio) {
    if (counter) counter->pending.fetch_add(1, std::memory_order_relaxed);
    if (!m_running) {  // sin hilos: ejecucion inmediata
        job();
        if (counter) counter->pending.fetch_sub(1, std::memory_order_release);
        return;
    }
    {
        std::lock_guard lock(m_mutex);
        m_queues[u32(prio)].push_back({std::move(job), counter});
        m_queued.fetch_add(1, std::memory_order_relaxed);
    }
    m_cv.notify_one();
}

bool JobSystem::tryRunOne(bool allowLow) {
    Entry e;
    {
        std::lock_guard lock(m_mutex);
        if (!m_queues[0].empty()) {
            e = std::move(m_queues[0].front());
            m_queues[0].pop_front();
        } else if (allowLow && !m_queues[1].empty()) {
            e = std::move(m_queues[1].front());
            m_queues[1].pop_front();
        } else {
            return false;
        }
        m_queued.fetch_sub(1, std::memory_order_relaxed);
    }
    e.job();
    if (e.counter) e.counter->pending.fetch_sub(1, std::memory_order_release);
    return true;
}

void JobSystem::workerLoop(u32 index) {
    t_threadIndex = index;
#if defined(_WIN32)
    wchar_t name[32];
    swprintf(name, 32, L"hz_worker_%u", index);
    SetThreadDescription(GetCurrentThread(), name);
#endif
    while (true) {
        if (tryRunOne(true)) continue;
        std::unique_lock lock(m_mutex);
        m_cv.wait(lock, [this] { return !m_running || m_queued.load(std::memory_order_relaxed) > 0; });
        if (!m_running && m_queued.load() == 0) return;
    }
}

void JobSystem::wait(JobCounter& counter) {
    u32 spins = 0;
    while (!counter.done()) {
        // Un trabajador que espera puede ejecutar cualquier cosa; el hilo principal solo alta
        // prioridad, para que la generacion de terreno nunca bloquee el frame.
        if (tryRunOne(t_threadIndex != 0)) {
            spins = 0;
            continue;
        }
        if (++spins < 64) std::this_thread::yield();
        else std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
}

void JobSystem::parallelFor(u32 count, u32 grain, const std::function<void(u32, u32)>& fn) {
    if (count == 0) return;
    grain = std::max(1u, grain);
    if (count <= grain || !m_running) {
        fn(0, count);
        return;
    }
    JobCounter counter;
    u32 first = 0;
    // El primer lote lo ejecuta el hilo actual
    u32 firstEnd = std::min(count, grain);
    for (u32 begin = firstEnd; begin < count; begin += grain) {
        u32 end = std::min(count, begin + grain);
        submit([&fn, begin, end] { fn(begin, end); }, &counter, JobPriority::High);
    }
    fn(first, firstEnd);
    wait(counter);
}

u32 JobSystem::pendingLowPriority() {
    std::lock_guard lock(m_mutex);
    return u32(m_queues[1].size());
}

} // namespace hz

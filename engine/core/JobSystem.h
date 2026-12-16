#pragma once
#include "Types.h"
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace hz {

// Contador de trabajos pendientes. wait() bloquea (ayudando) hasta que llegue a 0.
struct JobCounter {
    std::atomic<i32> pending{0};
    bool done() const { return pending.load(std::memory_order_acquire) == 0; }
};

enum class JobPriority : u8 {
    High = 0,  // fisica, culling, trabajo del frame actual
    Low = 1,   // streaming de terreno, generacion procedimental
};

// Sistema de trabajos multinucleo:
//  - N hilos trabajadores (por defecto nucleos-1, el hilo principal tambien ayuda)
//  - dos colas por prioridad; los trabajadores siempre vacian primero la de alta prioridad
//  - wait() no duerme: ejecuta trabajos de alta prioridad mientras espera (evita deadlocks y
//    aprovecha el hilo que espera)
class JobSystem : NonCopyable {
public:
    using Job = std::function<void()>;

    static JobSystem& get();

    void init(u32 workerCount = 0);
    void shutdown();

    void submit(Job job, JobCounter* counter = nullptr, JobPriority prio = JobPriority::High);

    // Divide [0,count) en lotes de 'grain' y los ejecuta en paralelo. Bloquea hasta terminar.
    void parallelFor(u32 count, u32 grain, const std::function<void(u32 begin, u32 end)>& fn);

    // Espera a que el contador llegue a 0 ejecutando trabajos de alta prioridad mientras tanto.
    void wait(JobCounter& counter);

    u32 workerCount() const { return u32(m_workers.size()); }
    u32 threadCount() const { return u32(m_workers.size()) + 1; }
    // Indice del hilo actual: 0 = hilo principal / externo, 1..N = trabajadores
    static u32 threadIndex();

    u32 pendingLowPriority();

private:
    struct Entry {
        Job job;
        JobCounter* counter;
    };
    bool tryRunOne(bool allowLow);
    void workerLoop(u32 index);

    std::vector<std::thread> m_workers;
    std::mutex m_mutex;
    std::condition_variable m_cv;
    std::deque<Entry> m_queues[2];
    std::atomic<bool> m_running{false};
    std::atomic<i32> m_queued{0};
};

} // namespace hz

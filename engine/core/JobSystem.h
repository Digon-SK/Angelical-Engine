#pragma once
#include "Types.h"
#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>

namespace enki {
class TaskScheduler;
}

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

// Sistema de trabajos multinucleo sobre enkiTS (https://github.com/dougbinks/enkiTS):
//  - N hilos trabajadores (por defecto nucleos-1, el hilo principal tambien ayuda)
//  - dos prioridades; los trabajadores siempre vacian primero la alta
//  - wait() no duerme: ejecuta trabajos mientras espera (evita deadlocks y aprovecha el hilo que
//    espera). El hilo principal solo ejecuta los de alta prioridad, para que la generacion de
//    terreno nunca bloquee el frame.
// Solo el hilo principal (el que llama a init) y los trabajadores pueden usar el sistema.
class JobSystem : NonCopyable {
public:
    using Job = std::function<void()>;

    static JobSystem& get();

    JobSystem();
    ~JobSystem();

    void init(u32 workerCount = 0);
    // Termina los trabajos que queden en las colas y para los hilos
    void shutdown();

    void submit(Job job, JobCounter* counter = nullptr, JobPriority prio = JobPriority::High);

    // Reparte [0,count) en tramos de al menos 'grain' y los ejecuta en paralelo. Bloquea hasta terminar.
    void parallelFor(u32 count, u32 grain, const std::function<void(u32 begin, u32 end)>& fn);

    // Espera a que el contador llegue a 0 ejecutando trabajos mientras tanto.
    void wait(JobCounter& counter);

    u32 workerCount() const { return m_workerCount; }
    u32 threadCount() const { return m_workerCount + 1; }
    // Indice del hilo actual: 0 = hilo principal / externo, 1..N = trabajadores
    static u32 threadIndex();

    u32 pendingLowPriority() const { return u32(std::max(0, m_pendingLow.load(std::memory_order_relaxed))); }

private:
    struct FnTask;
    bool running() const { return m_running.load(std::memory_order_acquire); }

    std::unique_ptr<enki::TaskScheduler> m_scheduler;
    std::atomic<bool> m_running{false};
    std::atomic<i32> m_pendingLow{0};
    u32 m_workerCount = 0;
};

} // namespace hz

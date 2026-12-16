#include "JobSystem.h"
#include "Log.h"
#include <TaskScheduler.h>
#include <algorithm>
#include <chrono>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace hz {

namespace {
enki::TaskPriority toEnki(JobPriority p) {
    return p == JobPriority::High ? enki::TASK_PRIORITY_HIGH : enki::TASK_PRIORITY_LOW;
}

void nameWorkerThread(uint32_t threadNum) {
#if defined(_WIN32)
    wchar_t name[32];
    swprintf(name, 32, L"hz_worker_%u", threadNum);
    SetThreadDescription(GetCurrentThread(), name);
#else
    (void)threadNum;
#endif
}
} // namespace

// Trabajo suelto de submit(): un ITaskSet de un elemento que se borra solo al terminar, con una
// accion de finalizacion (el patron de example/CompletionAction.cpp de enkiTS).
struct JobSystem::FnTask : enki::ITaskSet {
    struct Deleter : enki::ICompletable {
        enki::Dependency dependency;
        void OnDependenciesComplete(enki::TaskScheduler* scheduler, uint32_t threadNum) override {
            enki::ICompletable::OnDependenciesComplete(scheduler, threadNum);
            // enkiTS ya no toca la tarea: se puede borrar (y con ella este miembro)
            delete const_cast<enki::ICompletable*>(dependency.GetDependencyTask());
        }
    };

    Job job;
    JobCounter* counter;
    std::atomic<i32>* pendingLow;  // solo en los de baja prioridad
    Deleter deleter;

    FnTask(Job j, JobCounter* c, std::atomic<i32>* low) : job(std::move(j)), counter(c), pendingLow(low) {
        deleter.SetDependency(deleter.dependency, this);
    }

    void ExecuteRange(enki::TaskSetPartition, uint32_t) override {
        if (pendingLow) pendingLow->fetch_sub(1, std::memory_order_relaxed);
        {
            Job j = std::move(job);
            j();
        }  // las capturas se destruyen antes de avisar al que espera
        if (counter) counter->pending.fetch_sub(1, std::memory_order_release);
    }
};

JobSystem& JobSystem::get() {
    static JobSystem instance;
    return instance;
}

JobSystem::JobSystem() : m_scheduler(std::make_unique<enki::TaskScheduler>()) {}
JobSystem::~JobSystem() { shutdown(); }

u32 JobSystem::threadIndex() {
    const u32 n = get().m_scheduler->GetThreadNum();
    return n == enki::NO_THREAD_NUM ? 0u : n;
}

void JobSystem::init(u32 workerCount) {
    if (running()) return;
    const u32 hw = std::max(1u, enki::GetNumHardwareThreads());
    if (workerCount == 0) workerCount = hw > 1 ? hw - 1 : 1;
    workerCount = std::clamp(workerCount, 1u, 63u);
    enki::TaskSchedulerConfig config;
    config.numTaskThreadsToCreate = workerCount;
    config.profilerCallbacks.threadStart = &nameWorkerThread;
    m_scheduler->Initialize(config);
    m_workerCount = workerCount;
    m_running.store(true, std::memory_order_release);
    HZ_INFO("JobSystem (enkiTS): %u hilos trabajadores (%u hilos de hardware)", workerCount, hw);
}

void JobSystem::shutdown() {
    if (!running()) return;
    // lo que se encole a partir de aqui (desde un trabajo en curso) se ejecuta en el acto
    m_running.store(false, std::memory_order_release);
    m_scheduler->WaitforAllAndShutdown();
    m_workerCount = 0;
    m_pendingLow.store(0, std::memory_order_relaxed);
}

void JobSystem::submit(Job job, JobCounter* counter, JobPriority prio) {
    if (counter) counter->pending.fetch_add(1, std::memory_order_relaxed);
    if (!running()) {  // sin hilos: ejecucion inmediata
        job();
        if (counter) counter->pending.fetch_sub(1, std::memory_order_release);
        return;
    }
    const bool low = prio == JobPriority::Low;
    if (low) m_pendingLow.fetch_add(1, std::memory_order_relaxed);
    auto* task = new FnTask(std::move(job), counter, low ? &m_pendingLow : nullptr);
    task->m_Priority = toEnki(prio);
    m_scheduler->AddTaskSetToPipe(task);
}

void JobSystem::wait(JobCounter& counter) {
    // Un trabajador que espera puede ejecutar cualquier cosa; el hilo principal solo alta prioridad
    const enki::TaskPriority lowest = threadIndex() == 0 ? enki::TASK_PRIORITY_HIGH : enki::TASK_PRIORITY_LOW;
    u32 spins = 0;
    while (!counter.done()) {
        if (running()) m_scheduler->WaitforTask(nullptr, lowest);  // ejecuta lo que haya y vuelve
        if (counter.done()) break;
        if (++spins < 64) std::this_thread::yield();
        else std::this_thread::sleep_for(std::chrono::microseconds(50));
    }
}

void JobSystem::parallelFor(u32 count, u32 grain, const std::function<void(u32, u32)>& fn) {
    if (count == 0) return;
    grain = std::max(1u, grain);
    if (count <= grain || !running()) {
        fn(0, count);
        return;
    }
    enki::TaskSet task(count, [&fn](enki::TaskSetPartition range, uint32_t) { fn(range.start, range.end); });
    task.m_MinRange = grain;
    task.m_Priority = enki::TASK_PRIORITY_HIGH;
    m_scheduler->AddTaskSetToPipe(&task);
    m_scheduler->WaitforTask(&task, threadIndex() == 0 ? enki::TASK_PRIORITY_HIGH : enki::TASK_PRIORITY_LOW);
}

} // namespace hz

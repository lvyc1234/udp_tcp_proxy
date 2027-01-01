#ifndef __ASYNC_SET_HANDLE_H__
#define __ASYNC_SET_HANDLE_H__

#include <future>
#include <list>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "timer_uv.h"
#include "uv.h"

template <typename T> class AsyncSetHandle: public TimerUv
{
    using LoopTask = std::packaged_task<int(uv_loop_t*)>;

public:
    // Separate FIFO for synchronous operations. A libuv handle must be initialized,
    // used and closed on the same loop, even when async notifications coalesce.
    template <typename F> int RunOnLoop(F task)
    {
        std::unique_lock<std::mutex> lock(m_queue_mutex);
        if (m_stopping || !m_thread.joinable()) {
            return UV_ECANCELED;
        }
        if (std::this_thread::get_id() == m_thread.get_id()) {
            lock.unlock();
            return task(&m_uv_loop);
        }
        m_loop_tasks.emplace_back(std::move(task));
        auto result = m_loop_tasks.back().get_future();
        int err = uv_async_send(&m_uv_async);
        if (err) {
            m_loop_tasks.pop_back();
            return err;
        }
        lock.unlock();
        return result.get();
    }

    void AddUvAsyncTask(T* event)
    {
        std::lock_guard<std::mutex> lock(m_queue_mutex);
        if (m_stopping) {
            return;
        }
        // Coalesce identical notifications in submission order. In particular,
        // ADD, REMOVE, ADD must leave the handle enabled, not disabled.
        auto it = m_pending.find(event);
        if (it != m_pending.end()) {
            m_events.splice(m_events.end(), m_events, it->second);
            return;
        }
        m_pending.emplace(event, m_events.insert(m_events.end(), event));
        if (m_thread.joinable()) {
            uv_async_send(&m_uv_async);
        }
    }

    void RemoveUvAsyncTask(T* events, int32_t count)
    {
        std::lock_guard<std::mutex> lock(m_queue_mutex);
        for (int32_t i = 0; i < count; ++i) {
            auto it = m_pending.find(&events[i]);
            if (it != m_pending.end()) {
                m_events.erase(it->second);
                m_pending.erase(it);
            }
        }
    }

protected:
    // Pop one at a time: a close callback can cancel the remaining notifications
    // for this worker before the next pointer is accessed.
    T* NextUvAsyncTask()
    {
        std::lock_guard<std::mutex> lock(m_queue_mutex);
        if (!m_remaining || m_events.empty()) {
            return nullptr;
        }
        --m_remaining;
        T* event = m_events.front();
        m_pending.erase(event);
        m_events.pop_front();
        return event;
    }

    void WakeLoop()
    {
        std::lock_guard<std::mutex> lock(m_queue_mutex);
        if (!m_stopping && m_thread.joinable()) {
            uv_async_send(&m_uv_async);
        }
    }

    int StartLoop(void* owner)
    {
        std::lock_guard<std::mutex> lock(m_queue_mutex);
        if (m_stopping) {
            return UV_ECANCELED;
        }
        if (m_thread.joinable()) {
            return 0;
        }
        int err = uv_loop_init(&m_uv_loop);
        if (err) {
            return err;
        }
        m_uv_loop.data = owner;
        err = uv_async_init(&m_uv_loop, &m_uv_async, StaticOnAsync);
        if (err) {
            uv_loop_close(&m_uv_loop);
            return err;
        }
        m_uv_async.data = this;
        try {
            m_thread = std::thread([this]() {
                uv_run(&m_uv_loop, UV_RUN_DEFAULT);
                int status = uv_loop_close(&m_uv_loop);
                if (status) {
                    LOG_ERROR("uv_loop_close failed: " << uv_strerror(status));
                }
            });
        } catch (const std::system_error&) {
            uv_close(reinterpret_cast<uv_handle_t*>(&m_uv_async), nullptr);
            uv_run(&m_uv_loop, UV_RUN_DEFAULT);
            uv_loop_close(&m_uv_loop);
            return UV_EAGAIN;
        }
        if (!m_events.empty()) {
            uv_async_send(&m_uv_async);
        }
        return 0;
    }

    void StopLoop()
    {
        {
            std::lock_guard<std::mutex> lock(m_queue_mutex);
            if (m_stopping || !m_thread.joinable()) {
                return;
            }
            m_stopping = true;
            uv_async_send(&m_uv_async);
        }
        m_thread.join();
    }

private:
    static void StaticOnAsync(uv_async_t* handle)
    {
        auto* self = static_cast<AsyncSetHandle*>(handle->data);
        std::list<LoopTask> tasks;
        bool stopping;
        {
            std::lock_guard<std::mutex> lock(self->m_queue_mutex);
            tasks.swap(self->m_loop_tasks);
            stopping = self->m_stopping;
            // Bound each batch so a busy queue does not starve socket callbacks.
            // Shutdown rejects new work and drains everything already accepted.
            constexpr size_t max_batch = 128;
            self->m_remaining = self->m_events.size();
            if (!stopping && self->m_remaining > max_batch) {
                self->m_remaining = max_batch;
                uv_async_send(handle);
            }
        }
        self->OnAsync(handle);
        for (auto& task: tasks) {
            task(handle->loop);
        }
        if (stopping) {
            self->StopTimerUv(handle->loop);
            uv_close(reinterpret_cast<uv_handle_t*>(handle), nullptr);
            // Residual handles in legacy transports must not prevent join().
            uv_walk(handle->loop, [](uv_handle_t* h, void*) {
                if (!uv_is_closing(h)) {
                    LOG_WARN("Closing outstanding loop handle, type=" << h->type);
                    uv_close(h, nullptr);
                }
            }, nullptr);
        }
    }

    virtual void OnAsync(uv_async_t* handle) = 0;

    bool                 m_stopping = false;
    std::mutex           m_queue_mutex;
    std::list<LoopTask>  m_loop_tasks;
    size_t               m_remaining = 0;
    std::list<T*>        m_events;
    std::unordered_map<T*, typename std::list<T*>::iterator> m_pending;
    uv_async_t           m_uv_async{};

protected:
    uv_loop_t   m_uv_loop{};
    std::thread m_thread;
};

#endif // __ASYNC_SET_HANDLE_H__
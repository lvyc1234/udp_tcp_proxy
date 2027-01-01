#ifndef __ASYNC_SET_HANDLE_H__
#define __ASYNC_SET_HANDLE_H__

#include <future>
#include <list>
#include <mutex>
#include <thread>
#include <unordered_set>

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
        std::unique_lock<std::mutex> lock(m_uv_async_event_set_mutex);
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
        std::lock_guard<std::mutex> lock(m_uv_async_event_set_mutex);
        if (m_stopping) {
            return;
        }
        m_uv_async_event_set.insert(event);
        if (m_thread.joinable()) {
            uv_async_send(&m_uv_async);
        }
    }

    void RemoveUvAsyncTask(T* events, int32_t count)
    {
        std::lock_guard<std::mutex> lock(m_wait_remove_uv_async_event_set_mutex);
        for (int32_t i = 0; i < count; i++) {
            m_wait_remove_uv_async_event_set.insert(&events[i]);
        }
    }

    void SwapValidUvAsyncTask(std::unordered_set<T*>& src_set)
    {
        std::lock_guard<std::mutex> lockwait(m_wait_remove_uv_async_event_set_mutex);
        std::lock_guard<std::mutex> lock(m_uv_async_event_set_mutex);
        for (auto it = m_wait_remove_uv_async_event_set.begin(); it != m_wait_remove_uv_async_event_set.end(); it++) {
            T* event = *it;
            m_uv_async_event_set.erase(event);
        }
        m_wait_remove_uv_async_event_set.clear();
        src_set.swap(m_uv_async_event_set);
        poco_assert(m_uv_async_event_set.empty());
    }

protected:
    int StartLoop(void* owner, int first_ms, int period_ms)
    {
        std::lock_guard<std::mutex> lock(m_uv_async_event_set_mutex);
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
            m_thread = std::thread([this, first_ms, period_ms]() {
                StartTimerUv(&m_uv_loop, first_ms, period_ms);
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
        if (!m_uv_async_event_set.empty()) {
            uv_async_send(&m_uv_async);
        }
        return 0;
    }

    void StopLoop()
    {
        {
            std::lock_guard<std::mutex> lock(m_uv_async_event_set_mutex);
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
            std::lock_guard<std::mutex> lock(self->m_uv_async_event_set_mutex);
            tasks.swap(self->m_loop_tasks);
            stopping = self->m_stopping;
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

    bool                m_stopping = false;
    std::list<LoopTask> m_loop_tasks;

protected:
    uv_loop_t              m_uv_loop{};
    uv_async_t             m_uv_async{};
    std::thread            m_thread;
    std::unordered_set<T*> m_wait_remove_uv_async_event_set;
    std::mutex             m_wait_remove_uv_async_event_set_mutex;
    std::unordered_set<T*> m_uv_async_event_set;
    std::mutex             m_uv_async_event_set_mutex;
};

#endif // __ASYNC_SET_HANDLE_H__
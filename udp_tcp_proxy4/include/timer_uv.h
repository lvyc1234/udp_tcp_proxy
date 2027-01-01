#ifndef __I_TIMER_H__
#define __I_TIMER_H__

#include <chrono>
#include <new>

#include "logger.h"
#include "uv.h"

class TimerUv
{
public:
    TimerUv() = default;
    virtual ~TimerUv() = default;

    virtual void StartTimerUv(uv_loop_t* loop, int32_t start_interval = 5, int32_t periodic_interval = 5)
    {
        if (!loop || start_interval < 0 || periodic_interval < 0 || m_uv_timer) {
            LOG_ERROR("Cannot start timer: invalid parameters or already running");
            return;
        }
        auto* timer = new (std::nothrow) uv_timer_t{};
        if (!timer) {
            LOG_ERROR("Failed to allocate timer");
            return;
        }
        int err = uv_timer_init(loop, timer);
        if (err) {
            delete timer;
            LOG_ERROR("uv_timer_init failed: " << uv_strerror(err));
            return;
        }
        timer->data = this;
        err = uv_timer_start(timer, StaticOnTime, start_interval, periodic_interval);
        if (err) {
            uv_close(reinterpret_cast<uv_handle_t*>(timer), ReleaseTimer);
            LOG_ERROR("uv_timer_start failed: " << uv_strerror(err));
            return;
        }
        m_uv_timer               = timer;
        m_uv_loop_timer_uv       = loop;
        m_timer_running          = true;
        m_timer_periodc_interval = periodic_interval;
        m_timer_start_interval   = start_interval;
    }

    virtual void StopTimerUv(uv_loop_t* loop)
    {
        if (!m_uv_timer) {
            return;
        }
        if (loop != m_uv_loop_timer_uv) {
            LOG_ERROR("Cannot stop timer from a different loop");
            return;
        }
        // uv_close stops timers and keeps their storage alive until the close callback.
        m_uv_timer->data = nullptr;
        uv_close(reinterpret_cast<uv_handle_t*>(m_uv_timer), ReleaseTimer);
        m_uv_timer         = nullptr;
        m_uv_loop_timer_uv = nullptr;
        m_timer_running    = false;
    }

    int32_t GetPeriodicInterval() const { return m_timer_periodc_interval; }

    static int64_t GetCurrentMs()
    {
        return static_cast<int64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch())
                .count());
    }
    static void StaticOnTime(uv_timer_t* handle)
    {
        if (handle == nullptr || handle->data == nullptr) {
            return;
        }
        // libuv already enforces the interval. A second elapsed-time check
        // drops callbacks that land exactly on the requested millisecond.
        auto* self = static_cast<TimerUv*>(handle->data);
        self->m_last_uv_on_time = GetCurrentMs();
        self->OnTime(handle, self->m_last_uv_on_time);
    }

    virtual void OnTime(uv_timer_t* handle, int64_t now_time) = 0;

    uv_loop_t*  m_uv_loop_timer_uv       = nullptr;
    uv_timer_t* m_uv_timer               = nullptr;
    bool        m_timer_running          = false;
    int32_t     m_timer_periodc_interval = 1000;
    int32_t     m_timer_start_interval   = 10;

    int64_t m_last_uv_on_time = 0;

private:
    static void ReleaseTimer(uv_handle_t* handle) { delete reinterpret_cast<uv_timer_t*>(handle); }
};

#endif // __I_TIMER_H__
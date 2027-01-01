#ifndef __I_TIMER_H__
#define __I_TIMER_H__

#include "logger.h"
#include "uv.h"

class TimerUv
{
public:
    TimerUv() = default;
    virtual ~TimerUv()
    {
        LOG_LYC_INFO("~TimerUv() "
                     << ", m_uv_timer:" << m_uv_timer << ", this:" << this);
    }
    virtual void StartTimerUv(uv_loop_t* loop, int32_t start_interval = 5, int32_t periodic_interval = 5)
    {
        if (start_interval < 0 || periodic_interval < 0) {
            LOG_ERROR("TimerUv::StartTimerUv fail, start_interval:" << start_interval << ", periodic_interval:"
                                                                    << periodic_interval << ", this:" << this);
            return;
        }
        if (m_timer_running) {
            LOG_ERROR("TimerUv::StartTimerUv fail, m_timer_running:" << m_timer_running << ", this:" << this);
            return;
        }
        m_uv_timer = new uv_timer_t();
        LOG_LYC_INFO("TimerUv::StartTimerUv "
                     << ", m_uv_timer:" << m_uv_timer << ", this:" << this << ", m_timer_running:" << m_timer_running
                     << ", loop:" << loop);
        m_uv_loop_timer_uv = loop;
        uv_timer_init(loop, m_uv_timer);
        m_uv_timer->data         = this;
        m_timer_running          = true;
        m_timer_periodc_interval = periodic_interval;
        m_timer_start_interval   = start_interval;
        uv_timer_start(m_uv_timer, StaticOnTime, start_interval, periodic_interval);
    };
    virtual void StopTimerUv(uv_loop_t* loop)
    {
        LOG_LYC_INFO("TimerUv::StopTimerUv() "
                     << ", m_uv_timer:" << m_uv_timer << ", m_timer_running:" << m_timer_running << ", loop:" << loop
                     << ", this:" << this);
        if (!m_timer_running) {
            return;
        }
        m_timer_running = false;
        uv_timer_stop(m_uv_timer);
        LOG_LYC_INFO("lyc_debug ERROR TimerUv::StopTimerUv "
                     << ", m_uv_timer:" << m_uv_timer << ", loop:" << loop << ", this:" << this);
        uv_close((uv_handle_t*)m_uv_timer, [](uv_handle_t* handle) { delete ((uv_timer_t*)handle); });
        m_uv_timer         = nullptr;
        m_uv_loop_timer_uv = nullptr;
    };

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
        TimerUv* self     = static_cast<TimerUv*>(handle->data);
        int64_t  now_time = GetCurrentMs();
        if (self->m_last_uv_on_time + self->m_timer_periodc_interval >= now_time) {
            return;
        }
        self->m_last_uv_on_time = now_time;
        self->OnTime(handle, now_time);
    };

    virtual void OnTime(uv_timer_t* handle, int64_t now_time) = 0;

    uv_loop_t*  m_uv_loop_timer_uv       = nullptr;
    uv_timer_t* m_uv_timer               = nullptr;
    bool        m_timer_running          = false;
    int32_t     m_timer_periodc_interval = 1000;
    int32_t     m_timer_start_interval   = 10;

    int64_t m_last_uv_on_time = 0;
};

#endif // __I_TIMER_H__
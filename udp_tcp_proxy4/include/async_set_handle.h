#ifndef __ASYNC_SET_HANDLE_H__
#define __ASYNC_SET_HANDLE_H__

#include <list>
#include <mutex>
#include <unordered_set>

#include "logger.h"
#include "uv.h"

template <typename T> class AsyncSetHandle
{
public:
    AsyncSetHandle(){};
    ~AsyncSetHandle() { poco_assert(m_uv_async == nullptr); };

    void AddUvAsyncTask(T* event)
    {
        {
            std::lock_guard<std::mutex> lock(m_uv_async_event_set_mutex);
            m_uv_async_event_set.insert(event);
        }
        if (m_uv_async) {
            uv_async_send(m_uv_async);
        }
    }
    uv_async_t*             GetUvAsync() { return m_uv_async; }
    std::unordered_set<T*>& GetUvAsyncEventQueue() { return m_uv_async_event_set; }
    std::mutex&             GetUvAsyncEventQueueMutex() { return m_uv_async_event_set_mutex; }
    static void             StaticOnAsync(uv_async_t* handle)
    {
        if (handle == nullptr || handle->data == nullptr) {
            return;
        }
        // 将data转换为AsyncSetHandle对象指针，转发到非静态虚函数
        AsyncSetHandle* self = static_cast<AsyncSetHandle*>(handle->data);
        self->OnAsync(handle); // 调用非静态虚函数
    }

    void InitUvAsyncEvent(uv_loop_t* loop)
    {
        m_uv_async       = new uv_async_t();
        m_uv_async->data = this;
        LOG_LYC_INFO("lyc_debug ERROR AsyncSetHandle::InitUvAsyncEvent "
                     << ", m_uv_async:" << m_uv_async << ", loop:" << loop << ", this:" << this);
        uv_async_init(loop, m_uv_async, StaticOnAsync);
        {
            std::lock_guard<std::mutex> lock(m_uv_async_event_set_mutex);
            if (!m_uv_async_event_set.empty()) {
                uv_async_send(m_uv_async);
            }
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
        if (!m_wait_remove_uv_async_event_set.empty()) {
            auto a = 0;
        }
        for (auto it = m_wait_remove_uv_async_event_set.begin(); it != m_wait_remove_uv_async_event_set.end(); it++) {
            T* event = *it;
            m_uv_async_event_set.erase(event);
        }
        m_wait_remove_uv_async_event_set.clear();
        src_set.swap(m_uv_async_event_set);
        poco_assert(m_uv_async_event_set.empty());
    }

    void CloseUvAsync(uv_close_cb close_cb)
    {
        m_commit_close_uv_async = true;
        LOG_LYC_INFO("lyc_debug ERROR AsyncSetHandle::CloseUvAsync "
                     << ", m_uv_async:" << m_uv_async << ", loop:" << m_uv_async->loop << ", this:" << this);
        uv_close((uv_handle_t*)m_uv_async, close_cb);
        m_uv_async = nullptr;
    }

    static void ReleaseUvAsync(uv_handle_t* handle)
    {
        uv_async_t* async_handle = (uv_async_t*)handle;
        delete async_handle;
        async_handle = nullptr;
    }

private:
    virtual void OnAsync(uv_async_t* handle) = 0;

protected:
    uv_async_t*            m_uv_async = nullptr;
    std::unordered_set<T*> m_wait_remove_uv_async_event_set;
    std::mutex             m_wait_remove_uv_async_event_set_mutex;
    std::unordered_set<T*> m_uv_async_event_set;
    std::mutex             m_uv_async_event_set_mutex;
    bool                   m_commit_close_uv_async = false;
};

#endif // __ASYNC_SET_HANDLE_H__
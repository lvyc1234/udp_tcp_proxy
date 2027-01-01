#ifndef __WORKER_H__
#define __WORKER_H__

#include <cstdint>

#include "Poco/Timer.h"
#include <Poco/Net/Socket.h>

#include "async_set_handle.h"
#include "logger.h"
#include "message_pool.h"
#include "uv.h"
#include "worker_manager.h"

#define KB (1024)
#define MB (1024 * KB)
#define GB (1024 * MB)

class ProxyNode;
class SessionInfo;
class WorkerManager;
class Worker;

typedef void (*data_func)(void* task_data);
struct WorkerTaskEventInfo
{
    int32_t   type      = 0;
    Worker*   worker    = nullptr;
    data_func task_func = nullptr;
    void*     task_data = nullptr;
};

class Worker: public TimerUv
{
public:
    enum LifeCycle
    {
        CREATED,
        INIT,
        LINKED,
        WAIT_ACTIVE_CLOSE,
        WAIT_PASSIVE_CLOSE,
        NOW_CLOSE,
        CLOSED,
        RELEASED,
        NO_WORKER,
    };
    Worker(uv_handle_t* uv_handle);
    virtual ~Worker();
    virtual int32_t Init(WorkerManager* worker_manager, SessionInfo* session_info);
    virtual int32_t Release() { return 0; };

    virtual int32_t InitReadMsgPool(int32_t read_queue_size = -1, int32_t read_msg_size = -1);
    virtual int32_t InitWriteMsgPool(int32_t read_queue_size = -1, int32_t read_msg_size = -1);
    void            ReleaseReadMsgPool();
    void            ReleaseWriteMsgPool();

    // --- 设置输入函数 ---
    // 前worker节点将数据输入到本worker
    virtual int32_t InputDataFromFront(const uint8_t* buffer, int32_t len) = 0;
    // 后worker节点将数据输入到本worker
    virtual int32_t InputDataFromBack(const uint8_t* buffer, int32_t len) = 0;

    virtual int32_t GetMaxInputDataFromFront() { return 0; }
    virtual int32_t GetMaxInputDataFromBack() { return 0; }

    // --- 输出数据 ---
    // 处理完后输出给前worker节点
    virtual int32_t OutputDataToFront(const uint8_t* buf, int32_t len)
    {
        if (m_front) {
            return m_front->InputDataFromBack(buf, len);
        }
        return -1;
    }
    // 处理完后输出给后worker节点
    virtual int32_t OutputDataToBack(const uint8_t* buf, int32_t len)
    {
        if (m_back) {

            return m_back->InputDataFromFront(buf, len);
        }
        return -1;
    }

    virtual void    CloseForActive(uv_loop_t* loop)  = 0;
    virtual void    CloseForPassive(uv_loop_t* loop) = 0;
    virtual int64_t CloseNow(uv_loop_t* loop)        = 0;

    virtual int32_t BackWillClose(Worker* worker, int8_t close_type) { return 0; };
    virtual int32_t FrontWillClose(Worker* worker, int8_t close_type) { return 0; };

    Worker* GetFront() { return m_front; }
    Worker* GetBack() { return m_back; }
    void    SetFront(Worker* worker) { m_front = worker; }
    void    SetBack(Worker* worker) { m_back = worker; }

    virtual bool CanWrite(Worker* worker);

    virtual int32_t SetCanWrite(Worker* worker, bool can_write);
    virtual void    FrontCanWriteCallback(bool can_write){};
    virtual void    BackCanWriteCallback(bool can_write){};

    virtual const std::string& GetName() const { return m_name; }

    LifeCycle GetLifeCycle() const { return m_life_cycle; };
    // void      SetLifeCycle(LifeCycle life_cycle) { m_life_cycle = life_cycle; };

    int64_t GetOutputToFrontPackage();
    int64_t GetOutputToFrontBytes();
    int64_t GetOutputToBackPackage();
    int64_t GetOutputToBackBytes();
    int64_t GetRecvFromFrontPackage();
    int64_t GetRecvFromFrontBytes();
    int64_t GetRecvFromBackPackage();
    int64_t GetRecvFromBackBytes();

    void AddOutputToFrontCount(int64_t bytes);
    void AddOutputToBackCount(int64_t bytes);
    void AddRecvFromFrontCount(int64_t bytes);
    void AddRecvFromBackCount(int64_t bytes);

    bool GetIsFormalWorker() const { return m_is_formal_worker; }
    void SetIsFormalWorker(ProxyNode* proxy_node);

    bool GetReportClose() const { return m_report_close; }
    void SetReportClose() { m_report_close = true; }

    static int32_t Link(Worker* front, Worker* back);
    void           Clearlink()
    {
        m_back  = nullptr;
        m_front = nullptr;
    }

    SessionInfo* GetSessionInfo() { return m_session_info; }
    ProxyNode*   GetProxyNode() { return m_proxy_node; }

    virtual void InitReadTask(int32_t type);
    virtual void InitWriteTask(int32_t type);
    virtual void OnTaskRead()
    {
        poco_assert(false);
        return;
    };
    virtual void OnTaskWrite()
    {
        poco_assert(false);
        return;
    };
    virtual void AddReadTask();
    virtual void AddWriteTask();

    virtual int32_t OnRead(MsgInfo* msg_info)  = 0;
    virtual int32_t OnWrite(MsgInfo* msg_info) = 0;
    virtual int32_t OnUvHandleClose(uv_handle_t* handle)
    {
        poco_assert(false);
        return 0;
    };
    virtual int32_t OnPollEvent(MsgInfo* msg_info)
    {
        poco_assert(false);
        return 0;
    };

    virtual void UvHandleInitFinishFromBack(Worker* back_worker, Worker* init_finish_worker);
    virtual void UvHandleInitFinishFromFront(Worker* front_worker, Worker* worker);

    static void OnTaskReadEvent(void* task_data)
    {
        Worker* worker = (Worker*)task_data;
        worker->OnTaskRead();
    };
    static void OnTaskWriteEvent(void* task_data)
    {
        Worker* worker = (Worker*)task_data;
        worker->OnTaskWrite();
    };
    void         InitUvHandleByFd(uv_os_sock_t new_handle_fd);
    void         InitUvHandleByAddr(const Poco::Net::SocketAddress& addr);
    void         NotifyClose(int8_t close_type);
    void         UpdateTimer(bool add_timer);
    virtual void UpdateReadEvent(bool add_read);
    virtual void UpdateWriteEvent(bool add_write);

    virtual int32_t OnNotifyCloseEvent(uv_loop_t* loop, int8_t _close_type);
    virtual void    OnUpdateReadEvent(uv_loop_t* loop, bool add_read)
    {
        poco_assert(false);
        return;
    };
    virtual void OnUpdateWriteEvent(uv_loop_t* loop, bool add_write)
    {
        poco_assert(false);
        return;
    };
    virtual void OnUpdateTimerEvent(uv_loop_t* loop, bool add_timer);
    virtual void OnInitUvHandleByFdEvent(uv_loop_t* loop, uv_os_sock_t fd)
    {
        poco_assert(false);
        return;
    };
    virtual void OnInitUvHandleByAddrEvent(uv_loop_t* loop, const Poco::Net::SocketAddress& addr)
    {
        poco_assert(false);
        return;
    };

    int32_t                   GetThreadIndex() const { return m_thread_index; };
    WorkerManager*            GetWorkerManager() const { return m_worker_manager; };
    Poco::Net::SocketAddress* GetAddr() const { return m_addr; };
    Poco::Net::SocketAddress* GetPeerAddr() const { return m_peer_addr; };

    uv_handle_t*             GetUvHandle() const { return m_uv_handle; };
    template <typename T> T* GetUvHandleAs() const { return reinterpret_cast<T*>(m_uv_handle); };

    virtual void OnTaskEvent(WorkerTaskEventInfo* task_event_info);

    static void UvTcpAllocReadBuffer(uv_handle_t* handle, size_t suggested_size, uv_buf_t* buf);
    static void UvUdpAllocReadBuffer(uv_handle_t* handle, size_t suggested_size, uv_buf_t* buf);
    static void PollEventCb(uv_poll_t* handle, int status, int events);
    static void TcpConnectionEventCb(uv_stream_t* server, int status);
    static void TcpReadEventCb(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf);
    static void UdpReadEventCb(uv_udp_t* handle, ssize_t nread, const uv_buf_t* buf, const struct sockaddr* addr,
                               unsigned flags);
    static void TcpWriteFinishEventCb(uv_write_t* req, int status);
    static void UdpWriteFinishEventCb(uv_udp_send_t* req, int status);
    static void UvHandleCloseEventCb(uv_handle_t* handle);

protected:
    void         SetName(const std::string& name) { m_name = name; }
    void         AddUvAsyncEvent(WorkerManager::EventType type);
    virtual void StartTime();
    virtual void OnTime(uv_timer_t* handle, int64_t now_time) override;
    void         RemoveUvAsyncTask();
    void         RemoveWorkerUvAsyncTask();

private:
    Worker(const Worker&)                 = delete;
    Worker&      operator=(const Worker&) = delete;
    virtual void ToCloseUv(){};

protected:
    std::string               m_name           = "Worker";
    LifeCycle                 m_life_cycle     = LifeCycle::CREATED;
    uv_handle_t*              m_uv_handle      = nullptr;
    ProxyNode*                m_proxy_node     = nullptr;
    SessionInfo*              m_session_info   = nullptr;
    WorkerManager*            m_worker_manager = nullptr;
    uint32_t                  m_thread_index   = 0;
    Poco::Net::SocketAddress* m_addr           = nullptr;
    Poco::Net::SocketAddress* m_peer_addr      = nullptr;

    MessagePool*         m_read_msg_pool                     = nullptr;
    MessagePool*         m_write_msg_pool                    = nullptr;
    int64_t              m_default_read_msg_pool_queue_size  = 50;
    int64_t              m_default_write_msg_pool_queue_size = 50;
    int64_t              m_default_read_buffer_size          = KB * 100;
    int64_t              m_default_write_buffer_size         = KB * 100;
    std::deque<MsgInfo*> m_wait_send_msg;
    std::mutex           m_wait_send_msg_mutex;
    int64_t              m_wait_send_byte     = 0;
    int64_t              m_wait_send_byte_max = MB * 2;
    std::deque<MsgInfo*> m_wait_output_front_msg;
    std::mutex           m_wait_output_front_msg_mutex;
    int64_t              m_wait_output_front_byte     = 0;
    int64_t              m_wait_output_front_byte_max = MB * 2;
    int64_t              m_last_read_time             = 0;
    std::mutex           m_last_read_time_mutex;
    int64_t              m_last_write_time = 0;
    std::mutex           m_last_write_time_mutex;
    UvAsyncEventInfo
        m_worker_manager_async_event_info[WorkerManager::EventType::EVENT_TYPE_COUNT]; // worker_manager级的事件
    WorkerManagerTaskEventInfo
        m_worker_manager_task_event_info[WorkerManager::EventType::EVENT_TYPE_COUNT]; // worker_manager类型的事件
    UvAsyncEventInfo    m_worker_async_event_info[2];                                 // worker级的事件
    WorkerTaskEventInfo m_read_task;                                                  // worker类型的读事件
    WorkerTaskEventInfo m_write_task;                                                 // worker类型的写事件
    int8_t              m_wait_close_type         = 0;
    int64_t             m_wait_close_session_byte = 0;
    int64_t             m_last_print_time         = 0;
    bool                m_read_can_working        = true;
    bool                m_write_can_working       = true;
    bool                m_report_close            = false;
    bool                m_commit_close_uv         = false;

public:
    int64_t m_refuse_front_read_count       = 0;
    int64_t m_refuse_front_write_count      = 0;
    int64_t m_refuse_back_read_count        = 0;
    int64_t m_refuse_back_write_count       = 0;
    int64_t m_lyc_tmep_max_input_from_front = 0;
    int64_t m_lyc_tmep_max_input_from_back  = 0;
    int64_t m_lyc_tmep_max_alloc            = 0;

private:
    // A、B主机相连的worker记为首部(内部)
    Worker* m_front = nullptr; // 首(靠近网络)
    // 与本地应用交互的worker记为尾部(外部)
    Worker* m_back             = nullptr; // 尾(靠近应用)
    bool    m_is_formal_worker = false;

    bool m_front_can_read  = false;
    bool m_front_can_write = false;
    bool m_back_can_read   = false;
    bool m_back_can_write  = false;

    int64_t    m_output_to_front_package = 0; // 向内部输出包数量
    int64_t    m_output_to_back_package  = 0; // 向外部输出包数量
    int64_t    m_recv_from_front_package = 0; // 从内部接收包数量
    int64_t    m_recv_from_back_package  = 0; // 从外部接收包数量
    int64_t    m_output_to_front_bytes   = 0; // 向内部输出字节数
    int64_t    m_output_to_back_bytes    = 0; // 向外部输出字节数
    int64_t    m_recv_from_front_bytes   = 0; // 从内部接收字节数
    int64_t    m_recv_from_back_bytes    = 0; // 从外部接收字节数
    std::mutex m_output_to_front_mutex;
    std::mutex m_output_to_back_mutex;
    std::mutex m_recv_from_front_mutex;
    std::mutex m_recv_from_back_mutex;
    int64_t    m_last_output_to_front_package = 0; // 上一次统计向内部输出包数量
    int64_t    m_last_output_to_back_package  = 0; // 上一次统计向外部输出包数量
    int64_t    m_last_recv_from_front_package = 0; // 上一次统计从内部接收包数量
    int64_t    m_last_recv_from_back_package  = 0; // 上一次统计从外部接收包数量
    int64_t    m_last_output_to_front_bytes   = 0; // 上一次统计向内部输出字节数
    int64_t    m_last_output_to_back_bytes    = 0; // 上一次统计向外部输出字节数
    int64_t    m_last_recv_from_front_bytes   = 0; // 上一次统计从内部接收字节数
    int64_t    m_last_recv_from_back_bytes    = 0; // 上一次统计从外部接收字节数
};

#endif // __WORKER_H__
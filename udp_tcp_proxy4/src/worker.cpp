#include "worker.h"
#include "socket_util.h"
#include "Poco/Bugcheck.h"
#include "session_info.h"

Worker::Worker(uv_handle_t* uv_handle) : m_uv_handle(uv_handle)
{
    if (m_uv_handle != nullptr) {
        uv_handle->data = this;
        poco_assert(!m_is_formal_worker);
    }
    for (int32_t i = 0; i < sizeof(m_worker_manager_task_event_info) / sizeof(m_worker_manager_task_event_info[0]);
         i++) {
        m_worker_manager_task_event_info[i].type   = (WorkerManager::EventType)i;
        m_worker_manager_task_event_info[i].worker = this;

        m_worker_manager_async_event_info[i].type                           = UvAsyncEventInfo::WORKER_MANAGER;
        m_worker_manager_async_event_info[i].worker_manager_task_event_info = &m_worker_manager_task_event_info[i];
        LOG_INFO(GetName() << " init m_worker_manager_task_event_info "
                               << ",[" << std::to_string(i) << "]:" << &m_worker_manager_task_event_info[i]
                               << " init m_worker_manager_async_event_info "
                               << ",[" << std::to_string(i) << "]:" << &m_worker_manager_async_event_info[i]
                               << ", this:" << this);
    }
    m_worker_async_event_info[0].type                   = UvAsyncEventInfo::WORKER;
    m_worker_async_event_info[0].worker_task_event_info = &m_read_task;
    m_worker_async_event_info[1].type                   = UvAsyncEventInfo::WORKER;
    m_worker_async_event_info[1].worker_task_event_info = &m_write_task;
    LOG_INFO(GetName() << " init m_read_task:" << &m_read_task << " init m_worker_async_event_info[0]:"
                           << &m_worker_async_event_info[0] << ", this:" << this);
    LOG_INFO(GetName() << " init m_write_task:" << &m_write_task << " init m_worker_async_event_info[0]:"
                           << &m_worker_async_event_info[1] << ", this:" << this);
}

Worker::~Worker()
{
    LOG_INFO(GetName() << "::~Worker "
                           << ", m_output_to_front_package:" << m_output_to_front_package
                           << ", m_output_to_back_package:" << m_output_to_back_package
                           << ", m_recv_from_front_package:" << m_recv_from_front_package
                           << ", m_recv_from_back_package:" << m_recv_from_back_package << ", m_output_to_front_bytes:"
                           << m_output_to_front_bytes << ", m_output_to_back_bytes:" << m_output_to_back_bytes
                           << ", m_recv_from_front_bytes:" << m_recv_from_front_bytes
                           << ", m_recv_from_back_bytes:" << m_recv_from_back_bytes << ", this:" << this);

    {
        std::lock_guard<std::mutex> lock(m_wait_output_front_msg_mutex);
        for (auto it = m_wait_output_front_msg.begin(); it != m_wait_output_front_msg.end(); it++) {
            MsgInfo* msg_info = *it;
            delete[] msg_info->buffer;
            delete msg_info;
        }
        m_wait_output_front_msg.clear();
    }
    {
        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
        MsgInfo*                    msg_info = nullptr;
        while (!m_wait_send_msg.empty()) {
            msg_info = m_wait_send_msg.front();
            m_wait_send_msg.pop_front();
            delete[] msg_info->buffer;
            delete msg_info;
        }
        msg_info = nullptr;
    }
    if (m_read_msg_pool) {
        delete m_read_msg_pool;
        m_read_msg_pool = nullptr;
    }
    if (m_write_msg_pool) {
        delete m_write_msg_pool;
        m_write_msg_pool = nullptr;
    }
    if (m_peer_addr) {
        delete m_peer_addr;
        m_peer_addr = nullptr;
    }
    if (m_addr) {
        delete m_addr;
        m_addr = nullptr;
    }
    // A cancelled init task still owns its socket or address.
    auto* fd = static_cast<uv_os_sock_t*>(m_worker_manager_task_event_info[WorkerManager::INIT_UV_HANDLE_BY_FD].data);
    if (fd) {
        int32_t error = 0;
        PocoSocketTransfer::CloseClientFd(*fd, error);
        delete fd;
    }
    delete static_cast<Poco::Net::SocketAddress*>(
        m_worker_manager_task_event_info[WorkerManager::INIT_UV_HANDLE_BY_ADDR].data);
}

int32_t Worker::Init(WorkerManager* worker_manager, SessionInfo* session_info)
{
    int32_t err = 0;
    if (!worker_manager) {
        return UV_EINVAL;
    }
    LOG_DEBUG("Worker::Init " << GetName() << ", worker_manager:" << worker_manager
                              << ", thread_index:" << worker_manager->GetThreadIndex() << ", this:" << this);
    if (!m_is_formal_worker && session_info == nullptr) {

        err = -1;
    } else if (m_is_formal_worker && m_proxy_node == nullptr) {
        err = -1;
    }
    if (err) {
        LOG_ERROR("Worker::Init fail session_info:" << session_info << ", m_proxy_node:" << m_proxy_node
                                                    << ", m_is_formal_worker:" << m_is_formal_worker
                                                    << ", err:" << err);
        err = -1;
        poco_assert(false);
        return err;
    }
    m_worker_manager = worker_manager;
    m_session_info   = session_info;
    return 0;
}

int32_t Worker::InitReadMsgPool(int32_t read_queue_size, int32_t read_msg_size)
{
    if (read_queue_size == -1) {
        read_queue_size = m_default_read_msg_pool_queue_size;
    }
    if (read_msg_size == -1) {
        read_msg_size = m_default_read_buffer_size;
    }
    read_queue_size = 1;
    m_read_msg_pool = new MessagePool(this, read_queue_size, read_msg_size);
    return 0;
}

int32_t Worker::InitWriteMsgPool(int32_t write_queue_size, int32_t write_msg_size)
{
    if (write_queue_size == -1) {
        write_queue_size = m_default_write_msg_pool_queue_size;
    }
    if (write_msg_size == -1) {
        write_msg_size = m_default_write_buffer_size;
    }
    write_queue_size = 1;
    m_write_msg_pool = new MessagePool(this, write_queue_size, write_msg_size);
    return 0;
}

void Worker::ReleaseReadMsgPool()
{
    if (m_read_msg_pool == nullptr) {
        return;
    }
    delete m_read_msg_pool;
    m_read_msg_pool = nullptr;
}

void Worker::ReleaseWriteMsgPool()
{
    if (m_write_msg_pool == nullptr) {
        return;
    }
    delete m_write_msg_pool;
    m_write_msg_pool = nullptr;
}

bool Worker::CanWrite(Worker* worker)
{
    // return true;
    if (worker == m_front) {
        if (!m_front_can_write) {
            ++m_refuse_front_write_count;
            if (m_refuse_front_write_count % 10000 == 0) {
                LOG_DEBUG("Worker::CanWrite"
                          << ", m_refuse_front_write_count:" << m_refuse_front_write_count << ", worker:" << worker);
            }
        }
        return m_front_can_write;
    } else if (worker == m_back) {
        if (!m_back_can_write) {
            ++m_refuse_back_write_count;
            if (m_refuse_back_write_count % 10000 == 0) {
                LOG_DEBUG("Worker::CanWrite"
                          << ", m_refuse_front_write_count:" << m_refuse_back_write_count << ", worker:" << worker);
            }
        }
        return m_back_can_write;
    } else {
        LOG_ERROR("Worker::CanWrite fail m_front_can_write:" << m_front_can_write << ", m_back_can_write:"
                                                             << m_back_can_write << ", worker:" << worker);
        return false;
    }
}
int32_t Worker::SetCanWrite(Worker* worker, bool can_write)
{
    // if (!can_write) {
    //     return 0;
    // }
    int32_t err = 0;
    if (worker == m_front) {
        m_front_can_write = can_write;
        if (m_front) {
            m_front->BackCanWriteCallback(can_write);
        }
    } else if (worker == m_back) {
        m_back_can_write = can_write;
        if (m_back) {
            m_back->FrontCanWriteCallback(can_write);
        }
    } else {
        LOG_ERROR("Worker::SetCanWrite fail m_front_can_write:" << m_front_can_write << ", m_back_can_write:"
                                                                << m_back_can_write << ", worker:" << worker);
        err = -1;
    }
    return err;
}

int64_t Worker::GetOutputToFrontPackage()
{
    return m_output_to_front_package.load(std::memory_order_relaxed);
}
int64_t Worker::GetOutputToFrontBytes()
{
    return m_output_to_front_bytes.load(std::memory_order_relaxed);
}
int64_t Worker::GetOutputToBackPackage()
{
    return m_output_to_back_package.load(std::memory_order_relaxed);
}
int64_t Worker::GetOutputToBackBytes()
{
    return m_output_to_back_bytes.load(std::memory_order_relaxed);
}
int64_t Worker::GetRecvFromFrontPackage()
{
    return m_recv_from_front_package.load(std::memory_order_relaxed);
}
int64_t Worker::GetRecvFromFrontBytes()
{
    return m_recv_from_front_bytes.load(std::memory_order_relaxed);
}
int64_t Worker::GetRecvFromBackPackage()
{
    return m_recv_from_back_package.load(std::memory_order_relaxed);
}
int64_t Worker::GetRecvFromBackBytes()
{
    return m_recv_from_back_bytes.load(std::memory_order_relaxed);
}

void Worker::AddOutputToFrontCount(int64_t bytes)
{
    m_output_to_front_package.fetch_add(1, std::memory_order_relaxed);
    m_output_to_front_bytes.fetch_add(bytes, std::memory_order_relaxed);
};
void Worker::AddOutputToBackCount(int64_t bytes)
{
    m_output_to_back_package.fetch_add(1, std::memory_order_relaxed);
    m_output_to_back_bytes.fetch_add(bytes, std::memory_order_relaxed);
};
void Worker::AddRecvFromFrontCount(int64_t bytes)
{
    m_recv_from_front_package.fetch_add(1, std::memory_order_relaxed);
    m_recv_from_front_bytes.fetch_add(bytes, std::memory_order_relaxed);
};
void Worker::AddRecvFromBackCount(int64_t bytes)
{
    m_recv_from_back_package.fetch_add(1, std::memory_order_relaxed);
    m_recv_from_back_bytes.fetch_add(bytes, std::memory_order_relaxed);
}

void Worker::SetIsFormalWorker(ProxyNode* proxy_node)
{
    m_proxy_node       = proxy_node;
    m_is_formal_worker = true;
}

int32_t Worker::Link(Worker* front, Worker* back)
{
    if (!front || !back || front == back) {
        return -1;
    }
    if (front->GetBack() || back->GetFront()) {
        return -1;
    }
    front->SetBack(back);
    back->SetFront(front);
    return 0;
}

void Worker::InitReadTask(int32_t type)
{
    LOG_DEBUG("Worker::InitReadTask" << GetName() << " m_read_task:" << &m_read_task);
    m_read_task.type      = type;
    m_read_task.worker    = this;
    m_read_task.task_func = OnTaskReadEvent;
    m_read_task.task_data = this;
}

void Worker::InitWriteTask(int32_t type)
{
    LOG_DEBUG("Worker::InitReadTask" << GetName() << " m_write_task:" << &m_write_task);
    m_write_task.type      = type;
    m_write_task.worker    = this;
    m_write_task.task_func = OnTaskWriteEvent;
    m_write_task.task_data = this;
}

void Worker::AddReadTask()
{
    if (m_life_cycle > LINKED) {
        return;
    }
    m_worker_manager->AddUvAsyncTask(&m_worker_async_event_info[0]);
}

void Worker::AddWriteTask()
{
    if (m_life_cycle > LINKED) {
        return;
    }
    m_worker_manager->AddUvAsyncTask(&m_worker_async_event_info[1]);
}

void Worker::UvHandleInitFinishFromBack(Worker* back_worker, Worker* init_finish_worker)
{
    if (m_front && m_front != this) {
        m_front->UvHandleInitFinishFromBack(this, init_finish_worker);
    } else {
        LOG_DEBUG("Worker::UvHandleInitFinishFromBack " << GetName() << "end "
                                                        << ", m_front:" << m_front << ", this:" << this);
    }
}

void Worker::UvHandleInitFinishFromFront(Worker* front_worker, Worker* init_finish_worker)

{
    if (m_back && m_back != this) {
        m_back->UvHandleInitFinishFromFront(this, init_finish_worker);
    } else {
        LOG_DEBUG("Worker::UvHandleInitFinishFromFront " << GetName() << "end "
                                                         << ", m_front:" << m_front << ", this:" << this);
    }
}

void Worker::InitUvHandleByFd(uv_os_sock_t new_handle_fd)
{
    WorkerManagerTaskEventInfo& event_info =
        m_worker_manager_task_event_info[WorkerManager::EventType::INIT_UV_HANDLE_BY_FD];
    uv_os_sock_t* fd = new uv_os_sock_t();
    *fd              = new_handle_fd;
    event_info.data  = fd;
    AddUvAsyncEvent(WorkerManager::EventType::INIT_UV_HANDLE_BY_FD);
}

void Worker::InitUvHandleByAddr(const Poco::Net::SocketAddress& addr)
{
    WorkerManagerTaskEventInfo& event_info =
        m_worker_manager_task_event_info[WorkerManager::EventType::INIT_UV_HANDLE_BY_ADDR];
    event_info.data = new Poco::Net::SocketAddress(addr);
    AddUvAsyncEvent(WorkerManager::EventType::INIT_UV_HANDLE_BY_ADDR);
}

void Worker::NotifyClose(int8_t _close_type)
{
    WorkerManager::EventType event_type = WorkerManager::EventType::NONE;
    if (_close_type == SessionInfo::SessionCloseType::ACTIVE_CLOSE) {
        event_type = WorkerManager::EventType::NOTIFY_WORKER_CLOSE_ACTIVE;
    } else if (_close_type == SessionInfo::SessionCloseType::PASSIVE_CLOSE) {
        event_type = WorkerManager::EventType::NOTIFY_WORKER_CLOSE_PASSIVE;
    } else if (_close_type == SessionInfo::SessionCloseType::NOW_CLOSE) {
        event_type = WorkerManager::EventType::NOTIFY_WORKER_CLOSE_NOW;
    } else {
        poco_assert(false);
        return;
    }
    AddUvAsyncEvent(event_type);
}

void Worker::UpdateTimer(bool add_timer)
{
    AddUvAsyncEvent(add_timer ? WorkerManager::ADD_TIMER : WorkerManager::REMOVE_TIMER);
}

void Worker::UpdateReadEvent(bool add_read)
{
    if (m_life_cycle <= Worker::LifeCycle::LINKED) {
        AddUvAsyncEvent(add_read ? WorkerManager::ADD_READ : WorkerManager::REMOVE_READ);
    }
}

void Worker::UpdateWriteEvent(bool add_write)
{
    if (m_life_cycle <= Worker::LifeCycle::LINKED) {
        AddUvAsyncEvent(add_write ? WorkerManager::ADD_WRITE : WorkerManager::REMOVE_WRITE);
    }
}

int32_t Worker::OnNotifyCloseEvent(uv_loop_t* loop, int8_t _close_type)
{
    int32_t err = 0;
    SessionInfo::SessionCloseType close_type = (SessionInfo::SessionCloseType)_close_type;
    if (GetIsFormalWorker()) {
        LOG_DEBUG("Worker::OnNotifyCloseEvent " << GetName()
                                                << ", close_type:" << SessionInfo::GetSessionCloseTypeStr(close_type)
                                                << ", loop:" << loop << ", this:" << this);
    } else {
        LOG_DEBUG("Worker::OnNotifyCloseEvent "
                  << GetName() << ", close_type:" << SessionInfo::GetSessionCloseTypeStr(close_type)
                  << ", loop:" << loop << ", session_bytes:" << m_session_info->GetSessionBytes() << ", this:" << this);
    }
    if (close_type == SessionInfo::SessionCloseType::PASSIVE_CLOSE) {
        CloseForPassive(loop);
    } else if (close_type == SessionInfo::SessionCloseType::ACTIVE_CLOSE) {
        CloseForActive(loop);
    } else if (close_type == SessionInfo::SessionCloseType::NOW_CLOSE) {
        err = CloseNow(loop);
    } else {
        LOG_ERROR("Worker::OnNotifyCloseEvent close_type is invalid "
                  << ", close_type:" << SessionInfo::GetSessionCloseTypeStr(close_type) << ", loop:" << loop
                  << ", this:" << this);
        poco_assert(false);
        err = -1;
        return err;
    }
    return err;
}

void Worker::OnUpdateTimerEvent(uv_loop_t* loop, bool add_timer)
{
    if (add_timer) {
        if (m_uv_timer == nullptr) {
            StartTimerUv(loop);
        }
    } else {
        if (m_uv_timer != nullptr) {
            StopTimerUv(loop);
        }
    }
    return;
}

void Worker::OnTaskEvent(WorkerTaskEventInfo* task_event_info)
{
    poco_assert(task_event_info);
    data_func task_func = (data_func)task_event_info->task_func;
    task_func(task_event_info->task_data);
}

void Worker::UvTcpAllocReadBuffer(uv_handle_t* handle, size_t suggested_size, uv_buf_t* buf)
{
    Worker* worker = reinterpret_cast<Worker*>(handle->data);
    // if (worker->m_max_alloc < suggested_size) {
    //     worker->m_max_alloc = suggested_size;
    //     LOG_ERROR("Worker::UvTcpAllocReadBuffer "
    //               << ", m_max_alloc:" << suggested_size << ", this:" << worker);
    // }
    if (suggested_size > worker->m_read_msg_pool->GetDefaultBufferSize()) {
        suggested_size = worker->m_read_msg_pool->GetDefaultBufferSize();
    }
    buf->base = worker->m_read_msg_pool->CreateBuffer(suggested_size);
    buf->len  = suggested_size;
}

void Worker::PollEventCb(uv_poll_t* handle, int status, int events)
{
    Worker* worker = reinterpret_cast<Worker*>(handle->data);
    MsgInfo msg_info(worker, nullptr, 0, 0);
    msg_info.status    = status;
    msg_info.events    = events;
    msg_info.user_data = handle;
    worker->OnPollEvent(&msg_info);
}
void Worker::TcpConnectionEventCb(uv_stream_t* server, int status)
{
    Worker* worker = reinterpret_cast<Worker*>(server->data);
    MsgInfo msg_info(worker, nullptr, 0, 0);
    msg_info.status    = status;
    msg_info.user_data = server;
    worker->OnRead(&msg_info);
}
void Worker::TcpReadEventCb(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf)
{
    Worker*  worker        = reinterpret_cast<Worker*>(stream->data);
    MsgInfo* msg_info      = worker->m_read_msg_pool->GetEmptyMsg(buf->base, nread, true);
    msg_info->owner        = worker;
    msg_info->user_data    = stream;
    msg_info->max_size     = worker->m_read_msg_pool->GetDefaultBufferSize();
    msg_info->message_pool = worker->m_read_msg_pool;
    worker->OnRead(msg_info);
}
void Worker::TcpWriteFinishEventCb(uv_write_t* req, int status)
{
    MsgInfo* msg_info = reinterpret_cast<MsgInfo*>(req->data);
    msg_info->status  = status;
    Worker* worker    = reinterpret_cast<Worker*>(msg_info->owner);
    worker->OnWrite(msg_info);
    delete req;
}
void Worker::UvHandleCloseEventCb(uv_handle_t* handle)
{
    Worker* worker = reinterpret_cast<Worker*>(handle->data);
    LOG_INFO("ERROR Worker::UvHandleCloseEventCb "
                 << ", loop:" << handle->loop << ", handle:" << handle << ", worker_name:" << worker->GetName()
                 << ", worker:" << worker);
    worker->OnUvHandleClose(handle);
}

void Worker::AddUvAsyncEvent(WorkerManager::EventType type)
{
    if (type <= WorkerManager::EventType::NONE || type >= WorkerManager::EventType::EVENT_TYPE_COUNT) {
        LOG_ERROR("Worker::AddUvAsyncEvent fail type:" << type);
        return;
    }
    m_worker_manager->AddUvAsyncTask(&m_worker_manager_async_event_info[type]);
}

void Worker::StartTime()
{
    UpdateTimer(true);
}

void Worker::OnTime(uv_timer_t* handle, int64_t now_time)
{
    if (now_time - m_last_print_time < 1000) {
        return;
    }
    m_last_print_time               = now_time;
    // Statistics only. No ordering with other worker state is required.
    const int64_t curr_output_front_pkg   = m_output_to_front_package.load(std::memory_order_relaxed);
    const int64_t curr_output_back_pkg    = m_output_to_back_package.load(std::memory_order_relaxed);
    const int64_t curr_recv_front_pkg     = m_recv_from_front_package.load(std::memory_order_relaxed);
    const int64_t curr_recv_back_pkg      = m_recv_from_back_package.load(std::memory_order_relaxed);
    const int64_t curr_output_front_bytes = m_output_to_front_bytes.load(std::memory_order_relaxed);
    const int64_t curr_output_back_bytes  = m_output_to_back_bytes.load(std::memory_order_relaxed);
    const int64_t curr_recv_front_bytes   = m_recv_from_front_bytes.load(std::memory_order_relaxed);
    const int64_t curr_recv_back_bytes    = m_recv_from_back_bytes.load(std::memory_order_relaxed);

    int64_t delta_output_front_pkg = curr_output_front_pkg - m_last_output_to_front_package;
    int64_t delta_output_back_pkg  = curr_output_back_pkg - m_last_output_to_back_package;
    int64_t delta_recv_front_pkg   = curr_recv_front_pkg - m_last_recv_from_front_package;
    int64_t delta_recv_back_pkg    = curr_recv_back_pkg - m_last_recv_from_back_package;

    int64_t delta_output_front_bytes = curr_output_front_bytes - m_last_output_to_front_bytes;
    int64_t delta_output_back_bytes  = curr_output_back_bytes - m_last_output_to_back_bytes;
    int64_t delta_recv_front_bytes   = curr_recv_front_bytes - m_last_recv_from_front_bytes;
    int64_t delta_recv_back_bytes    = curr_recv_back_bytes - m_last_recv_from_back_bytes;

    int64_t temp = delta_output_front_pkg + delta_output_back_pkg + delta_recv_front_pkg + delta_recv_back_pkg
                   + delta_output_front_bytes + delta_output_back_bytes + delta_recv_front_bytes
                   + delta_recv_back_bytes;
    if (temp == 0) {
        return;
    }

    // 字delta_recv_back_bytes  节数转换为MB(1MB = 1024*1024字节，用double保留小数)
    const double MB_UNIT     = 1024.0 * 1024.0;
    double       UNIT        = 1;
    std::string  UNIT_STR    = "B";
    UNIT                     = MB_UNIT;
    UNIT_STR                 = "MB";
    double output_front_unit = delta_output_front_bytes / UNIT;
    double output_back_unit  = delta_output_back_bytes / UNIT;
    double recv_front_unit   = delta_recv_front_bytes / UNIT;
    double recv_back_unit    = delta_recv_back_bytes / UNIT;

    double curr_output_front_unit = curr_output_front_bytes / UNIT;
    double curr_output_back_unit  = curr_output_back_bytes / UNIT;
    double curr_recv_front_unit   = curr_recv_front_bytes / UNIT;
    double curr_recv_back_unit    = curr_recv_back_bytes / UNIT;

    // 打印日志(设置2位小数，确保输出清晰)
    // LOG_INFO("Session OnTime this:"
    //             << this << " | 每秒统计:"
    //             << " 向内部输出：" << delta_output_front_pkg << "包, 数据量:" << std::fixed
    //             << std::setprecision(2) << output_front_unit << "MB"
    //             << ", 向外部输出：" << delta_output_back_pkg << "包, 数据量:" << output_back_unit << "MB"
    //             << ", 从内部接收：" << delta_recv_front_pkg << "包, 数据量:" << recv_front_unit << "MB"
    //             << ", 从外部接收：" << delta_recv_back_pkg << "包, 数据量:" << recv_back_unit << "MB");

    std::ostringstream oss;
    oss << GetName() << " Worker::OnTime this:" << this << ", loop:" << handle->loop << " | 每秒统计:"
        << " 向内部输出：package:" << std::to_string(delta_output_front_pkg) << ", speed:" << std::fixed
        << std::setprecision(2) << output_front_unit << UNIT_STR << "/s, len:" << std::to_string(curr_output_front_unit)
        << "; 向外部输出：package:" << std::to_string(delta_output_back_pkg) << ", speed:" << std::fixed
        << std::setprecision(2) << output_back_unit << UNIT_STR << "/s, len:" << std::to_string(curr_output_back_unit)
        << "; 从内部接收：package:" << std::to_string(delta_recv_front_pkg) << ", speed:" << std::fixed
        << std::setprecision(2) << recv_front_unit << UNIT_STR << "/s, len:" << std::to_string(curr_recv_front_unit)
        << "; 从外部接收：package:" << std::to_string(delta_recv_back_pkg) << ", speed:" << std::fixed
        << std::setprecision(2) << recv_back_unit << UNIT_STR << "/s, len:" << std::to_string(curr_recv_back_unit);
    LOG_INFO(oss.str());

    // 更新上一次的记录值(供下次计算增量)
    m_last_output_to_front_package = curr_output_front_pkg;
    m_last_output_to_back_package  = curr_output_back_pkg;
    m_last_recv_from_front_package = curr_recv_front_pkg;
    m_last_recv_from_back_package  = curr_recv_back_pkg;
    m_last_output_to_front_bytes   = curr_output_front_bytes;
    m_last_output_to_back_bytes    = curr_output_back_bytes;
    m_last_recv_from_front_bytes   = curr_recv_front_bytes;
    m_last_recv_from_back_bytes    = curr_recv_back_bytes;
}

void Worker::RemoveUvAsyncTask()
{
    m_worker_manager->RemoveUvAsyncTask(m_worker_manager_async_event_info, WorkerManager::EventType::EVENT_TYPE_COUNT);
}

void Worker::RemoveWorkerUvAsyncTask()
{
    m_worker_manager->RemoveUvAsyncTask(m_worker_async_event_info, 2);
}

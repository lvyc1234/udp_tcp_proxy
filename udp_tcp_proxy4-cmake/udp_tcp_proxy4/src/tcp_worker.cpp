#include "tcp_worker.h"
#include "logger.h"
#include "proxy_manager.h"
#include "proxy_node.h"
#include "socket_util.h"
#include "worker_manager.h"

TcpWorker::TcpWorker(uv_tcp_t* uv_handle) : Worker((uv_handle_t*)uv_handle) {}

TcpWorker::TcpWorker(uv_tcp_t* uv_handle, const Poco::Net::SocketAddress& peer_addr) : Worker((uv_handle_t*)uv_handle)
{
    m_peer_addr = new Poco::Net::SocketAddress(peer_addr);
}

TcpWorker::~TcpWorker()
{
    LOG_LYC_INFO("lyc_debug ERROR TcpWorker::~TcpWorker delete "
                 << ", this:" << this);
    std::lock_guard<std::mutex> lock(m_wait_wite_cb_msg_infos_mutex);
    for (auto it = m_wait_wite_cb_msg_infos.begin(); it != m_wait_wite_cb_msg_infos.end(); ++it) {
        MsgInfo* msg_info = *it;
        poco_assert(msg_info->buffer == nullptr);
        uv_write_t* send_req       = (uv_write_t*)msg_info->user_data;
        uv_buf_t*   send_bufs      = (uv_buf_t*)msg_info->uv_bufs;
        int32_t     send_buf_count = msg_info->uv_bufs_count;
        for (int32_t i = 0; i < send_buf_count; ++i) {
            char* buffer = send_bufs[i].base;
            delete[] buffer;
        }
        delete[] send_bufs;
        delete send_req;
        delete msg_info;
    }
    m_wait_wite_cb_msg_infos.clear();
}

int32_t TcpWorker::Init(WorkerManager* manager, SessionInfo* session_info)
{
    int32_t err = 0;
    SetName("TcpWorker");
    err = Worker::Init(manager, session_info);
    if (err) {
        err = -1;
        LOG_ERROR("TcpWorker::Init failed, err:" << err);
    }
    m_addr = new Poco::Net::SocketAddress();
    InitReadMsgPool(50);
    InitWriteMsgPool(50);
    InitWriteTask(1);
    return err;
}

int32_t TcpWorker::OnRead(MsgInfo* msg_info)
{
    int32_t ret_output   = 0;
    bool    need_close   = false;
    int32_t ret          = 0;
    int32_t buffer_size  = msg_info->buffer_size;
    Worker* front_worker = GetFront();
    do {
        if (msg_info->buffer_size == 0) {
            // LOG_LYC_INFO("lyc_debug ERROR TcpWorker::OnRead buffer_size == 0 "
            //              << ", status:" << msg_info->status << ", this:" << this);
            break;
        }
        if (msg_info->buffer_size < 0) {
            need_close = true;
            break;
        }
        //{
        //    std::string msg = std::string(msg_info->buffer, msg_info->buffer_size);
        //    LOG_LYC_INFO("lyc_debug TcpWorker::OnRead len:" << msg.size() << ", msg:" << msg);
        //    // LOG_LYC_INFO("lyc_debug TcpWorker::OnRead len:" << msg.size());
        //}

        AddRecvFromBackCount(msg_info->buffer_size);
        {
            std::lock_guard<std::mutex> lock(m_wait_output_front_msg_mutex);
            m_wait_output_front_msg.push_back(msg_info);
            m_wait_output_front_byte += msg_info->buffer_size;
            msg_info = nullptr;
        }

        ret = ConsumeWaitOutputFront();
        if (ret < 0) {
            need_close = true;
            break;
        } else {
            ret_output += ret;
        }
    } while (0);
    if (msg_info) {
        msg_info->message_pool->ReleaseMsg(msg_info);
        msg_info = nullptr;
    }
    if (!front_worker->CanWrite(this)) {
        OnUpdateReadEvent(m_uv_handle->loop, false);
    }
    if (m_wait_output_front_byte > m_wait_output_front_byte_max) {
        OnUpdateReadEvent(m_uv_handle->loop, false);
    }

    if (need_close) {
        // TODO: close link
        WorkerManager* worker_manage = GetWorkerManager();
        SessionInfo*   session_info  = GetSessionInfo();
        if (buffer_size == UV_EOF) {
            LOG_DEBUG("TcpWorker::OnRead peer closed connection"
                      << ", buffer_size:" << buffer_size << ", session_uid:" << session_info->GetSessionUid()
                      << ", session_info:" << session_info << ", this:" << this);
        }
        // TODO: close link
        m_read_can_working = false;
        SetCanWrite(front_worker, false);
        OnUpdateReadEvent(m_uv_handle->loop, false);
        poco_assert(m_session_info);
        if (m_session_info == nullptr) {
            LOG_ERROR("TcpWorker::OnRead m_session_info is nullptr "
                      << ", buffer_size:" << buffer_size << ", session_uid:" << session_info->GetSessionUid()
                      << ", session_info:" << session_info << ", this:" << this);
            ret = -1;
            return ret;
        }
        if (buffer_size != UV_EOF) {
            LOG_ERROR("TcpWorker::OnRead buffer_size < 0 SetCanWrite front_worker false remove ReadEvent"
                      << ", buffer_size:" << buffer_size << ", session_uid:" << session_info->GetSessionUid()
                      << ", session_info:" << session_info << ", this:" << this);
        }
        if (!GetReportClose()) {
            LOG_LYC_INFO(
                "lyc_debug ERROR TcpWorker::OnRead buffer_size < 0 SetCanWrite front_worker false remove ReadEvent"
                << ", buffer_size:" << buffer_size << ", session_uid:" << session_info->GetSessionUid()
                << ", session_info:" << session_info << ", this:" << this);
            SetReportClose();
            m_session_info->ReportSessionNeedClose(this, GetOutputToFrontBytes(), true);
        } else {
            LOG_LYC_INFO(
                "lyc_debug ERROR TcpWorker::OnRead buffer_size < 0 SetCanWrite front_worker false remove ReadEvent is ReportClose"
                << ", buffer_size:" << buffer_size << ", session_uid:" << session_info->GetSessionUid()
                << ", session_info:" << session_info << ", this:" << this);
        }
        ret = -1;
        return ret;
    }
    return ret_output;
}

int32_t TcpWorker::OnWrite(MsgInfo* msg_info)
{
    {
        std::lock_guard<std::mutex> lock(m_wait_wite_cb_msg_infos_mutex);
        m_wait_wite_cb_msg_infos.erase(msg_info);
    }
    int64_t all_msg_size = 0;
    do {
        uv_buf_t* send_buf      = (uv_buf_t*)msg_info->uv_bufs;
        msg_info->uv_bufs       = nullptr;
        uint32_t send_buf_count = msg_info->uv_bufs_count;
        msg_info->uv_bufs_count = 0;
        for (uint32_t i = 0; i < send_buf_count; ++i) {
            all_msg_size += send_buf[i].len;
            // m_write_msg_pool->ReleaseBuffer(send_buf[i].base, send_buf[i].len);
            delete[] send_buf[i].base;
        }
        delete[] send_buf;
        send_buf = nullptr;

        if (msg_info->status != 0) {
            SessionInfo* session_info = GetSessionInfo();
            msg_info->message_pool->ReleaseEmptyMsg(msg_info);
            if (msg_info->status == UV_EPIPE) {
                LOG_DEBUG("TcpWorker::OnWrite peer closed connection"
                          << ", buffer_size:" << msg_info->buffer_size << ", session_uid:"
                          << session_info->GetSessionUid() << ", session_info:" << session_info << ", this:" << this);
            } else {
                LOG_ERROR("TcpWorker::OnWrite send fail msg_info->status:"
                          << msg_info->status << ", info:" << uv_strerror(msg_info->status) << ", session_uid:"
                          << m_session_info->GetSessionUid() << ", session_info:" << m_session_info);
            }
            if (!GetReportClose()) {
                SetReportClose();
                LOG_DEBUG("TcpWorker::OnWrite send fail msg_info->status:"
                          << msg_info->status << ", info:" << uv_strerror(msg_info->status)
                          << ", session_uid:" << m_session_info->GetSessionUid() << ", session_info:" << m_session_info
                          << ", ReportSessionNeedClose");
                m_session_info->ReportSessionNeedClose(this, GetOutputToFrontBytes(), true);
            }
            return all_msg_size;
        }

        if (all_msg_size > 0) {
            AddOutputToBackCount(all_msg_size);
        }
    } while (0);
    msg_info->message_pool->ReleaseEmptyMsg(msg_info);
    size_t pending = uv_stream_get_write_queue_size((uv_stream_t*)m_uv_handle);
    if (pending < m_wait_send_byte_max / 2) {
        OnTaskWrite();
    }
    return all_msg_size;
}

void TcpWorker::OnTaskWrite()
{
    MsgInfo*    msg_info       = nullptr;
    int64_t     all_msg_size   = 0;
    uv_write_t* send_req       = nullptr;
    uv_buf_t*   send_buf       = nullptr;
    uint32_t    send_buf_count = 0;
    size_t      pending        = uv_stream_get_write_queue_size((uv_stream_t*)m_uv_handle);
    if (pending > m_wait_send_byte_max) {
        LOG_TRACE("TcpWorker::OnTaskWrite will return "
                  << ", pending:" << pending << ", m_wait_send_byte_max:" << m_wait_send_byte_max
                  << ", m_life_cycle:" << m_life_cycle << ", this:" << this);
        return;
    }
    {
        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
        if (m_wait_send_msg.empty()) {
            return;
        }
        send_req       = new uv_write_t{};
        send_buf_count = m_wait_send_msg.size();
        send_buf       = new uv_buf_t[send_buf_count];
        int32_t index  = 0;
        while (!m_wait_send_msg.empty()) {
            msg_info = m_wait_send_msg.front();
            m_wait_send_msg.pop_front();
            send_buf[index] = uv_buf_init(msg_info->buffer, msg_info->buffer_size);
            //{
            //    std::string msg = std::string(send_buf[index].base, send_buf[index].len);
            //    LOG_LYC_INFO("TcpWorker::OnTaskWrite msg_len:"
            //                 << msg.length() << ", msg_info->buffer_size:" << msg_info->buffer_size << ", msg_info:"
            //                 << msg_info << ", ((void*)msg_info->buffer):" << (&*msg_info->buffer )<< ", msg:" <<
            //                 msg);
            //}
            //{
            //    LOG_LYC_INFO("TcpWorker::OnTaskWrite buffer_size:" << msg_info->buffer_size);
            //}
            all_msg_size += msg_info->buffer_size;
            m_wait_send_byte -= msg_info->buffer_size;
            msg_info->buffer      = nullptr;
            msg_info->buffer_size = 0;
            m_write_msg_pool->ReleaseEmptyMsg(msg_info);
            index++;
        }
        msg_info = nullptr;
    }
    msg_info                = m_write_msg_pool->GetEmptyMsg();
    msg_info->uv_bufs       = send_buf;
    msg_info->uv_bufs_count = send_buf_count;
    send_req->data          = msg_info;
    msg_info->user_data     = send_req;
    //{
    //    LOG_LYC_INFO("TcpWorker::OnTaskWrite send_req:" << send_req << ", m_uv_handle:" << m_uv_handle
    //                                                    << ", send_buf_count:" << send_buf_count << ", send_buf:"
    //                                                    << send_buf << ", all_msg_size:" << all_msg_size);
    //}
    {
        std::lock_guard<std::mutex> lock(m_wait_wite_cb_msg_infos_mutex);
        m_wait_wite_cb_msg_infos.emplace(msg_info);
    }
    uv_write(send_req, (uv_stream_t*)m_uv_handle, send_buf, send_buf_count, TcpWriteFinishEventCb);
}

int32_t TcpWorker::OnUvHandleClose(uv_handle_t* handle)
{
    RemoveUvAsyncTask();
    m_life_cycle = CLOSED;
    ReleaseReadMsgPool();
    ReleaseWriteMsgPool();
    uv_tcp_t* tcp_client = (uv_tcp_t*)handle;
    delete tcp_client;
    tcp_client = nullptr;
    m_session_info->ReportWorkerClosed(this);
    return 0;
}

void TcpWorker::OnUpdateReadEvent(uv_loop_t* loop, bool add_read)
{
    if (add_read) {
        uv_read_start((uv_stream_t*)m_uv_handle, UvTcpAllocReadBuffer, TcpReadEventCb);
    } else {
        uv_read_stop((uv_stream_t*)m_uv_handle);
    }
}

int32_t TcpWorker::InputDataFromFront(const uint8_t* buffer, int32_t len)
{
    if (m_lyc_tmep_max_input_from_front < len) {
        m_lyc_tmep_max_input_from_front = len;
        LOG_LYC_INFO("TcpWorker::InputDataFromFront "
                     << ", m_lyc_tmep_max_input_from_front:" << m_lyc_tmep_max_input_from_front << ", this:" << this);
    }
    MsgInfo* msg_info = nullptr;
    {
        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
        if (!m_wait_send_msg.empty()) {
            msg_info = m_wait_send_msg.back();
            m_wait_send_msg.pop_back();
        }
        int32_t copy_count = 0;
        int32_t once_copy  = 0;
        int32_t i          = 0;
        while (copy_count < len) {
            if (msg_info == nullptr) {
                msg_info = m_write_msg_pool->GetMsg();
            }
            once_copy = msg_info->CanWriteByte() < (len - copy_count) ? msg_info->CanWriteByte() : (len - copy_count);
            memcpy(msg_info->buffer + msg_info->buffer_size, buffer + copy_count, once_copy);
            //{
            //    std::string msg = std::string(msg_info->buffer, msg_info->buffer_size);
            //    LOG_LYC_INFO("TcpWorker::InputDataFromFront "
            //                 << ", &buffer:" << &buffer << ", msg_info:" << msg_info
            //                 << ", ((void*)msg_info->buffer):" << (&*msg_info->buffer )<< ", copy_count:" <<
            //                 copy_count
            //                 << ", once_copy:" << once_copy << ", i:" << i << ", len:" << len
            //                 << ", msg_info->buffer_size:" << msg_info->buffer_size << ", msg:" << msg);
            //}
            msg_info->buffer_size += once_copy;
            m_wait_send_byte += once_copy;
            copy_count += once_copy;
            m_wait_send_msg.push_back(msg_info);
            msg_info = nullptr;
        }
        AddRecvFromFrontCount(len);
        if (m_is_first_msg) {
            m_is_first_msg = false;
            AddWriteTask();
        }
        // TODO: can select based on delay for size
        if (m_wait_send_byte > MB) {
            AddWriteTask();
        }
    }
    return len;
}

int32_t TcpWorker::InputDataFromBack(const uint8_t* buffer, int32_t len)
{
    return 0;
}

void TcpWorker::CloseForActive(uv_loop_t* loop)
{
    poco_assert(m_session_info);
    poco_assert(m_life_cycle >= CREATED && m_life_cycle <= LINKED);
    int64_t     session_bytes = m_session_info->GetSessionBytes();
    int64_t     current_bytes = GetOutputToFrontBytes();
    std::string session_uid   = m_session_info->GetSessionUid();
    Worker*     front_worker  = GetFront();
    Worker*     back_worker   = GetBack();
    SetCanWrite(front_worker, false);
    m_life_cycle = WAIT_ACTIVE_CLOSE;
    LOG_LYC_INFO("lyc_debug ERROR TcpWorker::CloseForActive "
                 << ", m_commit_close_uv:" << m_commit_close_uv << ", m_life_cycle:" << m_life_cycle
                 << ", m_uv_handle:" << m_uv_handle << ", loop:" << loop << ", back_worker:" << back_worker
                 << ", current_bytes:" << current_bytes << ", session_bytes:" << session_bytes
                 << ", session_uid:" << session_uid << ", this:" << this);
    if (current_bytes >= session_bytes) {
        if (back_worker) {
            SetCanWrite(back_worker, false);
        }
    }
}

void TcpWorker::CloseForPassive(uv_loop_t* loop)
{
    poco_assert(m_session_info);
    poco_assert(m_life_cycle >= CREATED && m_life_cycle <= LINKED);
    int64_t     session_bytes = m_session_info->GetSessionBytes();
    int64_t     current_bytes = GetOutputToBackBytes();
    std::string session_uid   = m_session_info->GetSessionUid();
    Worker*     front_worker  = GetFront();
    Worker*     back_worker   = GetBack();
    LOG_LYC_INFO("lyc_debug ERROR TcpWorker::CloseForPassive "
                 << ", m_commit_close_uv:" << m_commit_close_uv << ", m_life_cycle:" << m_life_cycle
                 << ", m_uv_handle:" << m_uv_handle << ", loop:" << loop << ", back_worker:" << back_worker
                 << ", current_bytes:" << current_bytes << ", session_bytes:" << session_bytes
                 << ", session_uid:" << session_uid << ", this:" << this);
    if (back_worker) {
        SetCanWrite(back_worker, false);
    }
    m_life_cycle = WAIT_PASSIVE_CLOSE;
    if (current_bytes >= session_bytes) {
        SetCanWrite(front_worker, false);
    }
}

int64_t TcpWorker::CloseNow(uv_loop_t* loop)
{
    LOG_LYC_INFO("lyc_debug ERROR TcpWorker::CloseNow "
                 << ", m_commit_close_uv:" << m_commit_close_uv << ", m_life_cycle:" << m_life_cycle
                 << ", m_uv_handle:" << m_uv_handle << ", loop:" << loop << ", this:" << this);
    poco_assert(m_session_info);
    poco_assert(m_life_cycle >= CREATED && m_life_cycle < NOW_CLOSE);

    Worker* front_worker = GetFront();
    SetCanWrite(front_worker, false);
    Worker* back_worker = GetBack();
    SetCanWrite(back_worker, false);

    if (!m_commit_close_uv) {
        ToCloseUv();
    } else {
        LOG_ERROR("TcpWorker::CloseNow m_commit_close_uv is true "
                  << ", m_life_cycle:" << m_life_cycle << ", this:" << this);
        poco_assert(false);
    }
    return 0;
}

void TcpWorker::FrontCanWriteCallback(bool can_write)
{
    if (can_write && m_read_can_working) {
        UpdateReadEvent(true);
        // LOG_LYC_INFO("lyc_debug TcpWorker::FrontCanWriteCallback Add ReadEvent");
    } else if (!can_write && m_write_can_working) {
        UpdateReadEvent(false);
        // LOG_LYC_INFO("lyc_debug TcpWorker::FrontCanWriteCallback Delete ReadEvent");
    }
}

void TcpWorker::BackCanWriteCallback(bool can_write) {}

void TcpWorker::OnInitUvHandleByFdEvent(uv_loop_t* loop, uv_os_sock_t fd)
{
    int32_t                  err           = 0;
    ProxyNode*               proxy_node    = m_session_info->GetProxyNode();
    ProxyManager*            proxy_manager = proxy_node->GetProxyManager();
    uv_tcp_t*                client        = nullptr;
    Poco::Net::SocketAddress peer_addr;
    std::string              peer_addr_str;
    sockaddr_storage         sock_addr;
    int                      addr_len = sizeof(sock_addr);
    do {
        client = new uv_tcp_t{};
        err    = uv_tcp_init(loop, client);
        if (err) {
            LOG_ERROR("TcpWorker::OnInitUvHandleByFdEvent uv_tcp_init failed"
                      << ", err:" << err << ", uv_strerror:" << uv_strerror(err));
            delete client;
            client = nullptr;
            if (!GetReportClose()) {

                SetReportClose();
                m_session_info->ReportSessionNeedClose(this, 0, true);
            }
            return;
        }
        client->data = this;
        err          = uv_tcp_open((uv_tcp_t*)client, fd);
        if (err) {
            LOG_ERROR("TcpWorker::OnInitUvHandleByFdEvent uv_tcp_open failed, err:" << err);
            break;
        }
        bool res = PocoSocketTransfer::UvTcpGetPeerAddress(client, peer_addr);
        if (!res) {
            LOG_ERROR("TcpWorker::OnInitUvHandleByFdEvent UvTcpGetPeerAddress failed");
            break;
        }
        peer_addr_str = peer_addr.toString();
        m_session_info->SetFrontWorkerDiffAddr(peer_addr);
        LOG_DEBUG("TcpWorker::OnInitUvHandleByFdEvent accept connection new SessionInfo uv_handle:"
                  << client << ", listen_addr:" << proxy_node->GetProxyNodeAddr().toString()
                  << ", peer_addr:" << peer_addr_str << ", session_uid:" << m_session_info->GetSessionUid());

        if (!proxy_node->AddSessionByAddrStr(peer_addr_str, m_session_info)) {
            err = -1;
            LOG_WARN(
                "TcpWorker::OnInitUvHandleByFdEvent AddSessionByAddrStr fail addr is exist addr:" << peer_addr_str);
            break;
        }

    } while (0);
    if (err) {
        if (client) {
            LOG_ERROR("TcpWorker::OnInitUvHandleByFdEvent uv_close "
                      << ", client:" << client << ", this:" << this);
            uv_close((uv_handle_t*)client, [](uv_handle_t* handle) { delete (uv_tcp_t*)handle; });
        }
        if (!GetReportClose()) {
            SetReportClose();
            m_session_info->ReportSessionNeedClose(this, 0, true);
        }
        return;
    }
    m_uv_handle = (uv_handle_t*)client;
    OnUpdateReadEvent(m_uv_handle->loop, true);
    StartTime();
}

void TcpWorker::OnInitUvHandleByAddrEvent(uv_loop_t* loop, const Poco::Net::SocketAddress& addr)
{
    int32_t err = 0;
    m_uv_handle = (uv_handle_t*)new uv_tcp_t();
    err         = uv_tcp_init(loop, (uv_tcp_t*)m_uv_handle);
    if (err) {
        LOG_ERROR("TcpWorker::OnInitUvHandleByAddrEvent uv_tcp_init failed, err:" << err << ", this:" << this);
        // TODO: close session
        return;
    }
    m_uv_handle->data = this;

    sockaddr_in   dest_addr{};
    sockaddr_in6  dest_addr6{};
    uv_connect_t* connect_req = new uv_connect_t{};
    connect_req->data         = this;
    do {
        if (addr.family() == Poco::Net::IPAddress::IPv4) {
            err = uv_ip4_addr(addr.host().toString().c_str(), addr.port(), &dest_addr);
            if (err < 0) {
                LOG_ERROR("TcpWorker::OnInitUvHandleByAddrEvent uv_ip4_addr failed, err:"
                          << err << ", ip:" << addr.host().toString() << ", port:" << addr.port() << ", this:" << this);
                break;
            }
            LOG_LYC_INFO("TcpWorker::OnInitUvHandleByAddrEvent uv_tcp_connect connect_req:"
                         << connect_req << ", m_uv_handle:" << m_uv_handle << ", addr4:" << addr.toString()
                         << ", this:" << this);
            err = uv_tcp_connect(connect_req, (uv_tcp_t*)m_uv_handle, (const sockaddr*)&dest_addr, ConnectEventCb);
        } else {
            err = uv_ip6_addr(addr.host().toString().c_str(), addr.port(), &dest_addr6);
            if (err < 0) {
                LOG_ERROR("TcpWorker::OnInitUvHandleByAddrEvent uv_ip6_addr failed, err:"
                          << err << ", ip:" << addr.host().toString() << ", port:" << addr.port());
                break;
            }
            LOG_LYC_INFO("TcpWorker::OnInitUvHandleByAddrEvent uv_tcp_connect connect_req:"
                         << connect_req << ", m_uv_handle:" << m_uv_handle << ", addr6:" << addr.toString()
                         << ", this:" << this);
            err = uv_tcp_connect(connect_req, (uv_tcp_t*)m_uv_handle, (const sockaddr*)&dest_addr, ConnectEventCb);
        }
    } while (0);
    if (err) {
        LOG_ERROR("TcpWorker::OnInitUvHandleByAddrEvent uv_tcp_connect fail delete "
                  << ", m_uv_handle:" << m_uv_handle << ", connect_req:" << connect_req << ", this:" << this);
        delete m_uv_handle;
        m_uv_handle = nullptr;
        delete connect_req;
        connect_req = nullptr;
    } else {
        OnUpdateReadEvent(loop, true);
        StartTime();
    }
}

int32_t TcpWorker::ReleaseuvHandle()
{
    int32_t err = 0;
    if (m_uv_handle == nullptr) {
        err = -1;
        LOG_ERROR("TcpWorker::ReleaseuvHandle fail m_uv_handle is nullptr this:" << this);
        return err;
    }
    LOG_INFO("TcpWorker::ReleaseuvHandle m_uv_handle:" << m_uv_handle << ", this:" << this);
    delete m_uv_handle;
    m_uv_handle = nullptr;
    return err;
}

void TcpWorker::OnConnect(uv_connect_t* req, int status)
{
    bool need_release_uv_handle    = false;
    bool need_report_session_close = false;
    do {
        if (status < 0) {
            LOG_ERROR("TcpWorker::OnConnect failed, err:" << status << ", this:" << this);
            // TODO: close session
            break;
        }
        uv_tcp_t* tcp = (uv_tcp_t*)GetUvHandle();
        bool      ret = PocoSocketTransfer::UvTcpGetAddress(tcp, *GetAddr());
        if (!ret) {
            LOG_ERROR("TcpWorker::OnConnect UvTcpGetAddress failed, this:" << this);
            need_release_uv_handle    = true;
            need_report_session_close = true;
            break;
        }
        LOG_INFO("TcpWorker::OnConnect success "
                 << ", m_addr_str:" << GetAddr()->toString() << ", peer_addr_str:" << GetPeerAddr()->toString()
                 << ", this:" << this);
        Worker* front_worker = GetFront();
        ret = m_session_info->GetProxyNode()->AddSessionByAddrStr(GetAddr()->toString(), m_session_info);
        if (!ret) {
            LOG_ERROR("TcpWorker::OnConnect AddSessionByAddrStr failed, addr:"
                      << GetAddr()->toString() << ", session_uid:" << m_session_info->GetSessionUid()
                      << ", session_info:" << m_session_info << ", this:" << this);
            need_release_uv_handle    = true;
            need_report_session_close = true;
            break;
        }
        SetCanWrite(front_worker, true);
        UvHandleInitFinishFromBack(nullptr, this);
    } while (0);
    if (need_release_uv_handle) {
        StopTimerUv(m_uv_handle->loop);
        ReleaseuvHandle();
    }
    if (need_report_session_close) {
        if (!GetReportClose()) {
            SetReportClose();
            m_session_info->ReportSessionNeedClose(this, 0, true);
        }
    }
    if (!need_release_uv_handle && !need_report_session_close) {
        OnUpdateReadEvent(m_uv_handle->loop, true);
        Worker* back_worker  = GetBack();
        Worker* front_worker = GetFront();
        SetCanWrite(back_worker, true);
        SetCanWrite(front_worker, true);
    }
    LOG_LYC_INFO("TcpWorker::OnConnect end, this:" << this << ", delete req:" << req);
    delete req;
}

void TcpWorker::ToCloseUv()
{
    m_commit_close_uv = true;
    RemoveUvAsyncTask();
    RemoveWorkerUvAsyncTask();
    if (m_uv_handle) {
        StopTimerUv(m_uv_handle->loop);
        LOG_DEBUG("TcpWorker::ToCloseUv uv_close "
                  << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
        uv_read_stop((uv_stream_t*)m_uv_handle);
        uv_close(m_uv_handle, UvHandleCloseEventCb);
    }
}

void TcpWorker::OnTime(uv_timer_t* handle, int64_t now_time)
{
    Worker* front_worker = GetFront();
    do {
        if (m_life_cycle > LINKED) {
            int64_t session_bytes = m_session_info->GetSessionBytes();
            int64_t current_bytes = 0;
            if (m_life_cycle == WAIT_ACTIVE_CLOSE) {
                current_bytes = GetOutputToFrontBytes();
            } else if (m_life_cycle == WAIT_PASSIVE_CLOSE) {
                current_bytes = GetOutputToBackBytes();
            }
            bool need_close = (current_bytes >= session_bytes);
            if (!need_close) {
                if (m_life_cycle == WAIT_ACTIVE_CLOSE) {
                    bool need_consume = front_worker->CanWrite(this);
                    if (need_consume) {
                        std::lock_guard<std::mutex> lock(m_wait_output_front_msg_mutex);
                        need_consume = !m_wait_output_front_msg.empty();
                    }
                    if (need_consume) {
                        ConsumeWaitOutputFront();
                    }
                } else if (m_life_cycle == WAIT_PASSIVE_CLOSE) {
                    bool need_send = false;
                    {
                        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
                        need_send = !m_wait_send_msg.empty();
                    }
                    if (need_send) {
                        m_worker_manager->AddUvAsyncTask(&m_worker_async_event_info[1]);
                    }
                } else {
                    poco_assert(false);
                }
            }
            bool                          is_active  = false;
            SessionInfo::SessionCloseType close_type = m_session_info->GetSessionCloseType();
            if (close_type == SessionInfo::ACTIVE_CLOSE) {
                is_active = true;
            } else if (close_type == SessionInfo::PASSIVE_CLOSE) {
                is_active = false;
            } else {
                return;
            }
            if (!GetReportClose()) {
                SetReportClose();
                LOG_DEBUG("TcpWorker::OnTime ReportSessionNeedClose"
                          << ", session_uid:" << m_session_info->GetSessionUid() << ", session_info:" << m_session_info
                          << ", this:" << this);
                m_session_info->ReportSessionNeedClose(this, GetOutputToFrontBytes(), is_active);
            }
        }
    } while (0);
    Worker::OnTime(handle, now_time);
    bool need_consume = front_worker->CanWrite(this);
    if (need_consume) {
        std::lock_guard<std::mutex> lock(m_wait_output_front_msg_mutex);
        need_consume = !m_wait_output_front_msg.empty();
    }
    if (need_consume) {
        ConsumeWaitOutputFront();
    }

    bool need_send = false;
    {
        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
        need_send = !m_wait_send_msg.empty();
    }
    if (need_send) {
        AddWriteTask();
    }
}

int32_t TcpWorker::ConsumeWaitOutputFront()
{
    int32_t  ret_output           = 0;
    int32_t  output_msg_info_size = 0;
    bool     need_close           = false;
    MsgInfo* msg_info             = nullptr;
    Worker*  front_worker         = GetFront();

    if (!front_worker->CanWrite(this)) {
        return ret_output;
    }
    int32_t once_output_max = (KB * 100);
    poco_assert(once_output_max < front_worker->GetMaxInputDataFromBack());
    int32_t used = 0;
    int32_t num  = 0;
    while (true) {
        if (!front_worker->CanWrite(this)) {
            break;
        }
        output_msg_info_size = 0;
        {
            std::lock_guard<std::mutex> lock(m_wait_output_front_msg_mutex);
            if (m_wait_output_front_msg.empty()) {
                break;
            }
            msg_info = m_wait_output_front_msg.front();
            m_wait_output_front_msg.pop_front();
            m_wait_output_front_byte -= msg_info->buffer_size;
        }
        //{
        //    std::string msg = std::string(msg_info->buffer, msg_info->buffer_size);
        //    LOG_LYC_INFO("lyc_debug TcpWorker::ConsumeWaitOutputFront 1 OutputDataToFront len:"
        //                 << msg.size() << ", msg:" << msg << ", this:" << this);
        //}
        used = msg_info->buffer_size;
        while (output_msg_info_size < msg_info->buffer_size) {
            int32_t once_output = used > once_output_max ? once_output_max : used;
            num = OutputDataToFront((const uint8_t*)msg_info->buffer + output_msg_info_size, once_output);
            if (num > 0) {
                //{
                //    std::string msg = std::string(msg_info->buffer + output_msg_info_size, once_output);
                //    LOG_LYC_INFO("lyc_debug TcpWorker::ConsumeWaitOutputFront OutputDataToFront len:"
                //                 << msg.size() << ", msg:" << msg << ", this:" << this);
                //}
                poco_assert(num == once_output);
                AddOutputToFrontCount(num);
                output_msg_info_size += num;
            } else {
                LOG_ERROR("TcpWorker::ConsumeWaitOutputFront OutputDataToFront fail num:"
                          << num << ", once_output:" << once_output << ", this:" << this);
                need_close = true;
                break;
            }
        }
        ret_output += output_msg_info_size;
        msg_info->message_pool->ReleaseMsg(msg_info);
        msg_info = nullptr;
        if (need_close) {
            ret_output = -1;
            break;
        }
    }
    return ret_output;
}

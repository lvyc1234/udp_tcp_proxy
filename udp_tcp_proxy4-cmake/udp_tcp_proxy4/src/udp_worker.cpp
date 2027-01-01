#include "Poco/Bugcheck.h"

#include "proxy_node.h"
#include "socket_util.h"
#include "udp_worker.h"

UdpWorker::UdpWorker(uv_udp_t* uv_handle, const Poco::Net::SocketAddress& peer_address) :
  Worker((uv_handle_t*)uv_handle), m_peer_address(peer_address), m_peer_address_str(peer_address.toString())
{}

UdpWorker::~UdpWorker() {}

int32_t UdpWorker::Init(WorkerManager* worker_manager, SessionInfo* session_info)
{
    LOG_INFO("UdpWorker::Init begin"
             << ", this:" << this);
    SetName("UdpWorker");
    m_wait_send_byte_max = MB * 10;
    Worker::Init(worker_manager, session_info);
    InitReadMsgPool(50);
    InitWriteMsgPool(50);
    InitWriteTask(1);
    StartTime();
    LOG_INFO("UdpWorker::Init end"
             << ", this:" << this);
    return 0;
}

int32_t UdpWorker::OnRead(MsgInfo* msg_info)
{
    if (m_is_front) {
        return OnReadAsFront(msg_info);
    } else {
        return OnReadAsBack(msg_info);
    }
}

int32_t UdpWorker::OnWrite(MsgInfo* msg_info)
{
    if (m_is_front) {
        return OnWriteAsFront(msg_info);
    } else {
        return OnWriteAsBack(msg_info);
    }
}

void UdpWorker::OnTaskWrite()
{
    MsgInfo*       msg_info     = nullptr;
    int64_t        all_msg_size = 0;
    int64_t        temp_size    = 0;
    uv_udp_send_t* send_req     = nullptr;
    uv_buf_t*      send_buf     = nullptr;
    m_next_send_time            = GetCurrentMs();
    {
        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
        if (m_wait_send_msg.empty()) {
            return;
        }
        while (!m_wait_send_msg.empty()) {
            send_req = new uv_udp_send_t{};
            send_buf = new uv_buf_t{};
            msg_info = m_wait_send_msg.front();
            m_wait_send_msg.pop_front();
            m_wait_send_byte -= msg_info->buffer_size;
            *send_buf = uv_buf_init(msg_info->buffer, msg_info->buffer_size);
            temp_size = msg_info->buffer_size;
            all_msg_size += msg_info->buffer_size;

            msg_info->user_data     = send_req;
            msg_info->owner         = this;
            msg_info->uv_bufs       = send_buf;
            msg_info->uv_bufs_count = 1;
            send_req->data          = msg_info;
            int ret                 = 0;
            if (m_is_connected) {
                ret = uv_udp_send(send_req, (uv_udp_t*)m_uv_handle, send_buf, 1, nullptr, UdpWriteFinishEventCb);
            } else {
                ret = uv_udp_send(send_req, (uv_udp_t*)m_uv_handle, send_buf, 1, m_peer_address.addr(),
                                  UdpWriteFinishEventCb);
            }
            //{
            //    LOG_LYC_INFO("UdpWorker::OnTaskWrite uv_udp_send size:" << temp_size);
            //}
        }
    }
    //{
    //    LOG_LYC_INFO("UdpWorker::OnTaskWrite all_msg_size:" << all_msg_size);
    //}
}

// void UdpWorker::OnTaskWrite()
//{
//     MsgInfo*       msg_info       = nullptr;
//     int64_t        all_msg_size   = 0;
//     uv_udp_send_t* send_req       = nullptr;
//     uv_buf_t*      send_buf       = nullptr;
//     uint32_t       send_buf_count = 0;
//     {
//         std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
//         if (m_wait_send_msg.empty()) {
//             return;
//         }
//         send_req       = new uv_udp_send_t{};
//         send_buf_count = m_wait_send_msg.size();
//         send_buf       = new uv_buf_t[send_buf_count];
//         int32_t index  = 0;
//         while (!m_wait_send_msg.empty()) {
//             msg_info = m_wait_send_msg.front();
//             m_wait_send_msg.pop_front();
//             send_buf[index] = uv_buf_init(msg_info->buffer, msg_info->buffer_size);
//             all_msg_size += msg_info->buffer_size;
//             msg_info->buffer      = nullptr;
//             msg_info->buffer_size = 0;
//             m_write_msg_pool->ReleaseEmptyMsg(msg_info);
//         }
//         msg_info = nullptr;
//     }
//     msg_info                = m_write_msg_pool->GetEmptyMsg();
//     msg_info->uv_bufs       = send_buf;
//     msg_info->uv_bufs_count = send_buf_count;
//     send_req->data          = msg_info;
//     int ret = uv_udp_send(send_req, (uv_udp_t*)m_uv_handle, send_buf, send_buf_count, m_peer_address.addr(),
//                           UdpWriteFinishEventCb);
//     LOG_LYC_INFO("UdpWorker::OnTaskWrite uv_udp_send all_msg_size:" << all_msg_size);
// }

int64_t UdpWorker::CloseNow(uv_loop_t* loop)
{
    if (!m_commit_close_uv) {
        ToCloseUv();
    } else {
        LOG_ERROR("TcpAcceptWorker::CloseNow m_commit_close_uv is true "
                  << ", m_life_cycle:" << m_life_cycle << ", this:" << this);
        poco_assert(false);
    }
    return 0;
}

void UdpWorker::OnUpdateReadEvent(uv_loop_t* loop, bool add_read)
{
    if (add_read) {
        if (!m_is_front && !m_is_binded) {
            m_is_binded = true;
            uv_udp_init(loop, (uv_udp_t*)m_uv_handle);
            int ret = uv_udp_bind((uv_udp_t*)m_uv_handle, m_listen_address.addr(), 0);
            LOG_DEBUG("UdpWorker::OnUpdateReadEvent uv_udp_bind"
                      << ", ret:" << ret << ", ip:" << m_listen_address.host().toString()
                      << ", port:" << m_listen_address.port() << ", m_uv_handle:" << m_uv_handle << ", this:" << this);

            {
                ret = uv_send_buffer_size((uv_handle_t*)m_uv_handle, &m_socket_buffer_size);
                if (ret < 0) {
                    LOG_ERROR("UdpWorker::OnUpdateReadEvent uv_udp_bind set send buffer failed"
                              << ", buffer_size:" << m_socket_buffer_size << ", ret:" << ret
                              << ", info:" << uv_strerror(ret));
                }
                ret = uv_recv_buffer_size((uv_handle_t*)m_uv_handle, &m_socket_buffer_size);
                if (ret < 0) {
                    LOG_ERROR("UdpWorker::OnUpdateReadEvent uv_udp_bind set recv buffer failed"
                              << ", buffer_size:" << m_socket_buffer_size << ", ret:" << ret
                              << ", info:" << uv_strerror(ret));
                }
            }
        }
        uv_udp_recv_start((uv_udp_t*)m_uv_handle, UvUdpAllocReadBuffer, UdpReadEventCb);
        LOG_DEBUG("UdpWorker::OnUpdateReadEvent uv_udp_recv_start"
                  << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
    } else {
        uv_udp_recv_stop((uv_udp_t*)m_uv_handle);
        LOG_DEBUG("UdpWorker::OnUpdateReadEvent uv_udp_recv_stop"
                  << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
    }
}

void UdpWorker::OnInitUvHandleByFdEvent(uv_loop_t* loop, uv_os_sock_t fd)
{
    int32_t err = 0;
    err         = uv_udp_init(loop, (uv_udp_t*)m_uv_handle);
    if (err) {
        LOG_ERROR("UdpWorker::OnInitUvHandleByFdEvent uv_udp_init failed, err:" << err);
        return;
    }
    err = uv_udp_open((uv_udp_t*)m_uv_handle, (uv_os_sock_t)fd);
    if (err) {
        LOG_ERROR("UdpWorker::OnInitUvHandleByFdEvent uv_udp_open failed, err:" << err);
        return;
    }
    {
        int32_t ret = 0;
        ret         = uv_send_buffer_size((uv_handle_t*)m_uv_handle, &m_socket_buffer_size);
        if (ret < 0) {
            LOG_ERROR("UdpWorker::OnInitUvHandleByFdEvent uv_udp_bind set send buffer failed"
                      << ", buffer_size:" << m_socket_buffer_size << ", ret:" << ret << ", info:" << uv_strerror(ret));
        }
        ret = uv_recv_buffer_size((uv_handle_t*)m_uv_handle, &m_socket_buffer_size);
        if (ret < 0) {
            LOG_ERROR("UdpWorker::OnInitUvHandleByFdEvent uv_udp_bind set recv buffer failed"
                      << ", buffer_size:" << m_socket_buffer_size << ", ret:" << ret << ", info:" << uv_strerror(ret));
        }
    }
}

void UdpWorker::OnInitUvHandleByAddrEvent(uv_loop_t* loop, const Poco::Net::SocketAddress& addr)
{
    int32_t err = 0;
    err         = uv_udp_init(loop, (uv_udp_t*)m_uv_handle);
    if (err) {
        LOG_ERROR("UdpWorker::OnInitUvHandleByAddrEvent uv_udp_init failed, err:" << err);
        return;
    }
    err = uv_udp_connect((uv_udp_t*)m_uv_handle, addr.addr());
    if (err) {
        LOG_ERROR("UdpWorker::OnInitUvHandleByAddrEvent uv_udp_connect failed, err:"
                  << err << ", ip:" << addr.host().toString() << ", port:" << addr.port()
                  << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
        return;
    }
    m_is_connected = true;
    m_is_binded    = true;
    LOG_DEBUG("UdpWorker::OnInitUvHandleByAddrEvent uv_udp_connect"
              << ", err:" << err << ", ip:" << addr.host().toString() << ", port:" << addr.port()
              << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
    {
        int32_t ret = 0;
        ret         = uv_send_buffer_size((uv_handle_t*)m_uv_handle, &m_socket_buffer_size);
        if (ret < 0) {
            LOG_ERROR("UdpWorker::OnInitUvHandleByAddrEvent uv_udp_bind set send buffer failed"
                      << ", buffer_size:" << m_socket_buffer_size << ", ret:" << ret << ", info:" << uv_strerror(ret));
        }
        ret = uv_recv_buffer_size((uv_handle_t*)m_uv_handle, &m_socket_buffer_size);
        if (ret < 0) {
            LOG_ERROR("UdpWorker::OnInitUvHandleByAddrEvent uv_udp_bind set recv buffer failed"
                      << ", buffer_size:" << m_socket_buffer_size << ", ret:" << ret << ", info:" << uv_strerror(ret));
        }
    }
    uv_udp_recv_start((uv_udp_t*)m_uv_handle, UvUdpAllocReadBuffer, UdpReadEventCb);
    LOG_DEBUG("UdpWorker::OnInitUvHandleByAddrEvent uv_udp_recv_start"
              << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
}

int32_t UdpWorker::InputDataFromFront(const uint8_t* buffer, int32_t len)
{
    int32_t err = 0;
    if (m_is_front) {
        return err;
    } else {
        uv_buf_t send_buf{};
        send_buf.base = (char*)buffer;
        send_buf.len  = len;
        int32_t ret   = uv_udp_try_send((uv_udp_t*)m_uv_handle, &send_buf, 1, nullptr);
        //{
        //    std::string msg = std::string((const char*)buffer, len);
        //    LOG_LYC_INFO("UdpWorker::InputDataFromFront "
        //                 << ", ret:" << ret << ", len:" << msg.size() << ", msg_hex:" <<
        //                 WorkerManager::ToHexString(msg)
        //                 << ", msg:" << msg);
        //}
        if (ret == len) {
            AddRecvFromFrontCount(len);
            return len;
        }
        {
            Poco::Thread::sleep(1);
            return len;
        }
    }
    return err;
}

int32_t UdpWorker::InputDataFromBack(const uint8_t* buffer, int32_t len)
{
    if (m_lyc_tmep_max_input_from_back < len) {
        m_lyc_tmep_max_input_from_back = len;
        LOG_LYC_INFO("UdpWorker::InputDataFromBack "
                     << ", m_lyc_tmep_max_input_from_back:" << m_lyc_tmep_max_input_from_back << ", this:" << this);
    }
    uv_buf_t send_buf{};
    send_buf.base             = (char*)buffer;
    send_buf.len              = len;
    std::string temp_addr_str = m_peer_address.toString();
    int32_t     ret           = uv_udp_try_send((uv_udp_t*)m_uv_handle, &send_buf, 1, m_peer_address.addr());
    //{
    //    std::string msg = std::string((const char*)buffer, len);
    //    LOG_LYC_INFO("UdpWorker::InputDataFromBack "
    //                 << ", ret:" << ret << ", len:" << msg.size() << ", msg_hex:" << WorkerManager::ToHexString(msg)
    //                 << ", msg:" << msg);
    //}
    if (ret == len) {
        AddRecvFromBackCount(len);
        return len;
    }

    {
        Poco::Thread::sleep(1);
        return len;
    }

    send_buf.base = nullptr;
    send_buf.len  = 0;

    MsgInfo* msg_info = nullptr;
    msg_info          = m_write_msg_pool->GetMsg();
    if (len > msg_info->CanWriteByte()) {
        LOG_ERROR("UdpWorker::InputDataFromBack fail len:" << len << ", msg_info->CanWriteByte():"
                                                           << msg_info->CanWriteByte());
        poco_assert(false);
        return -1;
    }
    memcpy(msg_info->buffer, buffer, len);
    msg_info->buffer_size = len;
    int32_t sleep_time    = 0;
    {
        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
        m_wait_send_msg.push_back(msg_info);
        m_wait_send_byte += len;
        AddWriteTask();
        AddRecvFromBackCount(len);
        if (m_wait_send_byte > m_wait_send_byte_max) {
            sleep_time = 1;
        }
    }
    if (sleep_time) {
        LOG_LYC_INFO("UdpWorker::InputDataFromBack sleep_time "
                     << ", m_wait_send_byte:" << m_wait_send_byte);
        Poco::Thread::sleep(sleep_time);
    }
    return len;
}

int32_t UdpWorker::OnReadAsFront(MsgInfo* msg_info)
{
    int32_t ret_output = 0;
    bool    need_close = false;
    do {
        if (msg_info->buffer_size == 0) {
            break;
        }
        if (msg_info->buffer_size < 0) {
            need_close = true;
            break;
        }
        AddRecvFromFrontCount(msg_info->buffer_size);

        //{
        //    std::string msg = std::string((const char*)msg_info->buffer, msg_info->buffer_size);
        //    LOG_LYC_INFO("UdpWorker::OnReadAsFront msg_hex:" << WorkerManager::ToHexString(msg) << ", msg:" << msg);
        //}

        ret_output = OutputDataToBack((const uint8_t*)msg_info->buffer, msg_info->buffer_size);
        if (ret_output <= 0) {
            LOG_ERROR("UdpWorker::OnReadAsFront OutputDataToBack fail, ret_output:" << ret_output);
            need_close = true;
            break;
        } else {
            AddOutputToBackCount(ret_output);
        }
    } while (0);
    msg_info->message_pool->ReleaseMsg(msg_info);
    return ret_output;
}

int32_t UdpWorker::OnReadAsBack(MsgInfo* msg_info)
{
    if (!m_is_connected) {
        int32_t ret = uv_udp_connect((uv_udp_t*)m_uv_handle, msg_info->addr);
        PocoSocketTransfer::SockaddrToPoco(msg_info->addr, m_peer_address);
        if (ret == 0) {
            m_is_connected = true;
        } else {
            LOG_ERROR("UdpWorker::OnReadAsBack uv_udp_connect failed"
                      << ", peer_addr:" << m_peer_address.toString() << ", ret:" << ret);
            return -1;
        }
        SessionInfo* session_info = m_proxy_node->CreateUdp2UdpProxyForConsumer(this);
        if (session_info == nullptr) {
            LOG_ERROR("UdpWorker::OnReadAsBack fail delete "
                      << ", uv_handle:" << m_uv_handle << ", this:" << this);
            // TODO close this proxy
            return -1;
        } else {
            LOG_INFO("UdpWorker::OnReadAsBack success"
                     << ", session_info:" << session_info << ", session_uid:" << session_info->GetSessionUid()
                     << ", uv_handle:" << m_uv_handle << ", this:" << this);
        }
    }
    int32_t ret_output = 0;
    bool    need_close = false;
    do {
        if (msg_info->buffer_size == 0) {
            break;
        }
        if (msg_info->buffer_size < 0) {
            need_close = true;
            break;
        }
        AddRecvFromBackCount(msg_info->buffer_size);

        //{
        //    std::string msg = std::string((const char*)msg_info->buffer, msg_info->buffer_size);
        //    LOG_LYC_INFO("UdpWorker::OnReadAsBack msg_hex:" << WorkerManager::ToHexString(msg) << ", msg:" << msg);
        //}

        ret_output = OutputDataToFront((const uint8_t*)msg_info->buffer, msg_info->buffer_size);
        if (ret_output <= 0) {
            LOG_ERROR("UdpWorker::OnReadAsBack OutputDataToFront fail, ret_output:" << ret_output);
            need_close = true;
            break;
        } else {
            AddOutputToFrontCount(ret_output);
        }
    } while (0);
    msg_info->message_pool->ReleaseMsg(msg_info);
    return ret_output;
}

int32_t UdpWorker::OnWriteAsFront(MsgInfo* msg_info)
{
    uv_udp_send_t* send_req       = (uv_udp_send_t*)msg_info->user_data;
    uv_buf_t*      send_buf       = (uv_buf_t*)msg_info->uv_bufs;
    uint32_t       send_buf_count = msg_info->uv_bufs_count;

    poco_assert(send_buf->base == msg_info->buffer);
    poco_assert(send_buf->len == msg_info->buffer_size);
    poco_assert(send_buf_count == 1);
    int32_t buffer_size = msg_info->buffer_size;

    if (msg_info->status != 0) {
        LOG_ERROR("UdpWorker::OnWriteAsFront send fail msg_info->status:" << msg_info->status);
    } else {

        AddOutputToFrontCount(msg_info->buffer_size);
    }
    msg_info->uv_bufs       = nullptr;
    msg_info->uv_bufs_count = 0;
    //{
    //    std::string msg = std::string((const char*)send_buf->base, send_buf->len);
    //    LOG_LYC_INFO("UdpWorker::OnWriteAsFront len:" << msg.size() << ", msg:" << msg);
    //}
    m_write_msg_pool->ReleaseMsg(msg_info);
    send_buf->base = nullptr;
    send_buf->len  = 0;
    delete send_buf;
    send_buf = nullptr;
    //{
    //    LOG_LYC_INFO("UdpWorker::OnWriteAsFront finish all_msg_size:" << all_msg_size
    //                                                           << ", msg_info->status:" << msg_info->status);
    //}
    if (m_wait_send_byte > 0) {
        OnTaskWrite();
    }
    return buffer_size;
}

int32_t UdpWorker::OnWriteAsBack(MsgInfo* msg_info)
{
    uv_udp_send_t* send_req       = (uv_udp_send_t*)msg_info->user_data;
    uv_buf_t*      send_buf       = (uv_buf_t*)msg_info->uv_bufs;
    uint32_t       send_buf_count = msg_info->uv_bufs_count;

    poco_assert(send_buf->base == msg_info->buffer);
    poco_assert(send_buf->len == msg_info->buffer_size);
    poco_assert(send_buf_count == 1);
    int32_t buffer_size = msg_info->buffer_size;

    if (msg_info->status != 0) {
        LOG_ERROR("UdpWorker::OnWriteAsBack send fail msg_info->status:" << msg_info->status);
    } else {

        AddOutputToBackCount(msg_info->buffer_size);
    }
    msg_info->uv_bufs       = nullptr;
    msg_info->uv_bufs_count = 0;
    {
        std::string msg = std::string((const char*)send_buf->base, send_buf->len);
        LOG_LYC_INFO("UdpWorker::OnWriteAsBack len:" << msg.size() << ", msg:" << msg);
    }
    m_write_msg_pool->ReleaseMsg(msg_info);
    send_buf->base = nullptr;
    send_buf->len  = 0;
    delete send_buf;
    send_buf = nullptr;
    //{
    //    LOG_LYC_INFO("UdpWorker::OnWriteAsBack finish all_msg_size:" << all_msg_size
    //                                                           << ", msg_info->status:" << msg_info->status);
    //}
    if (m_wait_send_byte > 0) {
        OnTaskWrite();
    }
    return buffer_size;
}

void UdpWorker::OnTime(uv_timer_t* handle, int64_t now_time)
{
    Worker::OnTime(handle, now_time);
    if (now_time > m_next_send_time) {
        // LOG_LYC_INFO("KcpWorker::OnTime "
        //              << ", now_time 2:" << now_time << ", m_next_update_time:" << m_next_update_time
        //              << ", dif:" << now_time - m_next_update_time);
        AddWriteTask();
        m_next_send_time = now_time;
    }
}

void UdpWorker::ToCloseUv()
{
    m_commit_close_uv = true;
    RemoveUvAsyncTask();
    RemoveWorkerUvAsyncTask();
    if (m_uv_handle) {
        // StopTimerUv(m_uv_handle->loop);
        LOG_DEBUG("UdpWorker::ToCloseUv uv_close "
                  << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
        uv_udp_recv_stop((uv_udp_t*)m_uv_handle);
        uv_close(m_uv_handle, UvHandleCloseEventCb);
    }
}

int32_t UdpWorker::OnUvHandleClose(uv_handle_t* handle)
{
    RemoveUvAsyncTask();
    m_life_cycle = CLOSED;
    ReleaseReadMsgPool();
    ReleaseWriteMsgPool();
    poco_assert(m_uv_handle == handle);
    uv_udp_t* udp_handle = (uv_udp_t*)handle;
    delete udp_handle;
    udp_handle  = nullptr;
    m_uv_handle = nullptr;
    if (GetIsFormalWorker()) {
        m_proxy_node->ReportFormalWorkerClosed(this);
    } else {
        m_session_info->ReportWorkerClosed(this);
    }
    return 0;
}

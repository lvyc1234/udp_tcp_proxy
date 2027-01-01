#include <Poco/Net/SocketAddress.h>

#include "crypto_worker.h"
#include "kcp_signal_worker.h"
#include "proxy_manager.h"
#include "proxy_node.h"
#include "session_info.h"
#include "socket_util.h"
#include "tcp_accept_worker.h"
#include "tcp_worker.h"

TcpAcceptWorker::TcpAcceptWorker(uv_tcp_t* uv_tcp_accept_handle, const Poco::Net::SocketAddress& lisent_addr) :
  Worker((uv_handle_t*)uv_tcp_accept_handle), m_lisent_addr(lisent_addr)
{}

TcpAcceptWorker::~TcpAcceptWorker()
{
    if (m_uv_handle_ipv6) {
        delete m_uv_handle_ipv6;
        m_uv_handle_ipv6 = nullptr;
    }
}

int32_t TcpAcceptWorker::Init(WorkerManager* manager, SessionInfo* session_info)
{
    int32_t err = 0;
    SetName("TcpAcceptWorker");
    err = Worker::Init(manager, session_info);
    if (err) {
        err = -1;
        LOG_ERROR("TcpAcceptWorker::Init failed, err:" << err);
    }
    return err;
}

int32_t TcpAcceptWorker::OnRead(MsgInfo* msg_info)
{
    // Worker* worker = reinterpret_cast<Worker*>(server->data);
    // MsgInfo msg_info(worker, nullptr, 0, 0);
    // msg_info.status    = status;
    // msg_info.user_data = server;
    // worker->OnRead(&msg_info);
    int32_t err = 0;
    if (!m_can_accept) {
        err = -1;
        return err;
    }
    uv_handle_t* uv_handle = (uv_handle_t*)msg_info->user_data;
    uv_os_fd_t   listen_fd;
    if (uv_handle == m_uv_handle) {
        listen_fd = m_listen_fd;
    } else if (uv_handle == m_uv_handle_ipv6) {
        listen_fd = m_listen_fd_ipv6;
    } else {
        poco_assert(false);
        LOG_ERROR("TcpAcceptWorker::OnRead fail uv_handle:" << uv_handle << ", m_uv_handle:" << m_uv_handle
                                                            << ", m_uv_handle_ipv6:" << m_uv_handle_ipv6);
    }
    uv_loop_t* loop = uv_handle->loop;
    poco_assert(uv_handle == msg_info->user_data);
    if (uv_handle != msg_info->user_data) {
        err = -1;
        LOG_ERROR("TcpAcceptWorker::OnRead fail uv_handle:" << uv_handle
                                                            << ", msg_info->user_data:" << msg_info->user_data);
        return err;
    }

    uv_os_sock_t client_fd = PocoSocketTransfer::AcceptNewClient(listen_fd, err);
    if (err) {
        LOG_ERROR("TcpAcceptWorker::OnRead PocoSocketTransfer::AcceptNewClient failed: "
                  << err << ", fd:" << listen_fd << ", uv_handle:" << uv_handle << ", this:" << this);
        return err;
    }
    TcpWorker*   tcp_worker   = new TcpWorker(nullptr);
    SessionInfo* session_info = m_proxy_node->CreateTcp2Kcp2UdpProxyForConsumer(tcp_worker);
    if (session_info == nullptr) {
        LOG_ERROR("TcpAcceptWorker::OnInitUvHandleByFdEvent fail delete "
                  << ", tcp_worker:" << tcp_worker << ", client_fd:" << client_fd << ", err:" << err
                  << ", fd:" << listen_fd << ", uv_handle:" << uv_handle << ", this:" << this);
        delete tcp_worker;
        tcp_worker   = nullptr;
        int32_t err2 = 0;
        PocoSocketTransfer::CloseClientFd(client_fd, err2);
    } else {
        err = tcp_worker->Init(m_proxy_node->GetNextWorkerManager(), session_info);
        LOG_LYC_INFO("lyc_debug ERROR TcpAcceptWorker::OnInitUvHandleByFdEvent "
                     << ", listen_fd:" << listen_fd << " tcp_worker->Init "
                     << ", tcp_worker:" << tcp_worker << ", session_info:" << session_info
                     << ", session_uid:" << session_info->GetSessionUid());
        tcp_worker->InitUvHandleByFd(client_fd);
    }

    return err;
}

int32_t TcpAcceptWorker::OnWrite(MsgInfo* msg_info)
{
    return 0;
}

int32_t TcpAcceptWorker::OnUvHandleClose(uv_handle_t* handle)
{
    if (m_uv_handle_ipv6 != nullptr && m_uv_handle != nullptr) {
        uv_tcp_t* tcp_listen = (uv_tcp_t*)handle;
        delete tcp_listen;
        tcp_listen = nullptr;
        if (handle == m_uv_handle) {
            m_uv_handle = nullptr;
        } else if (handle == m_uv_handle_ipv6) {
            m_uv_handle_ipv6 = nullptr;
        } else {
            poco_assert(false);
        }
        return 0;
    }
    RemoveUvAsyncTask();
    m_life_cycle = CLOSED;
    ReleaseReadMsgPool();
    ReleaseWriteMsgPool();
    uv_tcp_t* tcp_listen = (uv_tcp_t*)handle;
    delete tcp_listen;
    tcp_listen = nullptr;
    if (handle == m_uv_handle) {
        m_uv_handle = nullptr;
    } else if (handle == m_uv_handle_ipv6) {
        m_uv_handle_ipv6 = nullptr;
    } else {
        poco_assert(false);
    }
    m_proxy_node->ReportFormalWorkerClosed(this);
    return 0;
}

void TcpAcceptWorker::OnUpdateReadEvent(uv_loop_t* loop, bool add_read)
{
    if (add_read) {
        if (m_lisent_addr.host().toString() == "0.0.0.0" && m_proxy_node->GetListenIpv6()) {
            Poco::Net::SocketAddress ipv6_addr("::", m_lisent_addr.port());
            m_uv_handle_ipv6 = (uv_handle_t*)new uv_tcp_t{};
            uv_tcp_init(loop, (uv_tcp_t*)m_uv_handle_ipv6);
            m_uv_handle_ipv6->data = this;
            uv_tcp_bind((uv_tcp_t*)m_uv_handle_ipv6, ipv6_addr.addr(), 0);
            uv_fileno(m_uv_handle_ipv6, &m_listen_fd_ipv6);
            listen(PocoSocketTransfer::GetTypeFd(m_listen_fd_ipv6), SOMAXCONN);
            uv_poll_init_socket(loop, &m_poll_ipv6, PocoSocketTransfer::GetTypeFd(m_listen_fd_ipv6));
            m_poll_ipv6.data = this;
            uv_poll_start(&m_poll_ipv6, UV_READABLE, PollEventCb);
            LOG_INFO("TcpAcceptWorker::OnUpdateReadEvent listen IPV6 "
                     << ", poll:" << &m_poll_ipv6 << ", addr:" << ipv6_addr.toString() << ", fd:" << m_listen_fd_ipv6
                     << ", m_uv_handle_ipv6:" << m_uv_handle_ipv6 << ", this:" << this);
        }

        uv_tcp_init(loop, (uv_tcp_t*)m_uv_handle);
        uv_tcp_bind((uv_tcp_t*)m_uv_handle, m_lisent_addr.addr(), 0);

        uv_os_fd_t listen_fd;
        uv_fileno(m_uv_handle, &m_listen_fd);
        // 进入 listen 状态（不使用回调）
        listen(PocoSocketTransfer::GetTypeFd(m_listen_fd), SOMAXCONN);
        uv_poll_init_socket(loop, &m_poll, PocoSocketTransfer::GetTypeFd(m_listen_fd));
        m_poll.data = this;
        uv_poll_start(&m_poll, UV_READABLE, PollEventCb);
        m_is_listening = true;
        m_can_accept   = true;
        LOG_INFO("TcpAcceptWorker::OnUpdateReadEvent listen IPV4 "
                 << ", poll:" << &m_poll << ", addr:" << m_lisent_addr.toString() << ", fd:" << m_listen_fd
                 << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
    } else {
        m_can_accept = false;
    }
}

int64_t TcpAcceptWorker::CloseNow(uv_loop_t* loop)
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

void TcpAcceptWorker::ToCloseUv()
{
    m_commit_close_uv = true;
    RemoveUvAsyncTask();
    RemoveWorkerUvAsyncTask();
    if (m_uv_handle) {
        // StopTimerUv(m_uv_handle->loop);
        LOG_DEBUG("TcpAcceptWorker::ToCloseUv uv_close "
                  << ", m_uv_handle:" << m_uv_handle << ", this:" << this);
        uv_read_stop((uv_stream_t*)m_uv_handle);
        uv_close(m_uv_handle, UvHandleCloseEventCb);
        uv_read_stop((uv_stream_t*)m_uv_handle_ipv6);
        uv_close(m_uv_handle_ipv6, UvHandleCloseEventCb);
        m_can_accept = false;
    }
}

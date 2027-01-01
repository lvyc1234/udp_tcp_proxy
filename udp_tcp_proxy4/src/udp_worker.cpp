#include "proxy_node.h"
#include "socket_util.h"
#include "udp_worker.h"

#include <cstring>
#include <memory>

namespace {
// uv_udp_send can outlive both the read buffer and the worker on shutdown.
struct PendingDatagram
{
    uv_udp_send_t        request{};
    std::vector<uint8_t> payload;
    uv_buf_t             buf;

    PendingDatagram(const uint8_t* data, int len) : payload(data, data + len)
    {
        buf = uv_buf_init(reinterpret_cast<char*>(payload.data()), len);
        request.data = this;
    }

    static void Complete(uv_udp_send_t* req, int status)
    {
        delete static_cast<PendingDatagram*>(req->data);
        if (status < 0 && status != UV_ECANCELED) {
            LOG_ERROR("UDP send failed: " << uv_strerror(status));
        }
    }
};
}

UdpWorker::UdpWorker(uv_udp_t* uv_handle, const Poco::Net::SocketAddress& peer_address) :
  Worker(reinterpret_cast<uv_handle_t*>(uv_handle)), m_peer_address(peer_address)
{}

UdpWorker::~UdpWorker()
{
    // Construction can fail before libuv has taken ownership.
    if (!m_initialized) {
        delete Socket();
    }
}

int32_t UdpWorker::Init(WorkerManager* worker_manager, SessionInfo* session_info)
{
    SetName("UdpWorker");
    int rc = Worker::Init(worker_manager, session_info);
    if (rc != 0) {
        return rc;
    }
    m_wait_send_byte_max = MB * 10;
    InitReadMsgPool(1);
    InitWriteTask(1);
    return 0;
}

int UdpWorker::InitSocket(uv_loop_t* loop)
{
    int rc = uv_udp_init(loop, Socket());
    if (rc == 0) {
        m_initialized = true;
        m_uv_handle->data = this;
    }
    return rc;
}

int UdpWorker::OpenTunnel(uv_loop_t* loop, uv_os_sock_t fd, const std::string& handshake)
{
    int rc = InitSocket(loop);
    if (rc == 0) {
        rc = uv_udp_open(Socket(), fd);
    }
    if (rc != 0) {
        int32_t close_error = 0;
        PocoSocketTransfer::CloseClientFd(fd, close_error);
        return rc;
    }
    m_handshake = handshake;
    return 0;
}

int UdpWorker::OpenLocal(uv_loop_t* loop, bool producer, int32_t idle_ms)
{
    int rc = InitSocket(loop);
    if (rc != 0) {
        return rc;
    }
    if (producer) {
        rc = uv_udp_connect(Socket(), m_peer_address.addr());
        m_connected = rc == 0;
    } else {
        rc = uv_udp_bind(Socket(), m_peer_address.addr(), 0);
        if (rc == 0) {
            // Keep the listener unconnected so another client can take over
            // after inactivity without tearing down the tunnel.
            m_client_idle_ms = idle_ms;
        }
    }
    return rc;
}

int UdpWorker::StartReceiving()
{
    if (!m_initialized) {
        return UV_EINVAL;
    }
    int size = 2 * MB;
    uv_send_buffer_size(m_uv_handle, &size);
    size = 2 * MB;
    uv_recv_buffer_size(m_uv_handle, &size);
    return uv_udp_recv_start(Socket(), UvUdpAllocReadBuffer, UdpReadEventCb);
}

void UdpWorker::CloseSocket()
{
    if (!m_initialized) {
        return;
    }
    StopTimerUv(m_uv_handle->loop);
    uv_udp_recv_stop(Socket());
    m_uv_handle->data = nullptr;
    uv_close(m_uv_handle, [](uv_handle_t* handle) { delete reinterpret_cast<uv_udp_t*>(handle); });
    m_uv_handle = nullptr;
    m_initialized = false;
}

void UdpWorker::ExpireClient(int64_t now)
{
    // The mapping owns no socket. Check expiry before either direction uses it.
    if (m_has_client && now >= m_client_deadline) {
        m_has_client = false;
        m_peer_address = Poco::Net::SocketAddress();
    }
}

int UdpWorker::Forward(MsgInfo& message)
{
    const int len = message.buffer_size;
    if (len < 0) {
        LOG_WARN("UDP receive failed: " << uv_strerror(len));
        // Some platforms stop the reader after an asynchronous socket error.
        int rc = uv_udp_recv_start(Socket(), UvUdpAllocReadBuffer, UdpReadEventCb);
        if (rc < 0 && rc != UV_EALREADY) {
            LOG_ERROR("Cannot resume UDP receive: " << uv_strerror(rc));
        }
        return len;
    }
    if (len == 0 || !message.addr || (message.events & UV_UDP_PARTIAL)) {
        return 0;
    }
    auto data = reinterpret_cast<const uint8_t*>(message.buffer);
    Poco::Net::SocketAddress sender;
    if (m_is_front) {
        if (!GetIsFormalWorker() &&
            (!PocoSocketTransfer::SockaddrToPoco(message.addr, sender) || sender != m_peer_address)) {
            return 0;
        }
        // The final punch acknowledgement may still be in the socket queue.
        if (!m_handshake.empty()) {
            if (m_handshake.size() == static_cast<size_t>(len) &&
                std::memcmp(m_handshake.data(), data, len) == 0) {
                return 0;
            }
            m_handshake.clear();
        }
        AddRecvFromFrontCount(len);
        int rc = OutputDataToBack(data, len);
        if (rc > 0) {
            AddOutputToBackCount(rc);
        }
        return rc;
    }

    if (m_client_idle_ms > 0) {
        ExpireClient(GetCurrentMs());
        if (!PocoSocketTransfer::SockaddrToPoco(message.addr, sender) ||
            (m_has_client && sender != m_peer_address)) {
            return 0;
        }
    }
    AddRecvFromBackCount(len);
    int rc = OutputDataToFront(data, len);
    if (rc > 0) {
        AddOutputToFrontCount(rc);
        if (m_client_idle_ms > 0) {
            m_peer_address = sender;
            m_has_client = true;
            m_client_deadline = GetCurrentMs() + m_client_idle_ms;
        }
    }
    return rc;
}

int32_t UdpWorker::OnRead(MsgInfo* msg_info)
{
    if (!msg_info->message_pool) {
        return Forward(*msg_info);
    }
    std::unique_ptr<MsgInfo, decltype(&MessagePool::ReleaseMsg)> msg(msg_info, MessagePool::ReleaseMsg);
    return Forward(*msg);
}

int UdpWorker::Send(const uint8_t* buffer, int32_t len)
{
    if (!m_initialized || m_commit_close_uv || !buffer || len <= 0) {
        return UV_EINVAL;
    }
    const sockaddr* dest = m_connected ? nullptr : m_peer_address.addr();
    uv_buf_t buf = uv_buf_init(reinterpret_cast<char*>(const_cast<uint8_t*>(buffer)), len);
    int rc = uv_udp_try_send(Socket(), &buf, 1, dest);
    if (rc == UV_EAGAIN) {
        // Bound both payload and request overhead under sustained pressure.
        if (uv_udp_get_send_queue_size(Socket()) + len > static_cast<size_t>(m_wait_send_byte_max) ||
            uv_udp_get_send_queue_count(Socket()) >= 4096) {
            return UV_ENOBUFS;
        }
        auto pending = std::make_unique<PendingDatagram>(buffer, len);
        rc = uv_udp_send(&pending->request, Socket(), &pending->buf, 1, dest, PendingDatagram::Complete);
        if (rc == 0) {
            pending.release();
            return len;
        }
    }
    if (rc != len) {
        LOG_WARN("UDP send failed: " << (rc < 0 ? uv_strerror(rc) : "short datagram"));
        return rc < 0 ? rc : UV_EIO;
    }
    return rc;
}

int32_t UdpWorker::InputDataFromFront(const uint8_t* buffer, int32_t len)
{
    if (m_is_front) {
        return UV_EINVAL;
    }
    if (m_client_idle_ms > 0) {
        ExpireClient(GetCurrentMs());
        if (!m_has_client) {
            return 0;
        }
    }
    int rc = Send(buffer, len);
    if (rc > 0) {
        AddRecvFromFrontCount(rc);
        if (m_has_client) {
            m_client_deadline = GetCurrentMs() + m_client_idle_ms;
        }
    }
    return rc;
}

int32_t UdpWorker::InputDataFromBack(const uint8_t* buffer, int32_t len)
{
    if (!m_is_front || !buffer || len <= 0) {
        return UV_EINVAL;
    }
    if (GetIsFormalWorker()) {
        // KCP may submit from a different worker thread. Serialize the send
        // with socket initialization and receive callbacks on the owner loop.
        {
            std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
            if (m_wait_send_byte + len > m_wait_send_byte_max || m_outgoing.size() >= 4096) {
                return UV_ENOBUFS;
            }
            m_outgoing.emplace_back(buffer, buffer + len);
            m_wait_send_byte += len;
        }
        AddWriteTask();
        return len;
    }
    int rc = Send(buffer, len);
    if (rc > 0) {
        AddRecvFromBackCount(rc);
    }
    return rc;
}

void UdpWorker::OnTaskWrite()
{
    if (!m_initialized) {
        return;
    }
    std::deque<std::vector<uint8_t>> outgoing;
    {
        std::lock_guard<std::mutex> lock(m_wait_send_msg_mutex);
        outgoing.swap(m_outgoing);
        m_wait_send_byte = 0;
    }
    for (const auto& packet : outgoing) {
        Send(packet.data(), static_cast<int32_t>(packet.size()));
    }
}

void UdpWorker::OnUpdateReadEvent(uv_loop_t* loop, bool add_read)
{
    m_read_requested = add_read;
    if (!m_initialized && !m_is_front && add_read) {
        int rc = OpenLocal(loop, false, 60000);
        if (rc != 0) {
            LOG_ERROR("UDP listen failed: " << uv_strerror(rc));
            return;
        }
    }
    if (m_initialized) {
        int rc = add_read ? StartReceiving() : uv_udp_recv_stop(Socket());
        if (rc < 0 && rc != UV_EALREADY) {
            LOG_ERROR("UDP update read failed: " << uv_strerror(rc));
        }
    }
}

void UdpWorker::OnInitUvHandleByFdEvent(uv_loop_t* loop, uv_os_sock_t fd)
{
    int rc = OpenTunnel(loop, fd, {});
    if (rc != 0) {
        LOG_ERROR("UDP open failed: " << uv_strerror(rc));
        return;
    }
    if (m_read_requested) {
        OnUpdateReadEvent(loop, true);
    }
    OnTaskWrite();
}

void UdpWorker::OnInitUvHandleByAddrEvent(uv_loop_t* loop, const Poco::Net::SocketAddress& addr)
{
    m_peer_address = addr;
    int rc = OpenLocal(loop, true, 0);
    if (rc == 0) {
        rc = StartReceiving();
    }
    if (rc != 0) {
        LOG_ERROR("UDP connect failed: " << uv_strerror(rc));
    }
}

int64_t UdpWorker::CloseNow(uv_loop_t* loop)
{
    if (!m_commit_close_uv) {
        ToCloseUv();
    }
    return 0;
}

void UdpWorker::ToCloseUv()
{
    m_commit_close_uv = true;
    RemoveUvAsyncTask();
    RemoveWorkerUvAsyncTask();
    if (m_initialized) {
        StopTimerUv(m_uv_handle->loop);
        uv_udp_recv_stop(Socket());
        uv_close(m_uv_handle, UvHandleCloseEventCb);
    }
}

int32_t UdpWorker::OnUvHandleClose(uv_handle_t* handle)
{
    RemoveUvAsyncTask();
    m_life_cycle = CLOSED;
    poco_assert(m_uv_handle == handle);
    delete Socket();
    m_uv_handle = nullptr;
    m_initialized = false;
    if (GetIsFormalWorker()) {
        m_proxy_node->ReportFormalWorkerClosed(this);
    } else {
        m_session_info->ReportWorkerClosed(this);
    }
    return 0;
}

#include "proxy_node.h"
#include "socket_util.h"
#include "udp_worker.h"

#include <algorithm>
#include <cstring>
#include <memory>

namespace {
// Without RECVMMSG the read callback finishes before the buffer is reused.
// The socket and its buffer both live through uv_close.
struct UdpSocket final : uv_udp_t
{
    UdpSocket() : uv_udp_t{} {}
    char buffer[65536];
};

void AllocateBuffer(uv_handle_t* handle, size_t, uv_buf_t* buf)
{
    auto* socket = static_cast<UdpSocket*>(reinterpret_cast<uv_udp_t*>(handle));
    *buf = uv_buf_init(socket->buffer, sizeof(socket->buffer));
}

void ReleaseSocket(uv_handle_t* handle)
{
    delete static_cast<UdpSocket*>(reinterpret_cast<uv_udp_t*>(handle));
}

bool SameEndpoint(const sockaddr* a, const sockaddr* b)
{
    if (a->sa_family != b->sa_family) {
        return false;
    }
    if (a->sa_family == AF_INET) {
        const auto* left = reinterpret_cast<const sockaddr_in*>(a);
        const auto* right = reinterpret_cast<const sockaddr_in*>(b);
        return left->sin_port == right->sin_port && left->sin_addr.s_addr == right->sin_addr.s_addr;
    }
    if (a->sa_family == AF_INET6) {
        const auto* left = reinterpret_cast<const sockaddr_in6*>(a);
        const auto* right = reinterpret_cast<const sockaddr_in6*>(b);
        return left->sin6_port == right->sin6_port && left->sin6_scope_id == right->sin6_scope_id &&
               std::memcmp(&left->sin6_addr, &right->sin6_addr, sizeof(left->sin6_addr)) == 0;
    }
    return false;
}

void RecordTraffic(UdpTrafficStats& stats, bool tx, int32_t bytes)
{
    (tx ? stats.tx_bytes : stats.rx_bytes).fetch_add(static_cast<uint64_t>(bytes), std::memory_order_relaxed);
    (tx ? stats.tx_packets : stats.rx_packets).fetch_add(1, std::memory_order_relaxed);
}

// uv_udp_send can outlive both the read buffer and the worker on shutdown.
struct PendingDatagram
{
    uv_udp_send_t        request{};
    std::vector<uint8_t> payload;
    uv_buf_t             buf;
    std::shared_ptr<UdpTrafficStats> stats;
    int32_t              payload_len = 0;
    bool                 tx = false;

    PendingDatagram(const uint8_t* data, int len) : payload(data, data + len)
    {
        if (payload.empty()) {
            payload.push_back(0); // Keep a valid base pointer for a zero-length datagram.
        }
        buf = uv_buf_init(reinterpret_cast<char*>(payload.data()), len);
        request.data = this;
    }

    static void Complete(uv_udp_send_t* req, int status)
    {
        std::unique_ptr<PendingDatagram> pending(static_cast<PendingDatagram*>(req->data));
        if (status == 0 && pending->stats) {
            RecordTraffic(*pending->stats, pending->tx, pending->payload_len);
        }
        if (status < 0 && status != UV_ECANCELED) {
            LOG_ERROR("UDP send failed: " << uv_strerror(status));
        }
    }
};
}

UdpWorker::UdpWorker(const Poco::Net::SocketAddress& peer_address) : Worker(nullptr), m_peer_address(peer_address)
{}

int32_t UdpWorker::Init(WorkerManager* worker_manager, SessionInfo* session_info)
{
    SetName("UdpWorker");
    int rc = Worker::Init(worker_manager, session_info);
    if (rc != 0) {
        return rc;
    }
    m_wait_send_byte_max = MB * 10;
    InitWriteTask(1);
    return 0;
}

int UdpWorker::InitSocket(uv_loop_t* loop)
{
    if (m_uv_handle) {
        return UV_EALREADY;
    }
    auto socket = std::make_unique<UdpSocket>();
    int rc = uv_udp_init(loop, socket.get());
    if (rc == 0) {
        m_uv_handle = reinterpret_cast<uv_handle_t*>(static_cast<uv_udp_t*>(socket.release()));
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
    m_tunnel_start_ms = uv_now(loop);
    m_can_repeat_ack = !handshake.empty();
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
    if (!m_uv_handle) {
        return UV_EINVAL;
    }
    int size = 2 * MB;
    uv_send_buffer_size(m_uv_handle, &size);
    size = 2 * MB;
    uv_recv_buffer_size(m_uv_handle, &size);
    return uv_udp_recv_start(Socket(), AllocateBuffer, OnDatagram);
}

void UdpWorker::CloseSocket()
{
    if (!m_uv_handle) {
        return;
    }
    StopTimerUv(m_uv_handle->loop);
    uv_udp_recv_stop(Socket());
    m_uv_handle->data = nullptr;
    uv_close(m_uv_handle, ReleaseSocket);
    m_uv_handle = nullptr;
}

void UdpWorker::ExpireClient(uint64_t now)
{
    // The mapping owns no socket. Check expiry before either direction uses it.
    if (m_has_client && now >= m_client_deadline) {
        m_has_client = false;
    }
}

bool UdpWorker::HandleLateHandshake(const uint8_t* data, int len)
{
    if (len != 10 || m_handshake.size() != 10) {
        return false;
    }
    const auto elapsed = uv_now(m_uv_handle->loop) - m_tunnel_start_ms;
    if (elapsed >= 3000 || std::memcmp(data, m_handshake.data(), 4) != 0) {
        return false;
    }
    const char* peer = m_handshake.data() + 4;
    const char* local = peer + 3;
    if (std::memcmp(data + 4, peer, 3) == 0 && std::memcmp(data + 7, local, 3) == 0) {
        // The two final acknowledgements can be lost together. Answer a
        // delayed retry once, before data arrives, without an echo loop.
        if (m_can_repeat_ack && elapsed >= 500) {
            m_can_repeat_ack = false;
            auto ack = m_handshake;
            std::swap_ranges(ack.begin() + 4, ack.begin() + 7, ack.begin() + 7);
            Send(reinterpret_cast<const uint8_t*>(ack.data()), len);
        }
        return true;
    }
    // Discard a late greeting or an acknowledgement reflected by older peers.
    return (std::memcmp(data + 4, peer, 3) == 0 && std::memcmp(data + 7, "000", 3) == 0) ||
           (std::memcmp(data + 4, local, 3) == 0 && std::memcmp(data + 7, peer, 3) == 0);
}

void UdpWorker::OnDatagram(uv_udp_t* handle, ssize_t nread, const uv_buf_t* buf, const sockaddr* addr, unsigned flags)
{
    auto* self = static_cast<UdpWorker*>(handle->data);
    if (!self || self->m_commit_close_uv) {
        return;
    }
    if (nread < 0) {
        // On Windows a socket error can stop reads before buffer allocation.
        LOG_WARN("UDP receive failed: " << uv_strerror(static_cast<int>(nread)));
        int rc = uv_udp_recv_start(handle, AllocateBuffer, OnDatagram);
        if (rc < 0 && rc != UV_EALREADY) {
            LOG_ERROR("Cannot resume UDP receive: " << uv_strerror(rc));
        }
        return;
    }
    // With a source address, zero bytes is a real UDP datagram.
    if (!addr || !buf || !buf->base || (flags & UV_UDP_PARTIAL)) {
        return;
    }
    MsgInfo message(self, buf->base, static_cast<int32_t>(nread), static_cast<int32_t>(buf->len));
    message.addr = addr;
    self->OnRead(&message);
}

int32_t UdpWorker::OnRead(MsgInfo* message)
{
    const int len = message->buffer_size;
    const auto* data = reinterpret_cast<const uint8_t*>(message->buffer);
    if (m_is_front) {
        if ((!GetIsFormalWorker() && !SameEndpoint(message->addr, m_peer_address.addr())) ||
            HandleLateHandshake(data, len)) {
            return 0;
        }
        m_can_repeat_ack = false;
        AddRecvFromFrontCount(len);
        const int rc = OutputDataToBack(data, len);
        if (rc == len) {
            AddOutputToBackCount(rc);
        }
        return rc;
    }

    const uint64_t now = uv_now(m_uv_handle->loop);
    if (m_client_idle_ms > 0) {
        ExpireClient(now);
        if (m_has_client && !SameEndpoint(message->addr, m_peer_address.addr())) {
            return 0;
        }
    }
    AddRecvFromBackCount(len);
    const int rc = OutputDataToFront(data, len);
    if (rc == len) {
        AddOutputToFrontCount(rc);
        if (m_client_idle_ms > 0) {
            if (!m_has_client && !PocoSocketTransfer::SockaddrToPoco(message->addr, m_peer_address)) {
                return UV_EINVAL;
            }
            m_has_client = true;
            m_client_deadline = now + m_client_idle_ms;
        }
    }
    return rc;
}

int UdpWorker::Send(const uint8_t* buffer, int32_t len, int32_t payload_len)
{
    if (!m_uv_handle || m_commit_close_uv || !buffer || len < 0) {
        return UV_EINVAL;
    }
    const sockaddr* dest = m_connected ? nullptr : m_peer_address.addr();
    uv_buf_t buf = uv_buf_init(reinterpret_cast<char*>(const_cast<uint8_t*>(buffer)), len);
    int rc = uv_udp_try_send(Socket(), &buf, 1, dest);
    if (rc == UV_EAGAIN || rc == UV_ENOBUFS) {
        // Bound both payload and request overhead under sustained pressure.
        if (uv_udp_get_send_queue_size(Socket()) + len > static_cast<size_t>(m_wait_send_byte_max) ||
            uv_udp_get_send_queue_count(Socket()) >= 4096) {
            return UV_ENOBUFS;
        }
        auto pending = std::make_unique<PendingDatagram>(buffer, len);
        if (m_stats && payload_len >= 0) {
            pending->stats = m_stats;
            pending->payload_len = payload_len;
            pending->tx = m_is_front;
        }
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
    if (m_stats && payload_len >= 0) {
        RecordTraffic(*m_stats, m_is_front, payload_len);
    }
    return rc;
}

int32_t UdpWorker::InputDataFromFront(const uint8_t* buffer, int32_t len)
{
    if (m_is_front || !m_uv_handle) {
        return UV_EINVAL;
    }
    if (m_client_idle_ms > 0) {
        ExpireClient(uv_now(m_uv_handle->loop));
        if (!m_has_client) {
            return UV_ENOTCONN;
        }
    }
    int rc = Send(buffer, len, len);
    if (rc == len) {
        AddRecvFromFrontCount(rc);
        if (m_has_client) {
            m_client_deadline = uv_now(m_uv_handle->loop) + m_client_idle_ms;
        }
    }
    return rc;
}

int32_t UdpWorker::InputDataFromBack(const uint8_t* buffer, int32_t len)
{
    if (!m_is_front || !buffer || len < 0) {
        return UV_EINVAL;
    }
    if (GetIsFormalWorker()) {
        if (len == 0) {
            return UV_EINVAL;
        }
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
    int rc = Send(buffer, len, len - m_tx_overhead);
    if (rc == len) {
        AddRecvFromBackCount(rc);
    }
    return rc;
}

void UdpWorker::OnTaskWrite()
{
    if (!m_uv_handle) {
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
    if (!m_uv_handle && !m_is_front && add_read) {
        int rc = OpenLocal(loop, false, 60000);
        if (rc != 0) {
            LOG_ERROR("UDP listen failed: " << uv_strerror(rc));
            return;
        }
    }
    if (m_uv_handle) {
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
    if (m_uv_handle) {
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
    ReleaseSocket(handle);
    m_uv_handle = nullptr;
    if (GetIsFormalWorker()) {
        m_proxy_node->ReportFormalWorkerClosed(this);
    } else {
        m_session_info->ReportWorkerClosed(this);
    }
    return 0;
}

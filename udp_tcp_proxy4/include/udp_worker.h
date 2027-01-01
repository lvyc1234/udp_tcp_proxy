#ifndef __UDP_WORKER_H__
#define __UDP_WORKER_H__

#include <Poco/Net/DatagramSocket.h>
#include <memory>
#include <vector>

#include "session_info.h"
#include "worker.h"

struct UdpTrafficStats;

class UdpWorker: public Worker
{
public:
    explicit UdpWorker(const Poco::Net::SocketAddress& peer_address);

    int32_t Init(WorkerManager* worker_manager, SessionInfo* session_info) override;

    // Called only on the owning loop. OpenTunnel takes ownership even on error.
    int  OpenTunnel(uv_loop_t* loop, uv_os_sock_t fd, const std::string& handshake);
    int  OpenLocal(uv_loop_t* loop, bool producer, int32_t idle_ms);
    int  StartReceiving();
    void CloseSocket();

    int32_t OnRead(MsgInfo* msg_info) override;
    int32_t OnWrite(MsgInfo* msg_info) override { return msg_info->status; }
    void    OnTaskWrite() override;
    int32_t OnUvHandleClose(uv_handle_t* handle) override;

    void    CloseForActive(uv_loop_t* loop) override { CloseNow(loop); }
    void    CloseForPassive(uv_loop_t* loop) override { CloseNow(loop); }
    int64_t CloseNow(uv_loop_t* loop) override;

    void OnUpdateReadEvent(uv_loop_t* loop, bool add_read) override;
    void OnInitUvHandleByFdEvent(uv_loop_t* loop, uv_os_sock_t fd) override;
    void OnInitUvHandleByAddrEvent(uv_loop_t* loop, const Poco::Net::SocketAddress& addr) override;

    int32_t InputDataFromFront(const uint8_t* buffer, int32_t len) override;
    int32_t InputDataFromBack(const uint8_t* buffer, int32_t len) override;

    void SetIsFront(bool is_front) { m_is_front = is_front; }
    bool GetIsFront() const { return m_is_front; }

    // Set once, before starting the owner loop's receive callbacks.
    void SetTrafficStats(const std::shared_ptr<UdpTrafficStats>& stats, int32_t tx_overhead = 0)
    {
        m_stats = stats;
        m_tx_overhead = tx_overhead;
    }

private:
    uv_udp_t* Socket() { return reinterpret_cast<uv_udp_t*>(m_uv_handle); }
    int  InitSocket(uv_loop_t* loop);
    // Only business datagrams supply a nonnegative payload length.
    int  Send(const uint8_t* buffer, int32_t len, int32_t payload_len = -1);
    static void OnDatagram(uv_udp_t* handle, ssize_t nread, const uv_buf_t* buf, const sockaddr* addr, unsigned flags);
    bool HandleLateHandshake(const uint8_t* data, int len);
    void ExpireClient(uint64_t now);
    void ToCloseUv() override;

    std::shared_ptr<UdpTrafficStats> m_stats;
    int32_t                  m_tx_overhead = 0;
    Poco::Net::SocketAddress m_peer_address;
    std::string              m_handshake;
    bool                     m_is_front = true;
    uint64_t                 m_tunnel_start_ms = 0;
    bool                     m_can_repeat_ack = false;
    bool                     m_connected = false;
    bool                     m_read_requested = false;
    bool                     m_has_client = false;
    int32_t                  m_client_idle_ms = 0;
    uint64_t                 m_client_deadline = 0;
    std::deque<std::vector<uint8_t>> m_outgoing;
};

#endif // __UDP_WORKER_H__

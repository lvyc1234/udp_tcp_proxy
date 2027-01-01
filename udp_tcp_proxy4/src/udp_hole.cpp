#include "udp_hole.h"
#include "logger.h"
#include <Poco/Thread.h>
#include <Poco/UUIDGenerator.h>
#include <limits>

UdpHole::UdpHole(Poco::Net::DatagramSocket* socket, const std::string& remote_ip, int32_t remote_port) :
  m_remote_addr(remote_ip, remote_port), m_udp_server(socket)
{
    m_udp_server.setCallback([this](int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote) {
        return Recv(err, buffer, len, remote);
    });
}

UdpHole::~UdpHole()
{
    m_udp_server.stop();
}

int32_t UdpHole::Star()
{
    if (m_running.exchange(true)) {
        LOG_ERROR("UdpHole::Star already running");
        return UNKOWN;
    }
    // The caller may be starting a new attempt after a non-blocking callback.
    m_udp_server.stop();
    const int64_t deadline_ms = (static_cast<int64_t>(m_max_hole_count) + 3) * m_interval_time;
    if (m_max_hole_count < 0 || m_interval_time <= 0 || deadline_ms > (std::numeric_limits<long>::max)()) {
        m_hole_state = DISCONNECTD;
        m_running = false;
        return DISCONNECTD;
    }
    try {
        m_hole_state = INIT;
        m_hole_msg   = "HOLE";
        // 000 denotes an unknown peer. Never generate it as our own ID.
        do {
            m_local_uuid = Poco::UUIDGenerator::defaultGenerator().createRandom().toString().substr(0, 3);
        } while (m_local_uuid == "000");
        m_remote_uuid          = "000";
        m_remaining_hole_count = m_max_hole_count;
        m_stop_event.reset();
        m_udp_server.setPeriodicTimeout(m_interval_time);
        m_hole_state = SEND_FIRST;
        SendHole();
        m_udp_server.start();
        if (!m_blocking) {
            return UNKOWN;
        }
        const bool finished = m_stop_event.tryWait(static_cast<long>(deadline_ms));
        // Finish receiving before the caller hands the socket to libuv.
        m_udp_server.stop();
        if (!finished) {
            m_hole_state = DISCONNECTD;
        }
    } catch (...) {
        m_udp_server.stop();
        m_hole_state = DISCONNECTD;
        m_running = false;
        throw;
    }
    const auto result = m_hole_state.load();
    m_running = false;
    return result;
}

void UdpHole::SetBlock()
{
    m_blocking = true;
}

bool UdpHole::SendHole()
{
    const std::string msg = m_hole_msg + m_local_uuid + m_remote_uuid;
    const int len = static_cast<int>(msg.size());
    return m_udp_server.send(reinterpret_cast<const uint8_t*>(msg.data()), len, m_remote_addr) == len;
}

std::string UdpHole::GetPeerHandshake() const
{
    return m_hole_msg + m_remote_uuid + m_local_uuid;
}

std::string UdpHole::HoleStateToString()
{
    if (m_hole_state == CREATE) {
        return "CREATE";
    }
    if (m_hole_state == INIT) {
        return "INIT";
    }
    if (m_hole_state == HANDSHAKEING) {
        return "HANDSHAKEING";
    }
    if (m_hole_state == HANDSHAKED) {
        return "HANDSHAKED";
    }
    if (m_hole_state == CONNECTD) {
        return "CONNECTD";
    }
    if (m_hole_state == DISCONNECTD) {
        return "DISCONNECTD";
    }
    if (m_hole_state == UNKOWN) {
        return "UNKOWN";
    }
    return std::string();
}

int32_t UdpHole::Recv(int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote)
{
    if (err) {
        LOG_ERROR("UdpHole::Recv failed, err:" << err);
        Stop();
        return 0;
    }

    if (len == 0) {
        if (m_remaining_hole_count <= 0) {
            LOG_WARN("UdpHole::Recv timeout");
            Stop();
        } else {
            --m_remaining_hole_count;
            const bool sent = SendHole();
            if (sent && m_hole_state == HANDSHAKED) {
                m_hole_state = CONNECTD;
                Stop();
            }
        }
        return 0;
    }

    if (remote != m_remote_addr || len != 10) {
        return len;
    }
    const std::string msg(buffer, len);
    if (msg.compare(0, 4, m_hole_msg) != 0
        || msg.find_first_not_of("0123456789abcdefABCDEF", 4) != std::string::npos) {
        return len;
    }
    const std::string peer = msg.substr(4, 3);
    const std::string echo = msg.substr(7, 3);
    if (echo == "000") {
        // Learn a provisional ID. Duplicate hellos wait for the next retry.
        if (m_hole_state == SEND_FIRST) {
            m_remote_uuid = peer;
            m_hole_state  = HANDSHAKEING;
            SendHole();
        } else if (m_hole_state == HANDSHAKEING) {
            m_remote_uuid = peer;
        }
    } else if (echo == m_local_uuid && m_hole_state != HANDSHAKED) {
        // This also works when the peer's initial hello was lost or reordered.
        // The peer has seen our ID. Leave subsequent application data queued.
        m_remote_uuid = peer;
        m_hole_state = HANDSHAKED;
        // An older peer may need one copy to learn our ID and one to confirm.
        const bool sent = SendHole();
        const bool repeated = SendHole();
        if (sent || repeated) {
            m_hole_state = CONNECTD;
            Stop();
        }
    }
    return len;
}

void UdpHole::Stop()
{
    m_udp_server.stop();
    if (m_hole_state != CONNECTD) {
        m_hole_state = DISCONNECTD;
    }
    if (m_blocking) {
        m_stop_event.set();
    } else {
        m_running = false;
    }
}

void UdpHole::TestCanConn(const std::string& ip, int32_t port)
{
    Poco::Net::DatagramSocket socket;
    bool                      connected = false;

    while (!connected) {
        try {
            // 创建目标地址对象
            Poco::Net::SocketAddress address(ip, port);

            // 创建 UDP 套接字并连接
            socket.connect(address);

            LOG_INFO("UdpHole::TestCanConn connect success to:" << address.toString());
            connected = true;

        } catch (Poco::Exception& exc) {
            LOG_INFO("UdpHole::TestCanConn connect fail wait 2s continue...");

            // 等待 2 秒后重试
            Poco::Thread::sleep(2000);
        }
    }
}
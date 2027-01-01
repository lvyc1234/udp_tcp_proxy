#include "udp_hole.h"
#include "logger.h"
#include <Poco/Thread.h>
#include <Poco/UUIDGenerator.h>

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
    m_udp_server.stop();
    m_hole_state           = INIT;
    m_hole_msg             = "HOLE";
    Poco::UUID uuid        = Poco::UUIDGenerator::defaultGenerator().create();
    m_local_uuid           = uuid.toString().substr(0, 3);
    m_remote_uuid          = "000";
    m_remaining_hole_count = m_max_hole_count;
    m_stop_event.reset();
    m_udp_server.setBlockingTime(m_interval_time);
    m_hole_state = SEND_FIRST;
    SendHole();
    m_udp_server.start();
    if (!m_blocking) {
        return UNKOWN;
    }
    // Traffic unrelated to this handshake must not postpone the timeout forever.
    const int64_t deadline_ms = (static_cast<int64_t>(m_max_hole_count) + 3) * m_interval_time;
    const bool finished = m_stop_event.tryWait(static_cast<long>(deadline_ms));
    // The receiver must finish before the caller hands the socket to libuv.
    m_udp_server.stop();
    if (!finished) {
        m_hole_state = DISCONNECTD;
    }
    m_running = false;
    return m_hole_state.load();
}

void UdpHole::SetBlock()
{
    m_blocking = true;
}

void UdpHole::SendHole()
{
    const std::string msg = m_hole_msg + m_local_uuid + m_remote_uuid;
    m_udp_server.send(reinterpret_cast<const uint8_t*>(msg.data()), static_cast<int>(msg.size()), m_remote_addr);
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

    do {
        if (len == 0) {
            LOG_TRACE("UdpHole::Recv timeout");
            if (m_remaining_hole_count <= 0) {
                if (m_hole_state < HANDSHAKED) {
                    LOG_WARN("UdpHole::Recv timeout stop udp server");
                } else {
                    LOG_INFO("UdpHole::Recv timeout hole success now state:" << m_hole_state);
                    SendHole();
                    m_hole_state = CONNECTD;
                }
                Stop();
                return 0;
            }
            --m_remaining_hole_count;
            break;
        }

        if (remote != m_remote_addr) {
            return len;
        }
        std::string msg(buffer, len);
        if (msg.size() != (m_hole_msg.size() + m_local_uuid.size() + m_remote_uuid.size())
            || msg.substr(0, m_hole_msg.size()) != m_hole_msg) {
            break;
        }

        if (m_hole_state == SEND_FIRST) {
            m_hole_state  = HANDSHAKEING;
            m_remote_uuid = msg.substr(m_hole_msg.size(), m_local_uuid.size());
            LOG_INFO("UdpHole::Recv now state HANDSHAKEING msg:" << msg << ", m_local_uuid:" << m_local_uuid
                                                                 << ", m_remote_uuid:" << m_remote_uuid);
            break;
        }
        if (msg != GetPeerHandshake()) {
            break;
        }
        if (m_hole_state == HANDSHAKEING) {
            m_hole_state = HANDSHAKED;
            LOG_INFO("UdpHole::Recv now state HANDSHAKED msg:" << msg << ", m_local_uuid:" << m_local_uuid
                                                               << ", m_remote_uuid:" << m_remote_uuid);
            m_remaining_hole_count = 0;
            break;
        }
        if (m_hole_state == HANDSHAKED) {
            SendHole();
            m_hole_state = CONNECTD;
            LOG_INFO("UdpHole::Recv now state CONNECTD msg:" << msg << ", m_local_uuid:" << m_local_uuid
                                                             << ", m_remote_uuid:" << m_remote_uuid);
            Stop();
            return len;
        }
    } while (0);

    SendHole();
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
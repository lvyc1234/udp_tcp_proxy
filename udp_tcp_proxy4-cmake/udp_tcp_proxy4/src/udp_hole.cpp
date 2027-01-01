#include "udp_hole.h"
#include "logger.h"
#include <Poco/Thread.h>
#include <Poco/UUIDGenerator.h>

UdpHole::UdpHole(Poco::Net::DatagramSocket* socket, const std::string& remote_ip, int32_t remote_port)
{
    m_socket      = socket;
    m_remote_addr = Poco::Net::SocketAddress(remote_ip, remote_port);
}

UdpHole::~UdpHole()
{
    if (m_running) {
        Stop();
    }
    delete m_stop_event;
    m_stop_event = nullptr;
    delete m_udp_server;
}

int32_t UdpHole::Star()
{
    if (m_running) {
        LOG_ERROR("UdpHole::Star already running");
        return UNKOWN;
    }
    m_hole_state    = INIT;
    m_hole_msg      = "HOLE";
    Poco::UUID uuid = Poco::UUIDGenerator::defaultGenerator().create();
    m_local_uuid    = std::string(uuid.toString().substr(0, 3));
    m_remote_uuid   = "000";
    m_udp_server    = new PocoUdpServer(m_socket);
    m_udp_server->setCallback([this](int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote) {
        return Recv(err, buffer, len, remote);
    });
    m_udp_server->setBlockingTime(1000);
    m_running = true;

    m_udp_server->start();
    std::string temp_send_msg = m_hole_msg + m_local_uuid + m_remote_uuid;
    m_udp_server->send((uint8_t*)temp_send_msg.c_str(), temp_send_msg.size(), m_remote_addr);
    m_hole_state = SEND_FIRST;
    if (m_stop_event) {
        m_stop_event->wait();
        m_udp_server->stop();
        return m_hole_state;
    }
    m_udp_server->stop();
    return UNKOWN;
}

void UdpHole::SetBlock()
{
    m_stop_event = new Poco::Event();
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
    if (!m_running) {
        return 0;
    }

    std::string temp_str;
    do {
        if (len == 0) {
            LOG_TRACE("UdpHole::Recv timeout");
            if (m_max_hole_count == 0) {
                if (m_hole_state < HANDSHAKED) {
                    LOG_WARN("UdpHole::Recv timeout m_max_hole_count == 0, stop udp server");
                } else {
                    LOG_INFO("UdpHole::Recv timeout hole success now state:" << m_hole_state);
                    m_hole_state = CONNECTD;
                }
                Stop();
            }
            m_max_hole_count--;
            break;
        }

        std::string msg(buffer, len);
        temp_str = m_hole_msg + m_remote_uuid + m_local_uuid;
        LOG_TRACE("UdpHole::Recv invalid msg:" << msg);
        LOG_INFO("temp UdpHole::Recv invalid msg:" << msg);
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
        if (m_hole_state == HANDSHAKEING && msg == temp_str) {
            m_hole_state = HANDSHAKED;
            LOG_INFO("UdpHole::Recv now state HANDSHAKED msg:" << msg << ", m_local_uuid:" << m_local_uuid
                                                               << ", m_remote_uuid:" << m_remote_uuid);
            m_max_hole_count = 3;
            m_max_hole_count = 0;
            break;
        }
        if (m_hole_state == HANDSHAKED && msg == temp_str) {
            m_hole_state = CONNECTD;
            LOG_INFO("UdpHole::Recv now state CONNECTD msg:" << msg << ", m_local_uuid:" << m_local_uuid
                                                             << ", m_remote_uuid:" << m_remote_uuid);
            m_udp_server->send((uint8_t*)temp_str.c_str(), temp_str.size(), m_remote_addr);
            Stop();
            return len;
        }
    } while (0);

    temp_str = m_hole_msg + m_local_uuid + m_remote_uuid;

    m_udp_server->send((uint8_t*)temp_str.c_str(), temp_str.size(), m_remote_addr);

    return len;
}

void UdpHole::Stop()
{
    m_udp_server->stop();
    if (m_hole_state != CONNECTD) {
        m_hole_state = DISCONNECTD;
    }
    if (m_stop_event) {
        m_stop_event->set();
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
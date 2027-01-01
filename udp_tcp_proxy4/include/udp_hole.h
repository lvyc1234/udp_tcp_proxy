#ifndef __UDP_HOLE_H__
#define __UDP_HOLE_H__

#include "Poco/Event.h"
#include "Poco/Net/DatagramSocket.h"
#include "Poco/Timer.h"
// #include "Poco/Net/Net.h"
// #include "Poco/Thread.h"
// #include "Poco/Net/SocketAddress.h"
// #include "Poco/Event.h"
#include "poco_udp_server.h"

class UdpHole
{
public:
    UdpHole(Poco::Net::DatagramSocket* socket, const std::string& remote_ip, int32_t remote_port);
    ~UdpHole();

    void    setMaxHoleCount(int32_t count) { m_max_hole_count = count; }
    void    SetIntervalTime(int32_t interval_time) { m_interval_time = interval_time; }
    int32_t Star();
    void    SetBlock();

    int32_t     GetHoleState() { return m_hole_state; }
    std::string HoleStateToString();
    static void TestCanConn(const std::string& ip, int32_t port);

public:
    enum HoleState
    {
        CREATE = 0,
        INIT,
        SEND_FIRST,
        HANDSHAKEING,
        HANDSHAKED,
        CONNECTD = 5,
        DISCONNECTD,
        UNKOWN
    };

private:
    int32_t                    Recv(int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote);
    void                       Stop();
    Poco::Net::DatagramSocket* m_socket = nullptr;
    Poco::Net::SocketAddress   m_remote_addr;
    PocoUdpServer*             m_udp_server = nullptr;
    Poco::Timer                m_timer;
    int32_t                    m_max_hole_count = 20;
    int32_t                    m_interval_time  = 1000;
    HoleState                  m_hole_state     = CREATE;
    std::string                m_hole_msg;
    std::string                m_local_uuid;
    std::string                m_remote_uuid;
    bool                       m_running    = false;
    Poco::Event*               m_stop_event = nullptr;
};

#endif // __UDP_HOLE_H__

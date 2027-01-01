#ifndef __STUN_CLIENT_H__
#define __STUN_CLIENT_H__

#include "poco_udp_server.h"
#include "stun_protocol.h"
#include <Poco/Timer.h>
#include <functional>
#include <list>

#include <stdint.h>

// #if defined(_WIN32)
// #include <windows.h>
// #elif defined(__APPLE__)
// #include <mach/mach_time.h>
// #else
// #include <time.h>
// #endif

#define NO_NAT 0
#define FULL_CONE_NAT 1
#define RESTRICTED_CONE_NAT 2
#define PORT_RESTRICTED_CONE_NAT 3
#define SYMMETRIC_NAT 4
#define UDP_BLOCKED 5
#define UNKNOWN_NAT 6

// 程序内时间类型默认为int64_t，单位ns。可使用以下宏辅助表示
namespace datetime
{
    const int64_t SECOND      = 1000000000LL;
    const int64_t MILLISECOND = 1000000LL;
    const int64_t MICROSECOND = 1000LL;
}; // namespace datetime

class StunClient
{
public:
    StunClient(Poco::Net::DatagramSocket* socket);
    ~StunClient();

    int Recv(int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote);

    using StunCallback = std::function<void(int32_t nat_type, std::string public_addr)>;
    void setCallback(StunCallback callback) { m_callback = callback; }

    void               Start(const std::string& remote_ip, Poco::UInt16 remote_port);
    int                send(char* buffer, int length, const Poco::Net::SocketAddress& remote);
    int                send(char* buffer, int length, const std::string& remote_addr);
    int32_t            getNatType() { return m_nat_type; }
    const std::string& getPublicAddr() { return m_public_addr; }
    bool               isFinished() { return m_finished; }

    //	static uint64_t getMonotonicTimeNs()
    //	{
    // #if defined(_WIN32)
    //		LARGE_INTEGER freq, counter;
    //		QueryPerformanceFrequency(&freq);
    //		QueryPerformanceCounter(&counter);
    //		return (uint64_t)((counter.QuadPart * 1000000000ULL) / freq.QuadPart);
    // #elif defined(__APPLE__)
    //		static mach_timebase_info_data_t timebase;
    //		if (timebase.denom == 0)
    //			mach_timebase_info(&timebase);
    //		uint64_t now = mach_absolute_time();
    //		return now * timebase.numer / timebase.denom;
    // #else
    //		struct timespec ts;
    //		clock_gettime(CLOCK_MONOTONIC_COARSE, &ts);
    //		return (uint64_t)ts.tv_sec * 1000000000ULL + ts.tv_nsec;
    // #endif
    //	}

private:
    void                       onTime();
    void                       Notify();
    int32_t                    SendBingdingReq(stun::BingdingReq& req, int32_t next_step);
    bool                       m_is_running = false;
    StunCallback               m_callback   = nullptr;
    stun::Task*                m_stun_task  = nullptr;
    PocoUdpServer*             m_udp_server = nullptr;
    std::list<uint16_t>        m_mapped_ports;
    Poco::Net::SocketAddress   m_local_addr;
    std::string                m_public_addr;
    Poco::Net::DatagramSocket* m_socket   = nullptr;
    int32_t                    m_nat_type = UNKNOWN_NAT;
    bool                       m_finished = false;
};

#endif // __STUN_CLIENT_H__

#include "stun_client.h"
#include "logger.h"
#include "poco_ip_addr_util.h"
#include <Poco/UUIDGenerator.h>
#include <chrono>

#define CHECK_NOT_NAT 1
#define CHECK_NOT_NAT_NOT_FIREWALL 2
#define CHECK_IS_FULL_CONE_NAT 3
#define CHECK_NOT_SYMMETRIC 4
#define CHECK_IS_RESTRICTED_CONE_NAT 5

static constexpr int STUN_RETRY_MS = 500;

static int64_t SteadyMillis()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

StunClient::StunClient(Poco::Net::DatagramSocket* socket) : m_local_addr(socket->address()), m_udp_server(socket)
{
    m_udp_server.setCallback([this](int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote) {
        return Recv(err, buffer, len, remote);
    });
}

StunClient::~StunClient()
{
    m_udp_server.stop();
}

void StunClient::Start(const std::string& remote_ip, Poco::UInt16 remote_port)
{
    // A retry may follow Notify() before the previous receiver has returned.
    m_udp_server.stop();
    m_finished = false;
    m_nat_type = UNKNOWN_NAT;
    m_public_addr.clear();
    m_stun_task         = std::make_unique<stun::Task>();
    m_stun_task->server = Poco::Net::SocketAddress(remote_ip, remote_port);

    m_udp_server.setBlockingTime(STUN_RETRY_MS);
    SendBindingReq(CHECK_NOT_NAT);
    if (m_stun_task) {
        m_udp_server.start();
    }
}

int StunClient::Recv(int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote)
{
    if (!m_stun_task) {
        return 0;
    }
    if (err) {
        LOG_ERROR("StunClient::Recv error err:" << err);
        if (m_public_addr.empty()) {
            m_stun_task->nat_type = UDP_BLOCKED;
        }
        Notify();
        return 0;
    }
    if (len < 20 || std::memcmp(buffer + 4, m_stun_task->transaction_id.data(), stun::TRANSACTION_ID_LEN) != 0) {
        // Timeouts must progress even if late packets keep the socket readable.
        onTime();
        return 0;
    }

    stun::BingdingResp resp;
    if (resp.ParseResp(reinterpret_cast<uint8_t*>(buffer), len) != 0) {
        onTime();
        return 0;
    }
    if (resp.resp_type == stun::BIND_ERROR_RESPONSE_MSG) {
        // A server may support Binding but reject CHANGE-REQUEST.
        Notify();
        return 0;
    }
    const auto& mapped = resp.attribute_addr.mapped_addr;
    if (!mapped.port() || mapped.host().isWildcard() || mapped.family() != m_local_addr.family()) {
        onTime();
        return 0;
    }

    auto& task = *m_stun_task;
    if (task.step == CHECK_NOT_NAT) {
        m_public_addr = mapped.toString();
        LOG_DEBUG("recv msg attribute_addr mapped_addr:"
                  << resp.attribute_addr.mapped_addr.toString()
                  << ", source_addr:" << resp.attribute_addr.source_addr.toString()
                  << ", changed_addr:" << resp.attribute_addr.changed_addr.toString());

        // A mapping-only server cannot run the optional NAT behavior tests.
        const auto& alternate = resp.attribute_addr.changed_addr;
        if (!alternate.port() || alternate.host().isWildcard() || alternate.family() != remote.family()
            || alternate == remote) {
            Notify();
            return 0;
        }
        resp.attribute_addr.source_addr = remote;
        task.attribute_addrs.push_back(resp.attribute_addr);

        bool local = m_local_addr == mapped;
        if (m_local_addr.host().isWildcard() && m_local_addr.port() == mapped.port()) {
            local = mapped.host().isLoopback();
            for (const auto& address: PocoIpUtils::getIPv4Addresses()) {
                if (address == mapped.host().toString()) {
                    local = true;
                    break;
                }
            }
        }
        SendBindingReq(local ? CHECK_NOT_NAT_NOT_FIREWALL : CHECK_IS_FULL_CONE_NAT);
    } else if (task.step == CHECK_NOT_SYMMETRIC) {
        // A port-only change also constitutes a different mapping.
        if (task.attribute_addrs.front().mapped_addr != mapped) {
            task.nat_type = SYMMETRIC_NAT;
            Notify();
        } else {
            task.server = task.attribute_addrs.front().source_addr;
            SendBindingReq(CHECK_IS_RESTRICTED_CONE_NAT);
        }
    } else {
        // An unchanged source means the server ignored CHANGE-REQUEST.
        const bool changed_ip = remote.host() != task.server.host();
        const bool changed_port = remote.port() != task.server.port();
        if (changed_port && changed_ip) {
            if (task.step == CHECK_NOT_NAT_NOT_FIREWALL) {
                task.nat_type = NO_NAT;
            } else if (task.step == CHECK_IS_FULL_CONE_NAT) {
                task.nat_type = FULL_CONE_NAT;
            }
        } else if (changed_port && task.step == CHECK_IS_RESTRICTED_CONE_NAT) {
            task.nat_type = RESTRICTED_CONE_NAT;
        }
        Notify();
    }
    return 0;
}

int StunClient::send(char* buffer, int len, const Poco::Net::SocketAddress& remote)
{
    int n = 0;
    n     = m_udp_server.send((uint8_t*)buffer, len, remote);
    return n;
}

int StunClient::send(char* buffer, int len, const std::string& remote_addr)
{
    Poco::Net::SocketAddress remote = Poco::Net::SocketAddress(remote_addr);
    int                      n      = 0;
    n                               = send(buffer, len, remote);
    return n;
}

void StunClient::onTime()
{
    auto& task = *m_stun_task;
    if (SteadyMillis() - task.last_send_time < STUN_RETRY_MS) {
        return;
    }
    if (task.retry_num == 0) {
        SendBindingReq(task.step, true);
        return;
    }
    if (task.step == CHECK_IS_FULL_CONE_NAT) {
        task.server = task.attribute_addrs.front().changed_addr;
        SendBindingReq(CHECK_NOT_SYMMETRIC);
        return;
    }
    if (task.step == CHECK_NOT_NAT) {
        task.nat_type = UDP_BLOCKED;
    } else if (task.step == CHECK_IS_RESTRICTED_CONE_NAT) {
        task.nat_type = PORT_RESTRICTED_CONE_NAT;
    }
    // Missing alternate replies leave the NAT type unknown, not the mapping.
    Notify();
}

void StunClient::Notify()
{
    m_udp_server.stop();
    m_nat_type = m_stun_task->nat_type;
    m_stun_task.reset();
    LOG_INFO("Notify nat_type:" << m_nat_type);
    if (m_callback) {
        m_callback(m_nat_type, m_public_addr);
    }
    m_finished = true;
}

void StunClient::SendBindingReq(int32_t step, bool retry)
{
    auto& task = *m_stun_task;
    if (retry) {
        ++task.retry_num;
    } else {
        task.step = step;
        task.retry_num = 0;
        task.transaction_id.resize(stun::TRANSACTION_ID_LEN);
        Poco::UUIDGenerator::defaultGenerator().createRandom().copyTo(task.transaction_id.data());
        std::memcpy(task.transaction_id.data(), stun::MAGIC_COOKIE, sizeof(stun::MAGIC_COOKIE));
    }
    const bool change_ip = step == CHECK_NOT_NAT_NOT_FIREWALL || step == CHECK_IS_FULL_CONE_NAT;
    stun::BingdingReq req(&task, change_ip, change_ip || step == CHECK_IS_RESTRICTED_CONE_NAT);
    task.last_send_time = SteadyMillis();
    if (req.BuildReq() != 0 || m_udp_server.send(req.data, req.req_len, task.server) != req.req_len) {
        LOG_ERROR("STUN binding request failed at step " << step);
        Notify();
    }
}

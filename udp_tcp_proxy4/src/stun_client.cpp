#include "stun_client.h"
#include "logger.h"
#include "poco_ip_addr_util.h"
#include <Poco/UUIDGenerator.h>

#define CHECK_FINISH 0
#define CHECK_NOT_NAT 1
#define CHECK_NOT_NAT_NOT_FIREWALL 2
#define CHECK_IS_FULL_CONE_NAT 3
#define CHECK_NOT_SYMMETRIC 4
#define CHECK_IS_RESTRICTED_CONE_NAT 5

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
    m_stun_task->step   = CHECK_NOT_NAT;
    m_stun_task->server = Poco::Net::SocketAddress(remote_ip, remote_port);

    m_udp_server.setBlockingTime(1000);
    stun::BingdingReq req(m_stun_task.get(), false, false);
    SendBingdingReq(req, m_stun_task->step);
    // Retry the same transaction before the receive callback can advance it.
    m_udp_server.send(req.data, req.req_len, m_stun_task->server);
    m_udp_server.start();
}

int StunClient::Recv(int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote)
{
    if (!m_stun_task) {
        return 0;
    }
    if (err) {
        LOG_ERROR("StunClient::Recv error err:" << err);
        m_stun_task->nat_type = UDP_BLOCKED;
        Notify();
        return 0;
    }
    if (len <= 0) {
        onTime();
        return err;
    }

    do {
        uint8_t* payload = (uint8_t*)buffer;
        {
            std::string result;

            result = stun::Bytes2HexString((uint8_t*)buffer, len);
            LOG_DEBUG("recv msg:" << result.c_str() << ", from :" << remote.toString());
        }
        if (len <= 4) {
            LOG_ERROR("recv msg len:" << len << " to loss, m_stun_task:" << m_stun_task.get());
            break;
        }
        stun::BingdingResp resp;
        err = resp.ParseResp(payload, len);
        if (err) {
            break;
        }
        if (resp.resp_type != stun::BIND_RESPONSE_MSG) {
            LOG_ERROR("resp type error type:" << resp.resp_type);
            break;
        }
        // An earlier retry may arrive after the transaction has advanced.
        if (resp.transaction_id != m_stun_task->transaction_id) {
            break;
        }
        const auto& mapped = resp.attribute_addr.mapped_addr;
        if (!mapped.port() || mapped.host().isWildcard()) {
            break;
        }

        LOG_DEBUG("recv msg attribute_addr mapped_addr:"
                  << resp.attribute_addr.mapped_addr.toString()
                  << ", source_addr:" << resp.attribute_addr.source_addr.toString()
                  << ", changed_addr:" << resp.attribute_addr.changed_addr.toString());

        // Compare endpoint values, not the addresses of two sockaddr objects.
        // Preserve CHANGED-ADDRESS when SOURCE-ADDRESS is absent.
        if (resp.attribute_addr.source_addr != remote) {
            if (resp.attribute_addr.changed_addr.port() == 0) {
                resp.attribute_addr.changed_addr = resp.attribute_addr.source_addr;
            }
            resp.attribute_addr.source_addr = remote;
        }

        m_stun_task->attribute_addrs.push_back(resp.attribute_addr);
        if (m_public_addr.empty()) {
            m_public_addr = mapped.toString();
        }

        LOG_DEBUG("OnRead step:" << m_stun_task->step);
        if (m_stun_task->step == CHECK_NOT_NAT) {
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
            const int next_step = local ? CHECK_NOT_NAT_NOT_FIREWALL : CHECK_IS_FULL_CONE_NAT;
            stun::BingdingReq req(m_stun_task.get(), true, true);
            SendBingdingReq(req, next_step);
        } else if (m_stun_task->step == CHECK_NOT_NAT_NOT_FIREWALL) {
            m_stun_task->nat_type = NO_NAT;
            Notify();
            break;
        } else if (m_stun_task->step == CHECK_IS_FULL_CONE_NAT) {
            m_stun_task->nat_type = FULL_CONE_NAT;
            Notify();
            break;
        } else if (m_stun_task->step == CHECK_NOT_SYMMETRIC) {
            // A port-only change also constitutes a different mapping.
            if (m_stun_task->attribute_addrs.front().mapped_addr != mapped) {
                m_stun_task->nat_type = SYMMETRIC_NAT;
                m_stun_task->step     = CHECK_FINISH;
                Notify();
                break;
            }

            m_stun_task->server = m_stun_task->attribute_addrs[0].source_addr;
            stun::BingdingReq req(m_stun_task.get(), false, true);
            SendBingdingReq(req, CHECK_IS_RESTRICTED_CONE_NAT);
        } else if (m_stun_task->step == CHECK_IS_RESTRICTED_CONE_NAT) {
            m_stun_task->nat_type = RESTRICTED_CONE_NAT;
            m_stun_task->step     = CHECK_FINISH;
            Notify();
            break;
        } else {
            m_stun_task->nat_type = UDP_BLOCKED;
            m_stun_task->step     = CHECK_FINISH;
            Notify();
            break;
        }

    } while (0);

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
    if (m_stun_task) {
        if (m_stun_task->nat_type != UNKNOWN_NAT) {
            Notify();
            return;
        }
        // if (m_stun_task->last_send_time + datetime::MILLISECOND * 500 >= now)
        //{
        //	//LOG_INFO("is not to time break last_send_time:" << m_stun_task->last_send_time);
        //	return;
        // }
        int32_t step = m_stun_task->step;
        LOG_DEBUG("OnTime step:" << step);
        if (step == CHECK_NOT_NAT || step == CHECK_NOT_SYMMETRIC) {
            m_stun_task->nat_type = UDP_BLOCKED;
            LOG_ERROR("CheckNatType all stun server fail");
            Notify();
            return;
        } else if (step == CHECK_NOT_NAT_NOT_FIREWALL) {
            m_stun_task->nat_type = SYMMETRIC_NAT;
            Notify();
            return;
        } else if (step == CHECK_IS_FULL_CONE_NAT) {
            if (m_stun_task->attribute_addrs.size() != 1 ||
                m_stun_task->attribute_addrs.front().changed_addr.port() == 0) {
                LOG_ERROR("STUN response has no alternate endpoint");
                Notify();
                return;
            }
            m_stun_task->server = m_stun_task->attribute_addrs[0].changed_addr;
            stun::BingdingReq req(m_stun_task.get(), false, false);
            SendBingdingReq(req, CHECK_NOT_SYMMETRIC);
        } else if (step == CHECK_IS_RESTRICTED_CONE_NAT) {
            m_stun_task->nat_type = PORT_RESTRICTED_CONE_NAT;
            Notify();
            return;
        } else {
            m_stun_task->nat_type = UDP_BLOCKED;
            Notify();
            return;
        }
    }
}

void StunClient::Notify()
{
    m_udp_server.stop();
    m_nat_type = m_stun_task->nat_type;
    m_stun_task.reset();
    LOG_INFO("Notify nat_type:" << m_nat_type);
    if (m_callback) {
        m_callback(m_nat_type, m_public_addr);
    } else {
        LOG_WARN("StunClient::Notify m_callback is null, nat_type:" << m_nat_type
                                                                    << ", public_addr:" << m_public_addr);
    }
    m_finished = true;
}

int32_t StunClient::SendBingdingReq(stun::BingdingReq& req, int32_t next_step)
{
    int32_t err = 0;
    do {
        m_stun_task->transaction_id = Poco::UUIDGenerator::defaultGenerator().createRandom().toString().substr(0, 16);
        err                         = req.BuildReq();
        if (err) {
            LOG_ERROR("BuildReq fail err:" << err);
        }
        req.task->step = next_step;
        err            = send((char*)req.data, req.req_len, m_stun_task->server);
    } while (0);
    return err;
}
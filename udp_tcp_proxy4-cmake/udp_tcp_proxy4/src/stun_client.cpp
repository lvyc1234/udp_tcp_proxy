#include "stun_client.h"
#include "logger.h"
#include <Poco/UUIDGenerator.h>

#define CHECK_FINISH 0
#define CHECK_NOT_NAT 1
#define CHECK_NOT_NAT_NOT_FIREWALL 2
#define CHECK_IS_FULL_CONE_NAT 3
#define CHECK_NOT_SYMMETRIC 4
#define CHECK_IS_RESTRICTED_CONE_NAT 5

StunClient::StunClient(Poco::Net::DatagramSocket* socket)
{
    m_socket     = socket;
    m_local_addr = m_socket->address();

    m_udp_server = new PocoUdpServer(m_socket);
    m_udp_server->setCallback([this](int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote) {
        return Recv(err, buffer, len, remote);
    });
}

StunClient::~StunClient() {}

void StunClient::Start(const std::string& remote_ip, Poco::UInt16 remote_port)
{
    stun::Task* stun_task = new stun::Task();
    stun_task->step       = CHECK_NOT_NAT;
    stun_task->server     = Poco::Net::SocketAddress(remote_ip, remote_port);
    m_stun_task           = stun_task;
    m_finished            = false;

    m_udp_server->setBlockingTime(1000);
    m_udp_server->start();

    stun::BingdingReq req(m_stun_task, false, false);
    SendBingdingReq(req, m_stun_task->step);
    SendBingdingReq(req, m_stun_task->step);
}

int StunClient::Recv(int32_t err, char* buffer, int len, const Poco::Net::SocketAddress& remote)
{
    if (err) {
        LOG_ERROR("StunClient::Recv error err:" << err);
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
        if (len <= 4 || m_stun_task == NULL) {
            LOG_ERROR("recv msg len:" << len << " to loss, m_stun_task:" << m_stun_task);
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
        if (m_mapped_ports.empty() || m_mapped_ports.back() != resp.attribute_addr.mapped_addr.port()) {
            m_mapped_ports.push_back(resp.attribute_addr.mapped_addr.port());
        }
        if (resp.transaction_id != m_stun_task->transaction_id) {
            LOG_ERROR("resp transaction_id error");
            break;
        }

        LOG_DEBUG("recv msg attribute_addr mapped_addr:"
                  << resp.attribute_addr.mapped_addr.toString()
                  << ", source_addr:" << resp.attribute_addr.source_addr.toString()
                  << ", changed_addr:" << resp.attribute_addr.changed_addr.toString());

        if (resp.attribute_addr.source_addr.addr() != remote.addr()) {
            resp.attribute_addr.changed_addr = resp.attribute_addr.source_addr;
            resp.attribute_addr.source_addr  = remote;
        }

        m_stun_task->attribute_addrs.push_back(resp.attribute_addr);
        if (m_public_addr != resp.attribute_addr.mapped_addr.toString()) {
            m_public_addr = resp.attribute_addr.mapped_addr.toString();
        }

        LOG_DEBUG("OnRead step:" << m_stun_task->step);
        if (m_stun_task->step == CHECK_NOT_NAT) {
            int32_t next_step = 0;
            if (m_local_addr.addr() == resp.attribute_addr.mapped_addr.addr()) {
                next_step = CHECK_NOT_NAT_NOT_FIREWALL;
            } else {
                next_step = CHECK_IS_FULL_CONE_NAT;
            }
            stun::BingdingReq req(m_stun_task, true, true);
            SendBingdingReq(req, next_step);
            // m_stun_task = nullptr;
        } else if (m_stun_task->step == CHECK_NOT_NAT_NOT_FIREWALL) {
            m_stun_task->nat_type = NO_NAT;
            Notify();
            break;
        } else if (m_stun_task->step == CHECK_IS_FULL_CONE_NAT) {
            m_stun_task->nat_type = FULL_CONE_NAT;
            Notify();
            break;
        } else if (m_stun_task->step == CHECK_NOT_SYMMETRIC) {
            /*auto a = m_stun_task->attribute_addrs[0].mapped_addr.addr();
            auto b = m_stun_task->attribute_addrs[0].mapped_addr.toString();
            auto c = m_stun_task->attribute_addrs[0].mapped_addr.host().addr();
            auto d = m_stun_task->attribute_addrs[0].mapped_addr.host().toString();*/
            std::string addr1 = m_stun_task->attribute_addrs[0].mapped_addr.host().toString();
            std::string addr2 = m_stun_task->attribute_addrs[1].mapped_addr.host().toString();
            if (m_stun_task->attribute_addrs[0].mapped_addr.host().toString()
                != m_stun_task->attribute_addrs[1].mapped_addr.host().toString()) {
                m_stun_task->nat_type = SYMMETRIC_NAT;
                m_stun_task->step     = CHECK_FINISH;
                Notify();
                break;
            }

            m_stun_task->server = m_stun_task->attribute_addrs[0].source_addr;
            stun::BingdingReq req(m_stun_task, false, true);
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
    n     = m_udp_server->send((uint8_t*)buffer, len, remote);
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
            if (m_stun_task->attribute_addrs.size() != 1) {
                LOG_ERROR("CHECK_IS_FULL_CONE_NAT m_stun_task->attribute_addrs.size: "
                          << (int32_t)m_stun_task->attribute_addrs.size()
                          << ", m_stun_task:" << m_stun_task->ToString().c_str());
            }
            m_stun_task->server = m_stun_task->attribute_addrs[0].changed_addr;
            stun::BingdingReq req(m_stun_task, false, false);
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
    LOG_INFO("Notify nat_type:" << m_stun_task->nat_type);
    if (m_callback) {
        m_callback(m_stun_task->nat_type, m_public_addr);
    } else {
        LOG_WARN("StunClient::Notify m_callback is null, nat_type:" << m_stun_task->nat_type
                                                                    << ", public_addr:" << m_public_addr);
    }
    m_udp_server->stop();
    m_socket   = nullptr;
    m_nat_type = m_stun_task->nat_type;
    m_finished = true;
    delete m_stun_task;
    m_stun_task = nullptr;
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
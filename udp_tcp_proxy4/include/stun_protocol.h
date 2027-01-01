#ifndef __STUN_PROTOCOL_H__
#define __STUN_PROTOCOL_H__
#include <stdint.h>
#include <iostream>
#include <string>
#include <vector>
#include <cstring>

#include <Poco/Net/IPAddress.h>
#include <Poco/Net/SocketAddress.h>

namespace stun
{
    // Older servers echo all 16 bytes. Modern STUN uses a cookie and a 12-byte ID.
    const int32_t TRANSACTION_ID_LEN = 16;
    const uint8_t MAGIC_COOKIE[] = { 0x21, 0x12, 0xa4, 0x42 };

    enum MsgType
    {
        UN_KNOWN_MSG = 0x0000,
        BIND_REQUEST_MSG = 0x0001,
        BIND_RESPONSE_MSG = 0x0101,
        BIND_ERROR_RESPONSE_MSG = 0x0111,
        SHARED_SECRET_REQUEST_MSG = 0x0002,
        SHARED_SECRET_RESPONSE_MSG = 0x0102,
        SHARED_SECRET_ERROR_RESPONSE_MSG = 0x0112
    };

    enum MsgAttributeType
    {
        MAPPED_ADDRESS = 0x0001,
        RESPONSE_ADDRESS = 0x0002,
        CHANGE_REQUEST = 0x0003,
        SOURCE_ADDRESS = 0x0004,
        CHANGED_ADDRESS = 0x0005,
        USERNAME = 0x0006,
        PASSWORD = 0x0007,
        MESSAGE_INTEGRITY = 0x0008,
        ERROR_CODE = 0x0009,
        UNKNOWN_ATTRIBUTES = 0x000a,
        REFLECTED_FROM = 0x000b,
        XOR_MAPPED_ADDRESS = 0x0020,
        RESPONSE_ORIGIN = 0x802b,
        OTHER_ADDRESS = 0x802c
    };

    // change_request
    const uint8_t DATA_CHANGE_ADDR[] = { 0x00, 0x03, 0x00, 0x04, 0x00, 0x00, 0x00, 0x04 };
    const uint8_t DATA_CHANGE_PORT[] = { 0x00, 0x03, 0x00, 0x04, 0x00, 0x00, 0x00, 0x02 };
    const uint8_t DATA_CHANGE_ADDR_PORT[] = { 0x00, 0x03, 0x00, 0x04, 0x00, 0x00, 0x00, 0x06 };
    // const uint8_t DATA_NO_CHANGE[] = { };

    enum IpType
    {
        IPV4_FAMILY = 0x01,
        IPV6_FAMILY = 0x02
    };

    // 使用 Poco::Net::SocketAddress 替代原有的 Addr 结构体
    typedef Poco::Net::SocketAddress Addr;

    struct AttributeAddr
    {
        Poco::Net::SocketAddress mapped_addr;
        Poco::Net::SocketAddress source_addr;
        Poco::Net::SocketAddress changed_addr;

        std::string ToString()
        {
            std::string str;
            str += " [mapped_addr: " + mapped_addr.toString() + ", ";
            str += "source_addr: " + source_addr.toString() + ", ";
            str += "changed_addr: " + changed_addr.toString() + "] ";
            return str;
        }
    };

    struct Task
    {
        std::string                transaction_id;
        Poco::Net::SocketAddress   server;
        int32_t                    nat_type;
        int32_t                    retry_num;
        int32_t                    step;
        int64_t                    last_send_time;
        std::vector<AttributeAddr> attribute_addrs;
        Task() : nat_type(6), retry_num(0), step(0), last_send_time(0)
        {}
        std::string ToString()
        {
            std::string str;
            str += "transaction_id: " + transaction_id + ", ";
            str += "server: " + server.toString() + ", ";
            str += "nat_type: " + std::to_string(nat_type) + ", ";
            str += "retry_num: " + std::to_string(retry_num) + ", ";
            str += "step: " + std::to_string(step) + ", ";
            str += "last_send_time: " + std::to_string(last_send_time) + ", ";
            for (int32_t i = 0; i < attribute_addrs.size(); i++)
            {
                str += "AttributeAddr[" + std::to_string(i) + "]:" + attribute_addrs[i].ToString();
            }
            return str;
        }
    };

    struct BingdingReq
    {
        Task* task;
        std::string transaction_id;
        bool        change_ip;
        bool        change_port;
        uint8_t     data[64];
        int32_t     req_len;
        BingdingReq(Task* _task, bool _change_ip, bool _change_port)
            : task(_task), change_ip(_change_ip), change_port(_change_port), req_len(0)
        {}
        int32_t BuildReq();
        int32_t ParseReq(uint8_t* data, int32_t len);
    };

    struct BingdingResp
    {
        std::string   transaction_id;
        stun::MsgType resp_type;
        AttributeAddr attribute_addr;
        uint8_t       data[128];
        int32_t       resp_len;
        BingdingResp() : resp_type(UN_KNOWN_MSG), resp_len(0)
        {}
        int32_t BuildResp();
        int32_t ParseResp(uint8_t* data, int32_t len);
    };

    enum NatPortRule
    {
        UNKNOWN_PORT_RULE = 0,
        INCREMENT,
        DECREMENT,
        RANDOM
    };

    const std::string NAT_CACHE_FILE = ".nat_type";

    std::string Bytes2HexString(uint8_t* bytes, int bytelength);

    // 辅助函数：从 SocketAddress 获取 IP 家族类型
    inline uint8_t GetIPFamily(const Poco::Net::SocketAddress& addr)
    {
        return addr.family() == Poco::Net::AddressFamily::IPv4 ? IPV4_FAMILY : IPV6_FAMILY;
    }

    // 辅助函数：获取端口号（网络字节序）
    inline uint16_t GetPort(const Poco::Net::SocketAddress& addr)
    {
        return addr.port();
    }

    // 辅助函数：获取 IP 地址的字节表示
    inline void GetIPBytes(const Poco::Net::SocketAddress& addr, uint8_t* buffer, size_t& length)
    {
        if (addr.family() == Poco::Net::AddressFamily::IPv4)
        {
            const Poco::Net::IPAddress& ip = addr.host();
            length = ip.length();
            std::memcpy(buffer, ip.addr(), length);
        }
        else if (addr.family() == Poco::Net::AddressFamily::IPv6)
        {
            const Poco::Net::IPAddress& ip = addr.host();
            length = ip.length();
            std::memcpy(buffer, ip.addr(), length);
        }
    }

} // namespace stun

#endif // __STUN_PROTOCOL_H__
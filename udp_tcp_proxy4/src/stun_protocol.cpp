#include "stun_protocol.h"
#include"logger.h"

#define EC_INVAL 22
#define RB16(x) ((uint16_t)(((const uint8_t *)(x))[0] << 8) | ((const uint8_t *)(x))[1])

int32_t stun::BingdingReq::BuildReq()
{
    int32_t err = 0;
    do
    {
        const uint8_t* req_type = nullptr;
        uint32_t       len = 0;

        data[0] = stun::BIND_REQUEST_MSG >> 8;
        data[1] = stun::BIND_REQUEST_MSG & 0xFF;
        req_len = 2;
        if (change_ip && change_port)
        {
            len = sizeof(stun::DATA_CHANGE_ADDR_PORT);
            req_type = stun::DATA_CHANGE_ADDR_PORT;
        }
        else if (change_ip)
        {
            len = sizeof(stun::DATA_CHANGE_ADDR);
            req_type = stun::DATA_CHANGE_ADDR;
        }
        else if (change_port)
        {
            len = sizeof(stun::DATA_CHANGE_PORT);
            req_type = stun::DATA_CHANGE_PORT;
        }
        else
        {
            len = 0;
        }

        data[req_len] = len >> 8;
        data[req_len + 1] = len & 0xFF;
        req_len += 2;

        memcpy(data + req_len, task->transaction_id.c_str(), TRANSACTION_ID_LEN);
        req_len += TRANSACTION_ID_LEN;

        if (len > 0)
        {
            memcpy(data + req_len, req_type, len);
        }
        req_len += len;

    } while (0);

    return err;
}

// int32_t stun::BingdingReq::ParseReq(uint8_t *data, int32_t len)
//{
//     int32_t err = 0;
//     do
//     { } while (0);
//
// }

int32_t stun::BingdingReq::ParseReq(uint8_t* data, int32_t len)
{
    int32_t err = 0;
    do
    {
        int32_t offset = 0;

        // must have at least header (type + length) + transaction ID
        if (len < 4 + TRANSACTION_ID_LEN)
        {
            LOG_ERROR("ParseReq fail len: " << len);
            err = EC_INVAL;
            break;
        }

        // message type
        uint16_t msg_type = RB16(data + offset);
        offset += 2;
        if (msg_type != BIND_REQUEST_MSG)
        {
            LOG_TRACE("ParseReq type != stun::BIND_REQUEST_MSG");
            // not a bind request, but not fatal
            break;
        }

        // message length
        uint16_t msg_len = RB16(data + offset);
        offset += 2;
        // ensure buffer matches length
        if (len != msg_len + offset + TRANSACTION_ID_LEN)
        {
            LOG_ERROR("ParseReq fail len:" << len << ", msg_len:" << msg_len << ", offset:" << offset);
            err = EC_INVAL;
            break;
        }

        // transaction ID
        transaction_id.assign(reinterpret_cast<char*>(data + offset), TRANSACTION_ID_LEN);
        offset += TRANSACTION_ID_LEN;

        // clear flags
        change_ip = false;
        change_port = false;

        // parse attributes (there may be only one CHANGE_REQUEST)
        while (offset + 4 <= len)
        {
            uint16_t attr_type = RB16(data + offset);
            offset += 2;
            uint16_t attr_len = RB16(data + offset);
            offset += 2;

            if (offset + attr_len > len)
            {
                LOG_ERROR("ParseReq attribute overrun: offset " << offset << " + len " << attr_len << " > " << len);
                err = EC_INVAL;
                break;
            }

            if (attr_type == CHANGE_REQUEST && attr_len >= 4)
            {
                // value format: 0x00 | family (1) | port hi | port lo | flags...
                // flags byte is at value[3]
                uint8_t flags = data[offset + 3];
                if (flags & 0x04)
                {
                    change_ip = true;
                }
                if (flags & 0x02)
                {
                    change_port = true;
                }
                // only one needed
                break;
            }

            offset += attr_len;
            // attr padding to 4 bytes boundary
            if (attr_len & 0x03)
            {
                offset += (4 - (attr_len & 0x03));
            }
        }

    } while (0);

    return err;
}

int32_t stun::BingdingResp::BuildResp()
{
    int32_t err = 0;
    do
    {
        // 检查地址有效性
        if (attribute_addr.mapped_addr.toString().empty() ||
            attribute_addr.source_addr.toString().empty() ||
            attribute_addr.changed_addr.toString().empty())
        {
            err = -1; // EC_INVAL
            std::cerr << "BuildResp attribute_addr invalid" << std::endl;
            break;
        }

        int32_t offset = 0;

        // -- STUN header --
        // message type
        data[offset++] = static_cast<uint8_t>(BIND_RESPONSE_MSG >> 8);
        data[offset++] = static_cast<uint8_t>(BIND_RESPONSE_MSG & 0xFF);
        // placeholder for message length
        int32_t len_pos = offset;
        offset += 2;
        // transaction ID
        memcpy(data + offset, transaction_id.c_str(), TRANSACTION_ID_LEN);
        offset += TRANSACTION_ID_LEN;

        // -- write the three address attributes in order --
        for (int i = 0; i < 3; i++)
        {
            uint16_t attr_type = 0;
            Poco::Net::SocketAddress* pAddr = nullptr;

            if (i == 0)
            {
                attr_type = MAPPED_ADDRESS;
                pAddr = &attribute_addr.mapped_addr;
            }
            else if (i == 1)
            {
                attr_type = SOURCE_ADDRESS;
                pAddr = &attribute_addr.source_addr;
            }
            else
            {
                attr_type = CHANGED_ADDRESS;
                pAddr = &attribute_addr.changed_addr;
            }

            // attribute header: type
            data[offset++] = static_cast<uint8_t>(attr_type >> 8);
            data[offset++] = static_cast<uint8_t>(attr_type & 0xFF);
            // placeholder for attr length
            int32_t attr_len_pos = offset;
            offset += 2;

            // 使用 Poco::Net::SocketAddress 处理地址
            uint8_t family = GetIPFamily(*pAddr);
            uint16_t port = GetPort(*pAddr);

            // value encoding
            if (family == IPV4_FAMILY)
            {
                // first two bytes: 0x00, family
                data[offset++] = 0x00;
                data[offset++] = IPV4_FAMILY;
                // port (网络字节序)
                data[offset++] = static_cast<uint8_t>(port >> 8);
                data[offset++] = static_cast<uint8_t>(port & 0xFF);

                // IPv4 address (4 bytes)
                size_t ipLength = 0;
                uint8_t ipBuffer[16] = { 0 };
                GetIPBytes(*pAddr, ipBuffer, ipLength);
                if (ipLength == 4) {
                    memcpy(data + offset, ipBuffer, 4);
                    offset += 4;
                }
                else {
                    std::cerr << "BuildResp IPv4 address length error" << std::endl;
                    err = -1;
                    break;
                }

                // fill in attr length = 8
                uint16_t alen = 8;
                data[attr_len_pos] = static_cast<uint8_t>(alen >> 8);
                data[attr_len_pos + 1] = static_cast<uint8_t>(alen & 0xFF);
            }
            else if (family == IPV6_FAMILY)
            {
                data[offset++] = 0x00;
                data[offset++] = IPV6_FAMILY;
                // port
                data[offset++] = static_cast<uint8_t>(port >> 8);
                data[offset++] = static_cast<uint8_t>(port & 0xFF);

                // IPv6 address (16 bytes)
                size_t ipLength = 0;
                uint8_t ipBuffer[16] = { 0 };
                GetIPBytes(*pAddr, ipBuffer, ipLength);
                if (ipLength == 16) {
                    memcpy(data + offset, ipBuffer, 16);
                    offset += 16;
                }
                else {
                    std::cerr << "BuildResp IPv6 address length error" << std::endl;
                    err = -1;
                    break;
                }

                // fill in attr length = 20
                uint16_t alen = 20;
                data[attr_len_pos] = static_cast<uint8_t>(alen >> 8);
                data[attr_len_pos + 1] = static_cast<uint8_t>(alen & 0xFF);
            }
            else
            {
                std::cerr << "BuildResp unknown address family: " << family << std::endl;
                err = -1;
                break;
            }
        }

        if (err != 0)
            break;

        // -- finalize message length --
        int32_t body_len = offset - (4 + TRANSACTION_ID_LEN);
        data[len_pos] = static_cast<uint8_t>(body_len >> 8);
        data[len_pos + 1] = static_cast<uint8_t>(body_len & 0xFF);

        resp_len = offset;

    } while (0);

    return err;
}

int32_t stun::BingdingResp::ParseResp(uint8_t* data, int32_t len)
{
    int32_t err = 0;
    do
    {
        int32_t offset = 0;
        if (len < 20)
        {
            std::cerr << "ParseResp fail len:" << len << std::endl;
            err = -1;
            break;
        }
        uint16_t type = RB16(data);
        offset += 2;
        if (type != stun::BIND_RESPONSE_MSG)
        {
            return EC_INVAL;
        }

        resp_type = (stun::MsgType)type;
        uint16_t msg_len = RB16(data + offset);
        offset += 2;

        transaction_id.assign((char*)(data + offset), TRANSACTION_ID_LEN);
        offset += TRANSACTION_ID_LEN;
        if (len != (msg_len + offset))
        {
            err = -1;
            std::cerr << "ParseResp fail len:" << len << ", msg_len:" << msg_len << ", offset:" << offset << std::endl;
            break;
        }

        while (offset < len)
        {
            if (offset + 4 > len) {
                err = -1;
                break;
            }

            uint16_t attr_type = RB16(data + offset);
            offset += 2;
            uint16_t attr_len = RB16(data + offset);
            offset += 2;

            if (offset + attr_len > len) {
                err = -1;
                break;
            }

            if (attr_type == MAPPED_ADDRESS || attr_type == SOURCE_ADDRESS || attr_type == CHANGED_ADDRESS)
            {
                if (attr_len < 4) {
                    err = -1;
                    break;
                }

                uint8_t attr_family = data[offset + 1];
                uint16_t attr_port = RB16(data + offset + 2);

                try {
                    if (attr_family == IPV4_FAMILY && attr_len == 8) {
                        // IPv4 address
                        uint32_t ipv4_addr = 0;
                        memcpy(&ipv4_addr, data + offset + 4, 4);

                        // 使用正确的构造函数创建 IPv4 地址
                        Poco::Net::IPAddress ip(&ipv4_addr, 4);
                        Poco::Net::SocketAddress addr(ip, attr_port);

                        if (attr_type == MAPPED_ADDRESS) {
                            attribute_addr.mapped_addr = addr;
                        }
                        else if (attr_type == SOURCE_ADDRESS) {
                            attribute_addr.source_addr = addr;
                        }
                        else if (attr_type == CHANGED_ADDRESS) {
                            attribute_addr.changed_addr = addr;
                        }
                    }
                    else if (attr_family == IPV6_FAMILY && attr_len == 20) {
                        // IPv6 address - 使用字节数组创建
                        uint8_t ipv6_bytes[16];
                        memcpy(ipv6_bytes, data + offset + 4, 16);

                        // 使用字节数组创建 IPv6 地址
                        Poco::Net::IPAddress ip(ipv6_bytes, 16);
                        Poco::Net::SocketAddress addr(ip, attr_port);

                        if (attr_type == MAPPED_ADDRESS) {
                            attribute_addr.mapped_addr = addr;
                        }
                        else if (attr_type == SOURCE_ADDRESS) {
                            attribute_addr.source_addr = addr;
                        }
                        else if (attr_type == CHANGED_ADDRESS) {
                            attribute_addr.changed_addr = addr;
                        }
                    }
                }
                catch (const Poco::Exception& e) {
                    std::cerr << "ParseResp Poco exception: " << e.displayText() << std::endl;
                    err = -1;
                    break;
                }
                catch (const std::exception& e) {
                    std::cerr << "ParseResp std exception: " << e.what() << std::endl;
                    err = -1;
                    break;
                }
            }

            // Attribute lengths exclude padding to the next 32-bit boundary.
            offset += (attr_len + 3) & ~3;
            if (offset > len) {
                return EC_INVAL;
            }
        }

    } while (0);
    return err;
}

std::string stun::Bytes2HexString(uint8_t* bytes, int bytelength)
{
    std::string str;
    if (bytes == nullptr || bytelength <= 0)
        return str;

    str.resize(static_cast<size_t>(bytelength) * 2);

    constexpr char hex[] = "0123456789abcdef";
    for (int i = 0; i < bytelength; ++i)
    {
        unsigned char c = static_cast<unsigned char>(bytes[i]);
        str[i * 2] = hex[(c >> 4) & 0x0F];
        str[i * 2 + 1] = hex[c & 0x0F];
    }
    return str;
}
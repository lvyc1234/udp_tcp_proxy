
#include <Poco/Exception.h>
#include <Poco/Net/DatagramSocket.h>
#include <Poco/Net/SocketAddress.h>
#include <Poco/NumberParser.h>
#include <Poco/RegularExpression.h>
#include <algorithm>
#include <cctype>
#include <iomanip>
#include <iostream>
#include <string>

#include "logger.h"
#include "poco_ip_addr_util.h"

namespace PocoIpUtils
{
    // IPv4正则表达式：匹配标准的IPv4地址格式
    const std::string IPv4_REGEX = "^((25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)\\.){3}"
                                   "(25[0-5]|2[0-4][0-9]|[01]?[0-9][0-9]?)$";

    // IPv6正则表达式：匹配各种IPv6格式
    const std::string IPv6_REGEX = "^(([0-9a-fA-F]{1,4}:){7,7}[0-9a-fA-F]{1,4}|"       // 1:2:3:4:5:6:7:8
                                   "([0-9a-fA-F]{1,4}:){1,7}:|"                        // 1::, 1:2:3:4:5:6:7::
                                   "([0-9a-fA-F]{1,4}:){1,6}:[0-9a-fA-F]{1,4}|"        // 1::8, 1:2:3:4:5:6::8
                                   "([0-9a-fA-F]{1,4}:){1,5}(:[0-9a-fA-F]{1,4}){1,2}|" // 1::7:8, 1:2:3:4:5::7:8
                                   "([0-9a-fA-F]{1,4}:){1,4}(:[0-9a-fA-F]{1,4}){1,3}|" // 1::6:7:8, 1:2:3:4::6:7:8
                                   "([0-9a-fA-F]{1,4}:){1,3}(:[0-9a-fA-F]{1,4}){1,4}|" // 1::5:6:7:8, 1:2:3::5:6:7:8
                                   "([0-9a-fA-F]{1,4}:){1,2}(:[0-9a-fA-F]{1,4}){1,5}|" // 1::4:5:6:7:8, 1:2::4:5:6:7:8
                                   "[0-9a-fA-F]{1,4}:((:[0-9a-fA-F]{1,4}){1,6})|"      // 1::3:4:5:6:7:8, 1::3:4:5:6:7:8
                                   ":((:[0-9a-fA-F]{1,4}){1,7}|:)|"                    // ::2:3:4:5:6:7:8, ::
                                   "fe80:(:[0-9a-fA-F]{0,4}){0,4}%[0-9a-zA-Z]{1,}|"    // 链路本地地址
                                   "::(ffff(:0{1,4}){0,1}:){0,1}((25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])\\.){3,3}"
                                   "(25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])|" // IPv4映射的IPv6地址
                                   "([0-9a-fA-F]{1,4}:){1,4}:((25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9])\\.){3,3}"
                                   "(25[0-5]|(2[0-4]|1{0,1}[0-9]){0,1}[0-9]))$"; // IPv4转换的IPv6地址

    std::vector<std::string> getIPv4Addresses()
    {
        std::vector<std::string> addresses;

        try {
            Poco::Net::NetworkInterface::Map interfaces = Poco::Net::NetworkInterface::map();

            for (Poco::Net::NetworkInterface::Map::const_iterator it = interfaces.begin(); it != interfaces.end();
                 ++it) {
                const Poco::Net::NetworkInterface& interface = it->second;

                // 检查接口是否启用且不是回环接口
                if (interface.isUp() && !interface.isLoopback()) {
                    Poco::Net::NetworkInterface::AddressList addrList = interface.addressList();

                    for (const auto& addr: addrList) {
                        const Poco::Net::IPAddress& ip = addr.get<Poco::Net::NetworkInterface::IP_ADDRESS>();

                        // 只获取 IPv4 地址
                        if (ip.family() == Poco::Net::IPAddress::IPv4) {
                            addresses.push_back(ip.toString());
                        }
                    }
                }
            }
        } catch (const Poco::Exception& e) {
            std::cerr << "获取 IPv4 地址时出错: " << e.displayText() << std::endl;
        }

        return addresses;
    }

    std::vector<std::string> getIPv6Addresses()
    {
        std::vector<std::string> addresses;

        try {
            Poco::Net::NetworkInterface::Map interfaces = Poco::Net::NetworkInterface::map();

            for (Poco::Net::NetworkInterface::Map::const_iterator it = interfaces.begin(); it != interfaces.end();
                 ++it) {
                const Poco::Net::NetworkInterface& interface = it->second;

                // 检查接口是否启用且不是回环接口
                if (interface.isUp() && !interface.isLoopback()) {
                    Poco::Net::NetworkInterface::AddressList addrList = interface.addressList();

                    for (const auto& addr: addrList) {
                        const Poco::Net::IPAddress& ip = addr.get<Poco::Net::NetworkInterface::IP_ADDRESS>();

                        // 只获取 IPv6 地址
                        if (ip.family() == Poco::Net::IPAddress::IPv6) {
                            addresses.push_back(ip.toString());
                        }
                    }
                }
            }
        } catch (const Poco::Exception& e) {
            std::cerr << "获取 IPv6 地址时出错: " << e.displayText() << std::endl;
        }

        return addresses;
    }

    std::vector<std::string> getAllIPAddresses()
    {
        std::vector<std::string> addresses;

        auto ipv4Addrs = getIPv4Addresses();
        auto ipv6Addrs = getIPv6Addresses();

        addresses.insert(addresses.end(), ipv4Addrs.begin(), ipv4Addrs.end());
        addresses.insert(addresses.end(), ipv6Addrs.begin(), ipv6Addrs.end());

        return addresses;
    }

    std::string getPreferredIPv4Address()
    {
        try {
            auto addresses = getIPv4Addresses();
            if (!addresses.empty()) {
                return addresses[0];
            }
        } catch (const Poco::Exception& e) {
            std::cerr << "获取首选 IPv4 地址时出错: " << e.displayText() << std::endl;
        }

        return "127.0.0.1";
    }

    std::string getPreferredIPv6Address()
    {
        try {
            auto addresses = getIPv6Addresses();
            if (!addresses.empty()) {
                return addresses[0];
            }
        } catch (const Poco::Exception& e) {
            std::cerr << "获取首选 IPv6 地址时出错: " << e.displayText() << std::endl;
        }

        return "::1";
    }

    std::string getPublicIPAddress(const std::string& dns_server, Poco::UInt16 port)
    {
        try {
            Poco::Net::DatagramSocket socket;
            // 修正：使用 Poco::Net::SocketAddress 而不是 Poco::Net::IPAddress
            Poco::Net::SocketAddress address(dns_server, port);
            socket.connect(address);
            return socket.address().host().toString();
        } catch (const Poco::Exception& e) {
            std::cerr << "获取公网 IP 地址时出错: " << e.displayText() << std::endl;
            return "";
        }
    }

    std::vector<std::string> getInterfaceIPAddresses(const std::string& interface_name, bool include_ipv4,
                                                     bool include_ipv6)
    {
        std::vector<std::string> addresses;

        try {
            Poco::Net::NetworkInterface::Map interfaces = Poco::Net::NetworkInterface::map();

            for (Poco::Net::NetworkInterface::Map::const_iterator it = interfaces.begin(); it != interfaces.end();
                 ++it) {
                const Poco::Net::NetworkInterface& interface = it->second;

                if (interface.name() == interface_name && interface.isUp()) {
                    Poco::Net::NetworkInterface::AddressList addrList = interface.addressList();

                    for (const auto& addr: addrList) {
                        const Poco::Net::IPAddress& ip = addr.get<Poco::Net::NetworkInterface::IP_ADDRESS>();

                        if ((include_ipv4 && ip.family() == Poco::Net::IPAddress::IPv4)
                            || (include_ipv6 && ip.family() == Poco::Net::IPAddress::IPv6)) {
                            addresses.push_back(ip.toString());
                        }
                    }
                    break; // 找到指定接口后退出循环
                }
            }
        } catch (const Poco::Exception& e) {
            std::cerr << "获取接口 " << interface_name << " 的 IP 地址时出错: " << e.displayText() << std::endl;
        }

        return addresses;
    }

    bool isLoopbackAddress(const std::string& ip_address)
    {
        try {
            Poco::Net::IPAddress ip(ip_address);
            return ip.isLoopback();
        } catch (const Poco::Exception& e) {
            std::cerr << "检查回环地址时出错: " << e.displayText() << std::endl;
            return false;
        }
    }

    bool isPrivateAddress(const std::string& ip_address)
    {
        try {
            Poco::Net::IPAddress ip(ip_address);

            // 手动实现私有地址检查，因为 POCO 的 Poco::Net::IPAddress 没有 isPrivate() 方法

            if (ip.isLoopback()) {
                return true;
            }

            if (ip.family() == Poco::Net::IPAddress::IPv4) {
                // IPv4 私有地址范围:
                // 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16
                const unsigned char* bytes = static_cast<const unsigned char*>(ip.addr());
                Poco::UInt32         addr  = (bytes[0] << 24) | (bytes[1] << 16) | (bytes[2] << 8) | bytes[3];

                // 10.0.0.0/8
                if ((addr & 0xFF000000) == 0x0A000000) {
                    return true;
                }

                // 172.16.0.0/12
                if ((addr & 0xFFF00000) == 0xAC100000) {
                    return true;
                }

                // 192.168.0.0/16
                if ((addr & 0xFFFF0000) == 0xC0A80000) {
                    return true;
                }

                // 169.254.0.0/16 (链路本地)
                if ((addr & 0xFFFF0000) == 0xA9FE0000) {
                    return true;
                }
            } else if (ip.family() == Poco::Net::IPAddress::IPv6) {
                // IPv6 私有地址范围:
                // fc00::/7 (唯一本地地址), fe80::/10 (链路本地地址)
                const unsigned char* bytes = static_cast<const unsigned char*>(ip.addr());

                // fc00::/7 - 前7位是 1111 110
                if (bytes[0] == 0xFC || bytes[0] == 0xFD) {
                    return true;
                }

                // fe80::/10 - 前10位是 1111 1110 10
                if (bytes[0] == 0xFE && (bytes[1] & 0xC0) == 0x80) {
                    return true;
                }
            }

            return false;
        } catch (const Poco::Exception& e) {
            std::cerr << "检查私有地址时出错: " << e.displayText() << std::endl;
            return false;
        }
    }

    Poco::Net::NetworkInterface::Map getNetworkInterfaces()
    {
        try {
            return Poco::Net::NetworkInterface::map();
        } catch (const Poco::Exception& e) {
            std::cerr << "获取网络接口时出错: " << e.displayText() << std::endl;
            return Poco::Net::NetworkInterface::Map();
        }
    }

    void printNetworkInterfaces()
    {
        try {
            Poco::Net::NetworkInterface::Map interfaces = Poco::Net::NetworkInterface::map();

            std::cout << "本机网络接口信息:" << std::endl;
            std::cout << "==========================================" << std::endl;

            for (Poco::Net::NetworkInterface::Map::const_iterator it = interfaces.begin(); it != interfaces.end();
                 ++it) {
                const Poco::Net::NetworkInterface& interface = it->second;

                std::cout << "接口名称: " << interface.name() << std::endl;
                std::cout << "显示名称: " << interface.displayName() << std::endl;
                std::cout << "MAC 地址: " << interface.macAddress() << std::endl;
                std::cout << "状态: " << (interface.isUp() ? "启用" : "禁用") << std::endl;
                std::cout << "回环: " << (interface.isLoopback() ? "是" : "否") << std::endl;
                std::cout << "点对点: " << (interface.isPointToPoint() ? "是" : "否") << std::endl;
                std::cout << "支持广播: " << (interface.supportsBroadcast() ? "是" : "否") << std::endl;
                std::cout << "支持组播: " << (interface.supportsMulticast() ? "是" : "否") << std::endl;

                Poco::Net::NetworkInterface::AddressList addrList = interface.addressList();
                std::cout << "IP 地址列表:" << std::endl;

                for (const auto& addr: addrList) {
                    const Poco::Net::IPAddress& ip = addr.get<Poco::Net::NetworkInterface::IP_ADDRESS>();
                    std::cout << "  - " << ip.toString();

                    if (ip.family() == Poco::Net::IPAddress::IPv4) {
                        std::cout << " (IPv4)";
                    } else if (ip.family() == Poco::Net::IPAddress::IPv6) {
                        std::cout << " (IPv6)";
                    }

                    if (isLoopbackAddress(ip.toString())) {
                        std::cout << " [回环]";
                    }
                    if (isPrivateAddress(ip.toString())) {
                        std::cout << " [私有]";
                    }

                    std::cout << std::endl;
                }

                std::cout << "------------------------------------------" << std::endl;
            }
        } catch (const Poco::Exception& e) {
            std::cerr << "获取网络接口信息时出错: " << e.displayText() << std::endl;
        }
    }

    bool parseIpPort(const std::string& input, std::string& ip, int& port)
    {
        ip.clear();
        port = 0;

        if (input.empty())
            return false;

        auto trim = [](std::string s) {
            // trim both ends
            s.erase(s.begin(), std::find_if(s.begin(), s.end(), [](unsigned char ch) { return !std::isspace(ch); }));
            s.erase(std::find_if(s.rbegin(), s.rend(), [](unsigned char ch) { return !std::isspace(ch); }).base(),
                    s.end());
            return s;
        };

        std::string s = trim(input);

        //  1) bracketed form: [ipv6]:port or [ipv6] (no port)
        if (!s.empty() && s.front() == '[') {
            auto pos = s.find(']');
            if (pos == std::string::npos)
                return false; // 没有闭合括号，非法
            ip = s.substr(1, pos - 1);

            // ---- strip IPv6 zone-id ----
            {
                auto p = ip.find('%');
                if (p != std::string::npos) {
                    ip = ip.substr(0, p);
                }
            }
            // ---- end strip ----

            std::string tail = s.substr(pos + 1); // 剩余部分，可能为空或 :port
            tail             = trim(tail);
            if (tail.empty()) {
                port = 0;
                // 验证 ip 格式（可选）
                try {
                    Poco::Net::SocketAddress sa(ip, 0); // port=0 仅验证地址
                } catch (Poco::Exception&) {
                    return false;
                }
                return true;
            }
            if (tail.size() >= 2 && tail[0] == ':') {
                std::string portStr = tail.substr(1);
                if (portStr.empty())
                    return false;
                // 端口必须全为数字
                if (!std::all_of(portStr.begin(), portStr.end(), ::isdigit))
                    return false;
                try {
                    int p = std::stoi(portStr);
                    if (p <= 0 || p > 65535)
                        return false;
                    port = p;
                    // 验证 ip+port 有效性
                    try {
                        Poco::Net::SocketAddress sa(ip, port);
                    } catch (Poco::Exception&) {
                        return false;
                    }
                    return true;
                } catch (...) {
                    return false;
                }
            }
            // 如果括号后不是 :port 就认为非法
            return false;
        }

        // 2) non-bracketed form
        // 尝试找到最后一个冒号
        auto lastColon = s.rfind(':');
        if (lastColon == std::string::npos) {
            // 没有冒号 -> 纯地址（可能是 ipv4 或 ipv6 无端口）
            ip   = s;
            port = 0;
            try {
                Poco::Net::SocketAddress sa(ip, 0);
            } catch (Poco::Exception&) {
                return false;
            }
            return true;
        }

        // 如果有多个冒号，很可能是 IPv6（不带方括号）
        auto firstColon = s.find(':');
        if (firstColon != lastColon) {
            // 存在多个冒号 -> 可能 IPv6，判断最后一段是否全为数字（启发式：当最后一段全数字时把它当作端口）
            std::string possiblePort = s.substr(lastColon + 1);
            bool allDigits = !possiblePort.empty() && std::all_of(possiblePort.begin(), possiblePort.end(), ::isdigit);
            if (allDigits) {
                ip = s.substr(0, lastColon);
                try {
                    int p = std::stoi(possiblePort);
                    if (p <= 0 || p > 65535)
                        return false;
                    port = p;
                    try {
                        Poco::Net::SocketAddress sa(ip, port);
                    } catch (Poco::Exception&) {
                        return false;
                    }
                    return true;
                } catch (...) {
                    return false;
                }
            } else {
                // 否则把整个字符串当作 IPv6（无端口）
                ip   = s;
                port = 0;
                try {
                    Poco::Net::SocketAddress sa(ip, 0);
                } catch (Poco::Exception&) {
                    return false;
                }
                return true;
            }
        } else {
            // 仅有一个冒号 -> 一般是 IPv4:port
            ip                  = s.substr(0, lastColon);
            std::string portStr = s.substr(lastColon + 1);
            if (portStr.empty())
                return false;
            if (!std::all_of(portStr.begin(), portStr.end(), ::isdigit))
                return false;
            try {
                int p = std::stoi(portStr);
                if (p <= 0 || p > 65535)
                    return false;
                port = p;
                try {
                    Poco::Net::SocketAddress sa(ip, port);
                } catch (Poco::Exception&) {
                    return false;
                }
                return true;
            } catch (...) {
                return false;
            }
        }
    }

    bool isIpv4(const std::string& input)
    {
        // 快速预检查
        if (!quickIpv4Check(input)) {
            return false;
        }

        try {
            // 使用SocketAddress验证IPv4+端口格式
            Poco::Net::SocketAddress socketAddr(input);
            return socketAddr.family() == Poco::Net::AddressFamily::IPv4;
        } catch (Poco::Exception&) {
            return false;
        }
    }

    bool isIpv6(const std::string& input)
    {
        // 快速预检查
        if (!quickIpv6Check(input)) {
            return false;
        }

        try {
            // 使用SocketAddress验证IPv6+端口格式
            Poco::Net::SocketAddress socketAddr(input);
            return socketAddr.family() == Poco::Net::AddressFamily::IPv6;
        } catch (Poco::Exception&) {
            return false;
        }
    }

    bool isIpv4Addr(const std::string& input)
    {
        // 快速预检查
        if (!quickIpv4Check(input)) {
            return false;
        }

        try {
            // 使用IPAddress验证纯IPv4地址（支持CIDR）
            Poco::Net::IPAddress addr(input);
            return addr.family() == Poco::Net::AddressFamily::IPv4;
        } catch (Poco::Exception&) {
            // 如果IPAddress失败，尝试正则表达式作为备选
            try {
                Poco::RegularExpression regex(IPv4_REGEX);
                return regex.match(input);
            } catch (Poco::Exception&) {
                return false;
            }
        }
    }

    bool isIpv6Addr(const std::string& input)
    {
        // 快速预检查
        if (!quickIpv6Check(input)) {
            return false;
        }

        try {
            // 使用IPAddress验证纯IPv6地址（支持CIDR）
            Poco::Net::IPAddress addr(input);
            return addr.family() == Poco::Net::AddressFamily::IPv6;
        } catch (Poco::Exception&) {
            // 如果IPAddress失败，尝试正则表达式作为备选
            try {
                Poco::RegularExpression regex(IPv6_REGEX);
                return regex.match(input);
            } catch (Poco::Exception&) {
                return false;
            }
        }
    }

    bool isValidPort(const std::string& portStr)
    {
        if (portStr.empty() || portStr.length() > 5) {
            return false;
        }

        // 检查是否全为数字
        for (char c: portStr) {
            if (!std::isdigit(c)) {
                return false;
            }
        }

        // 使用Poco的NumberParser解析端口
        int port;
        if (Poco::NumberParser::tryParse(portStr, port)) {
            return port >= 0 && port <= 65535;
        }

        return false;
    }

    bool quickIpv4Check(const std::string& input)
    {
        if (input.empty() || input.length() > 15) {
            return false;
        }

        // 检查是否包含非法字符
        if (input.find_first_of(" \t\n\r") != std::string::npos) {
            return false;
        }

        return true;
    }

    bool quickIpv6Check(const std::string& input)
    {
        if (input.empty() || input.length() > 45) { // IPv6最大长度
            return false;
        }

        // 检查是否包含非法字符（IPv6只允许十六进制字符、冒号和点）
        if (input.find_first_not_of("0123456789abcdefABCDEF:.[]") != std::string::npos) {
            return false;
        }

        return true;
    }

    bool isPublicIPv6(const std::string& input)
    {
        if (!isIpv6Addr(input)) {
            return false;
        }
        Poco::Net::IPAddress ip(input);
        if (ip.family() != Poco::Net::IPAddress::IPv6) {
            return false;
        }

        unsigned char bytes[16];
        memcpy(bytes, ip.addr(), 16);

        // 检查 2000::/3
        return (bytes[0] & 0xE0) == 0x20;
    }

    int32_t parseSocketAddress(Poco::Net::SocketAddress& addr, const std::string& ip, uint16_t port)
    {
        int32_t err = 0;
        try {
            if (ip.empty()) {
                addr = Poco::Net::SocketAddress(Poco::Net::IPAddress::wildcard(), port);
            } else {
                addr = Poco::Net::SocketAddress(ip, port);
            }
        } catch (const Poco::SyntaxException& ex) {
            err = -1;
            LOG_ERROR("parseSocketAddress error SyntaxException:" << ex.displayText());
        } catch (const Poco::Exception& ex) {
            err = -2;
            LOG_ERROR("parseSocketAddress error Poco::Exception:" << ex.displayText());
        } catch (const std::exception& ex) {
            err = -3;
            LOG_ERROR("parseSocketAddress error std::exception:" << ex.what());
        } catch (...) {
            err = -4;
            LOG_ERROR("parseSocketAddress error Unknown exception");
        }
        return err;
    }

} // namespace PocoIpUtils
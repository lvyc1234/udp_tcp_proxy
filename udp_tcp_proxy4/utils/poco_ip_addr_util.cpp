
#include <Poco/Exception.h>
#include <Poco/String.h>
#include <Poco/Net/DatagramSocket.h>
#include <Poco/Net/SocketAddress.h>
#include <iostream>
#include <string>

#include "logger.h"
#include "poco_ip_addr_util.h"

namespace PocoIpUtils
{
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
        // IPv6 的末段可能恰好是十进制数字，只有方括号外的冒号才分隔端口。
        const std::string text = Poco::trim(input);
        const auto colon = text.rfind(':');
        if (colon == std::string::npos) {
            return false;
        }
        const std::string service = Poco::trim(text.substr(colon + 1));
        if (!isValidPort(service)) {
            return false;
        }
        const int number = std::stoi(service);
        if (number == 0) {
            return false;
        }

        std::string host = Poco::trim(text.substr(0, colon));
        if (host.size() > 2 && host.front() == '[' && host.back() == ']') {
            host = Poco::trim(host.substr(1, host.size() - 2));
            // 对端的接口标识只在对端有意义。
            const auto zone = host.find('%');
            if (zone != std::string::npos) {
                if (zone + 1 == host.size() || host.find_first_of("[]:% \t\r\n", zone + 1) != std::string::npos) {
                    return false;
                }
                host.erase(zone);
            }
            if (!isIpv6Addr(host)) {
                return false;
            }
        } else if (!isIpv4Addr(host)) {
            return false;
        }
        ip   = host;
        port = number;
        return true;
    }

    bool isIpv4(const std::string& input)
    {
        std::string host;
        int         port;
        return parseIpPort(input, host, port) && host.find(':') == std::string::npos;
    }

    bool isIpv6(const std::string& input)
    {
        std::string host;
        int         port;
        return parseIpPort(input, host, port) && host.find(':') != std::string::npos;
    }

    bool isIpv4Addr(const std::string& input)
    {
        Poco::Net::IPAddress addr;
        // 部分系统接受单个整数、简写或八进制地址，代理配置使用十进制点分格式。
        return quickIpv4Check(input) && Poco::Net::IPAddress::tryParse(input, addr)
               && addr.family() == Poco::Net::IPAddress::IPv4 && addr.toString() == input;
    }

    bool isIpv6Addr(const std::string& input)
    {
        Poco::Net::IPAddress addr;
        return quickIpv6Check(input) && Poco::Net::IPAddress::tryParse(input, addr)
               && addr.family() == Poco::Net::IPAddress::IPv6;
    }

    bool isValidPort(const std::string& portStr)
    {
        return !portStr.empty() && portStr.size() <= 5 && portStr.find_first_not_of("0123456789") == std::string::npos
               && std::stoi(portStr) <= 65535;
    }

    bool quickIpv4Check(const std::string& input)
    {
        return input.size() >= 7 && input.size() <= 15 && input.find_first_not_of("0123456789.") == std::string::npos;
    }

    bool quickIpv6Check(const std::string& input)
    {
        return input.size() <= 45 && input.find(':') != std::string::npos
               && input.find_first_not_of("0123456789abcdefABCDEF:.") == std::string::npos;
    }

    bool isPublicIPv6(const std::string& input)
    {
        Poco::Net::IPAddress ip;
        return quickIpv6Check(input) && Poco::Net::IPAddress::tryParse(input, ip)
               && ip.family() == Poco::Net::IPAddress::IPv6
               && (static_cast<const unsigned char*>(ip.addr())[0] & 0xE0) == 0x20; // 2000::/3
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
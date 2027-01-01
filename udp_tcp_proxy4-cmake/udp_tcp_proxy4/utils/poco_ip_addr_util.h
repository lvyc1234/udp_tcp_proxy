#ifndef POCO_IP_ADDR_UTIL_H
#define POCO_IP_ADDR_UTIL_H

#include <Poco/Net/IPAddress.h>
#include <Poco/Net/NetworkInterface.h>
#include <Poco/Net/SocketAddress.h>
#include <string>
#include <vector>

namespace PocoIpUtils
{

    /**
     * @brief 获取本机所有 IPv4 地址
     * @return 包含所有 IPv4 地址的字符串向量
     */
    std::vector<std::string> getIPv4Addresses();

    /**
     * @brief 获取本机所有 IPv6 地址
     * @return 包含所有 IPv6 地址的字符串向量
     */
    std::vector<std::string> getIPv6Addresses();

    /**
     * @brief 获取本机所有 IP 地址（IPv4 和 IPv6）
     * @return 包含所有 IP 地址的字符串向量
     */
    std::vector<std::string> getAllIPAddresses();

    /**
     * @brief 获取本机首选 IPv4 地址（通常是非回环的第一个地址）
     * @return 首选 IPv4 地址字符串，如果获取失败返回 "127.0.0.1"
     */
    std::string getPreferredIPv4Address();

    /**
     * @brief 获取本机首选 IPv6 地址
     * @return 首选 IPv6 地址字符串，如果获取失败返回 "::1"
     */
    std::string getPreferredIPv6Address();

    /**
     * @brief 通过 UDP 套接字获取本机对外 IP 地址（适用于有公网 IP 的情况）
     * @param dns_server 用于检测的公网 DNS 服务器地址，默认为 "8.8.8.8"
     * @param port DNS 服务器端口，默认为 53
     * @return 公网 IP 地址字符串，如果获取失败返回空字符串
     */
    std::string getPublicIPAddress(const std::string& dns_server = "8.8.8.8", Poco::UInt16 port = 53);

    /**
     * @brief 获取指定网络接口的 IP 地址
     * @param interface_name 网络接口名称（如 "eth0", "wlan0" 等）
     * @param include_ipv4 是否包含 IPv4 地址
     * @param include_ipv6 是否包含 IPv6 地址
     * @return 指定接口的 IP 地址列表
     */
    std::vector<std::string> getInterfaceIPAddresses(const std::string& interface_name, bool include_ipv4 = true,
                                                     bool include_ipv6 = true);

    /**
     * @brief 检查是否为回环地址
     * @param ip_address 要检查的 IP 地址
     * @return 如果是回环地址返回 true，否则返回 false
     */
    bool isLoopbackAddress(const std::string& ip_address);

    /**
     * @brief 检查是否为私有地址（内网地址）
     * @param ip_address 要检查的 IP 地址
     * @return 如果是私有地址返回 true，否则返回 false
     */
    bool isPrivateAddress(const std::string& ip_address);

    /**
     * @brief 获取网络接口的详细信息
     * @return 包含所有网络接口详细信息的映射
     */
    Poco::Net::NetworkInterface::Map getNetworkInterfaces();

    /**
     * @brief 打印所有网络接口的详细信息到标准输出
     */
    void printNetworkInterfaces();

    /**
     * @brief 解析IP地址和端口号
     *
     * 支持格式：
     * - IPv4: "192.168.1.1:8080"
     * - IPv6: "[::1]:8080" 或 "[2001:db8::1]:8080"
     *
     * @param input 输入字符串
     * @param ip 输出的IP地址
     * @param port 输出的端口号
     * @return true 解析成功
     * @return false 解析失败
     */
    bool parseIpPort(const std::string& input, std::string& ip, int& port);

    /**
     * @brief 检查字符串是否为IPv4地址（带端口）
     *
     * 格式：xxx.xxx.xxx.xxx:port
     *
     * @param input 输入字符串
     * @return true 是有效的IPv4地址+端口
     * @return false 不是有效的IPv4地址+端口
     */
    bool isIpv4(const std::string& input);

    /**
     * @brief 检查字符串是否为IPv6地址（带端口）
     *
     * 格式：[xxxx:xxxx:...]:port
     *
     * @param input 输入字符串
     * @return true 是有效的IPv6地址+端口
     * @return false 不是有效的IPv6地址+端口
     */
    bool isIpv6(const std::string& input);

    /**
     * @brief 检查字符串是否为IPv4地址（纯地址）
     *
     * 支持格式：
     * - 标准IPv4: "192.168.1.1"
     * - CIDR表示法: "192.168.1.0/24"
     *
     * @param input 输入字符串
     * @return true 是有效的IPv4地址
     * @return false 不是有效的IPv4地址
     */
    bool isIpv4Addr(const std::string& input);

    /**
     * @brief 检查字符串是否为IPv6地址（纯地址）
     *
     * 支持格式：
     * - 标准IPv6: "::1", "2001:db8::1"
     * - CIDR表示法: "2001:db8::/32"
     *
     * @param input 输入字符串
     * @return true 是有效的IPv6地址
     * @return false 不是有效的IPv6地址
     */
    bool isIpv6Addr(const std::string& input);

    /**
     * @brief 快速端口验证
     *
     * @param portStr 端口字符串
     * @return true 端口有效
     * @return false 端口无效
     */
    bool isValidPort(const std::string& portStr);

    /**
     * @brief IPv4格式快速预检查
     *
     * @param input 输入字符串
     * @return true 可能为IPv4
     * @return false 肯定不是IPv4
     */
    bool quickIpv4Check(const std::string& input);

    /**
     * @brief IPv6格式快速预检查
     *
     * @param input 输入字符串
     * @return true 可能为IPv6
     * @return false 肯定不是IPv6
     */
    bool quickIpv6Check(const std::string& input);

    /**
     * @brief 判断是否为公网IPv6
     *
     * @param input 输入字符串
     * @return true 是
     * @return false 不是
     */
    bool isPublicIPv6(const std::string& input);

    int32_t parseSocketAddress(Poco::Net::SocketAddress& addr, const std::string& ip, uint16_t port);

} // namespace PocoIPUtils

#endif // POCO_IP_ADDR_UTIL_H
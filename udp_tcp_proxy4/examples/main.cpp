#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <csignal>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

#include <Poco/String.h>
#include <Poco/UTF8Encoding.h>

#include "crypto_util.h"
#include "logger.h"
#include "poco_http_req.h"
#include "poco_ip_addr_util.h"
#include "proxy_manager.h"
#include "stun_client.h"
#include "udp_hole.h"
#include "worker.h"
#include "worker_manager.h"

#define PRODUCER_PORT 50000
#define CONSUME_PORT 50001

constexpr auto TEST_LOOPBACK_IP = "127.0.0.1";

#if defined(_WIN32)
BOOL WINAPI ConsoleHandler(DWORD signal)
{
    if (signal == CTRL_CLOSE_EVENT || signal == CTRL_LOGOFF_EVENT || signal == CTRL_SHUTDOWN_EVENT) {
        log4cplus::Logger::shutdown();
        // 可以延迟一点点让日志系统完成写盘
        Sleep(5);
    }
    return TRUE;
}
#    include <direct.h>
#    define MKDIR(path) _mkdir(path)
#endif

#ifndef _WIN32
#    include <unistd.h>
#    define MKDIR(path) mkdir(path, 0755)
#endif

bool dirExists(const std::string& path)
{
    struct stat info;
    return (stat(path.c_str(), &info) == 0 && (info.st_mode & S_IFDIR));
}

std::string GetLogPath()
{
    std::string log_path = "../log/";

    if (!dirExists(log_path)) {
        std::string alt_path = "../../log/";
        if (dirExists(alt_path)) {
            log_path = alt_path;
        } else {
            // 都不存在则创建 ./log/
            log_path = "./log/";
            MKDIR(log_path.c_str());
        }
    }

    return log_path;
}

struct AppConfig
{
    bool is_test = true;
    // 是否为生产者;消费者访问生产者侧开启的服务地址
    bool is_producer = true;
    bool use_ipv6    = false;
    bool ipv4_lan    = false;
    // 是否双方约定秘钥种子进行秘钥生成
    bool custom_agreed_key_gen = false;

    // 配对秘钥,用于生成配对加密信息，填not则不使用
    std::string pair_key;

    // 本地打洞端口
    int local_hole_port = 0;

    std::string ipv4_addr_my = "0.0.0.0";
    std::string ipv6_addr_my;
    std::string ipv6_addr_peer;
    // ipv6地址探测api，返回当前公网ipv6地址
    std::string ipv6_addr_api;

    std::string proxy_local_ip;
    int         proxy_local_port = 0;
    std::string remote_proxy_ip;
    int         remote_proxy_port = 0;
    int         udp_client_idle_ms = 60000;

    // UDP 直通使用 -1，TCP/KCP 使用 0
    int reliable_type = 0;
    // 加密传输类型(-1:不加密;0: X25519-ECDH秘钥协商 + XChaCha20-Poly1305-IETF版 加密)
    int encrypt_type = 0;

    std::string cryptor_seed_my;
    std::string cryptor_seed_peer;

    // nat探测服务器地址
    std::string stun_addr;
};

std::string GetAbsolutePath(const std::string& rel)
{
#ifdef _WIN32
    char full[_MAX_PATH];
    if (_fullpath(full, rel.c_str(), _MAX_PATH))
        return full;
    return rel;
#else
    char full[PATH_MAX];
    if (realpath(rel.c_str(), full))
        return full;
    return rel;
#endif
}

static std::string NormalizeIPv6(std::string addr)
{
    if (addr.empty()) {
        return addr;
    }
    if (addr.size() > 2 && addr.front() == '[' && addr.back() == ']') {
        addr = addr.substr(1, addr.size() - 2);
    }
    const auto zone = addr.find('%');
    if (zone != std::string::npos && zone + 1 < addr.size()
        && addr.find_first_of("[]:% \t\r\n", zone + 1) == std::string::npos) {
        addr.erase(zone);
    }
    return PocoIpUtils::isIpv6Addr(addr) ? Poco::Net::IPAddress(addr).toString() : addr;
}

static int ParseConfigInt(const std::string& value)
{
    size_t end = 0;
    int    n   = std::stoi(value, &end);
    if (end != value.size()) {
        throw std::invalid_argument("expected an integer");
    }
    return n;
}

// ================= 配置文件读取 txt =================
bool LoadConfigFromTxt(const std::string& path, AppConfig& cfg, bool read_remote_proxy = true)
{
    std::ifstream file(path);
    if (!file.is_open()) {
        std::cerr << "open config file failed: " << path << " (absolute: " << GetAbsolutePath(path) << ")\n";
        return false;
    }

    std::string line;
    size_t      line_no = 0;
    while (std::getline(file, line)) {
        if (++line_no == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
            line.erase(0, 3); // Windows 编辑器写入的 UTF-8 BOM
        }
        const auto pos = line.find('=');
        if (pos == std::string::npos) {
            continue;
        }
        const auto key = Poco::trim(line.substr(0, pos));
        if (key.empty() || key.front() == '#') {
            continue;
        }
        const auto val = Poco::trim(line.substr(pos + 1));
        try {
            if ((key == "is_producer" || key == "use_ipv6" || key == "ipv4_lan" || key == "custom_agreed_key_gen")
                && val != "0" && val != "1") {
                throw std::invalid_argument("expected 0 or 1");
            }
            if (key == "is_producer")
                cfg.is_producer = (val == "1");
            else if (key == "pair_key")
                cfg.pair_key = val;
            else if (key == "local_hole_port")
                cfg.local_hole_port = ParseConfigInt(val);
            else if (key == "use_ipv6")
                cfg.use_ipv6 = (val == "1");
            else if (key == "ipv4_lan")
                cfg.ipv4_lan = (val == "1");
            else if (key == "ipv4_addr_my")
                cfg.ipv4_addr_my = val.empty() ? "0.0.0.0" : val;
            else if (key == "ipv6_addr_my")
                cfg.ipv6_addr_my = val;
            else if (key == "ipv6_addr_peer")
                cfg.ipv6_addr_peer = val;
            else if (key == "ipv6_addr_api")
                cfg.ipv6_addr_api = val;
            else if (key == "proxy_local_ip")
                cfg.proxy_local_ip = val;
            else if (key == "proxy_local_port")
                cfg.proxy_local_port = ParseConfigInt(val);
            else if (read_remote_proxy && key == "remote_proxy_ip")
                cfg.remote_proxy_ip = val;
            else if (read_remote_proxy && key == "remote_proxy_port")
                cfg.remote_proxy_port = ParseConfigInt(val);
            else if (key == "udp_client_idle_ms") {
                cfg.udp_client_idle_ms = ParseConfigInt(val);
                if (cfg.udp_client_idle_ms <= 0) {
                    throw std::invalid_argument("expected a positive number of milliseconds");
                }
            } else if (key == "reliable_type")
                cfg.reliable_type = ParseConfigInt(val);
            else if (key == "encrypt_type")
                cfg.encrypt_type = ParseConfigInt(val);
            else if (key == "custom_agreed_key_gen")
                cfg.custom_agreed_key_gen = (val == "1");
            else if (key == "cryptor_seed_my")
                cfg.cryptor_seed_my = val;
            else if (key == "cryptor_seed_peer")
                cfg.cryptor_seed_peer = val;
            else if (key == "stun_addr")
                cfg.stun_addr = val;

        } catch (const std::exception& e) {
            std::cerr << path << ":" << line_no << ": invalid " << key << " (" << e.what() << ")" << std::endl;
            return false;
        }
    }
    if (file.bad()) {
        std::cerr << "Cannot read config file: " << path << std::endl;
        return false;
    }
    if (cfg.use_ipv6) {
        cfg.ipv6_addr_my   = NormalizeIPv6(cfg.ipv6_addr_my);
        cfg.ipv6_addr_peer = NormalizeIPv6(cfg.ipv6_addr_peer);
    }
    return true;
}

int start_tcp2kcp2udp(int args, char* argv[])
{
#if defined(_WIN32)
    SetConsoleCtrlHandler(ConsoleHandler, TRUE);
#endif

    // ---------- 启动参数判断 ----------
    AppConfig cfg;
    if (args >= 2 && std::string(argv[1]).find(".txt") != std::string::npos) {
        cfg.is_test = false;
        if (!LoadConfigFromTxt(argv[1], cfg)) {
            return 1;
        }
    } else {
        std::ifstream file("./config.txt");
        if (file.is_open()) {
            file.close();
            cfg.is_test = false;
            if (!LoadConfigFromTxt("./config.txt", cfg)) {
                return 1;
            }
            return false;
        } else {
            cfg.is_test = true;
        }
    }
    //{
    //    cfg.is_test = false;
    //    if (!LoadConfigFromTxt("../config/61-config.txt", cfg)) {
    //        return 1;
    //    }
    //}

    bool IS_TEST = cfg.is_test;
    if (IS_TEST) {
        std::cout << "IS_TEST\n";
    }
    // 是否为生产者
    bool        is_producer     = IS_TEST ? true : cfg.is_producer;
    bool        use_ipv6        = IS_TEST ? false : cfg.use_ipv6;
    std::string ipv6_addr_api   = IS_TEST ? "http://api-ipv6.ip.sb/ip" : cfg.stun_addr;
    std::string pair_key        = IS_TEST ? "proxy_pair_key" : cfg.pair_key;
    int         local_hole_port = IS_TEST ? 0 : cfg.local_hole_port;
    int         reliable_type   = IS_TEST ? 0 : cfg.reliable_type;
    int         encrypt_type    = IS_TEST ? 0 : cfg.encrypt_type;

    std::string stun_addr_str = IS_TEST ? "111.206.174.3:3478" : cfg.stun_addr;
    // std::string stun_addr   = IS_TEST ? "49.12.125.53:3478" : cfg.stun_addr;
    // std::string stun_addr   = IS_TEST ? "195.208.107.1383:3478" : cfg.stun_addr;
    // std::string stun_addr   = IS_TEST ? "195.208.107.138:3478" : cfg.stun_addr;

    // std::cout << Poco::Net::IPAddress::wildcard().toString() << std::endl;
    // return 0;
    bool                     have_public_ipv6 = false;
    std::vector<std::string> all_addr         = PocoIpUtils::getAllIPAddresses();
    for (auto& addr: all_addr) {
        if (PocoIpUtils::isPublicIPv6(addr)) {
            std::cout << "public IPv6 address:" << addr << std::endl;
            have_public_ipv6 = true;
        }
    }
    if (!have_public_ipv6) {
        std::cout << "local no found public IPv6 address\n";
    }
    std::vector<std::string> ipv6_list = PocoIpUtils::getIPv6Addresses();
    std::set<std::string>    ipv6_set;
    for (auto addr: ipv6_list) {
        auto pos = addr.find('%');
        if (pos != std::string::npos) {
            addr = addr.substr(0, pos);
        }
        ipv6_set.insert(addr);
    }

    //// 创建服务器 socket 触发windows防火墙弹窗
    int trigger_firewall_port       = 35790;
    int trigger_firewall_port_range = 100;
    // trigger_firewall_port           = 8081;
    // trigger_firewall_port_range     = 2;
    std::string trigger_firewall_ip;
    if (use_ipv6) {
        trigger_firewall_ip = "::";
    } else {
        trigger_firewall_ip = "0.0.0.0";
    }
    Poco::Net::ServerSocket trigger_firewall_socket;
    for (int i = 0; i < trigger_firewall_port_range; i++) {
        try {
            trigger_firewall_socket.bind(Poco::Net::SocketAddress(trigger_firewall_ip, trigger_firewall_port));
            trigger_firewall_socket.listen(0); // 设置监听队列大小为0,开始监听（触发警报核心步骤）
            trigger_firewall_socket.close();
            break;
        } catch (const Poco::IOException& e) {
            if (e.displayText().find("Address already in use") != std::string::npos) {
                ++trigger_firewall_port;
            } else {
                return 1;
            }
        }
        if (i == trigger_firewall_port_range - 1) {
            std::cerr << "can not use listen " << (use_ipv6 ? "ipv6" : "ipv4")
                      << " port at:" << trigger_firewall_port - trigger_firewall_port_range << "-"
                      << trigger_firewall_port - 1 << std::endl;
            return 1;
        }
    }

    std::string log_path = "..\\log\\";
    log_path             = GetLogPath();
    LogLevel log_file_lev;
    log_file_lev = TRACE_LOG_LEVEL;
    log_file_lev = INFO_LOG_LEVEL;
    log_file_lev = DEBUG_LOG_LEVEL;
    log4cplus::Initializer initializer;
    std::string            input;

    std::cout << "Hello World!\n";
    std::cout << "stun_addr_str:" << stun_addr_str << "\n";
    // test();

    if (IS_TEST) {
        use_ipv6 = false;
        std::cout << "Enter server or client (client:0,server:1): ";
        std::getline(std::cin, input);
        if (input == "0") {
            is_producer = false;
        } else {
            is_producer = true;
        }
    }

    if (!is_producer) {
        LogHelper::Init(&LogHelper::ProxyLogger, (log_path + "proxy_0.log"), (GB), 1);
    } else {
        LogHelper::Init(&LogHelper::ProxyLogger, (log_path + "proxy_1.log"), (GB), 1);
    }
    LogHelper::SetLogLevel(&LogHelper::ProxyLogger, log_file_lev);
    LOG_INFO("Hello World!" << std::string("!"));

    if (use_ipv6) {
        if (cfg.ipv6_addr_my.empty()) {
            int32_t     res_code = 0;
            std::string resp_msg;
            res_code = PocoHttpReq::Get(ipv6_addr_api, resp_msg);
            resp_msg.erase(
                std::remove_if(resp_msg.begin(), resp_msg.end(), [](char c) { return c == '\n' || c == '\r'; }),
                resp_msg.end());
            if (res_code == 200) {
                if (!PocoIpUtils::isPublicIPv6(resp_msg)) {
                    LOG_ERROR("can not get ipv6 addr from "
                              << ipv6_addr_api << ", you need manually fill in config.txt resp_msg:" << resp_msg);
                    return 0;
                }
                cfg.ipv6_addr_my = resp_msg;
                std::cout << "priority use ipv6:" << resp_msg << "\n";
                LOG_INFO("priority use ipv6:" << resp_msg);
            } else {
                std::cout << "res_code:" << std::to_string(res_code) << "\n";
                LOG_ERROR("res_code:" << res_code);
                return 0;
            }
        } else {
            if (!PocoIpUtils::isIpv6Addr(cfg.ipv6_addr_my)) {
                std::cout << "ipv6_addr_my is invail ipv6_addr_my:" << cfg.ipv6_addr_my << "\n";
                LOG_ERROR("ipv6_addr_my is invail ipv6_addr_my:" << cfg.ipv6_addr_my);
                return 0;
            }
        }
    }

    int udp_bind_port = 0;

    Poco::Net::DatagramSocket* socket = nullptr;

    std::string local_hole_addr_str;
    std::string local_hole_ip;
    int32_t     loacl_hole_port = 0;

    if (IS_TEST) {
        std::string temp_local_ip;
        uint16_t    temp_local_port = 0;
        if (is_producer) {
            temp_local_port = PRODUCER_PORT;
        } else {
            temp_local_port = CONSUME_PORT;
        }
        if (use_ipv6) {
            temp_local_ip = "";
        } else {
            temp_local_ip = TEST_LOOPBACK_IP;
        }
        local_hole_addr_str = temp_local_ip + ":" + std::to_string(temp_local_port);
        local_hole_ip       = temp_local_ip;
        loacl_hole_port     = temp_local_port;
        udp_bind_port       = loacl_hole_port;
    } else {
        udp_bind_port = local_hole_port;
    }

    if (use_ipv6) {
        if (socket) {
            socket->close();
            delete socket;
            socket = nullptr;
        }
        if (ipv6_set.count(cfg.ipv6_addr_my) == 0) {
            std::cerr << "ipv6_addr_my not in local ipv6 list, ipv6_addr_my:" << cfg.ipv6_addr_my << std::endl;
            LOG_INFO("ipv6_addr_my not in local ipv6 list, ipv6_addr_my:" << cfg.ipv6_addr_my);
            return 1;
        }
        socket = new Poco::Net::DatagramSocket();
        try {
            // 绑定 IPv6 通配地址（相当于 “任意网卡、任意 IPv6 地址”）
            // socket->bind(Poco::Net::SocketAddress("::", udp_bind_port), false);
            socket->bind(Poco::Net::SocketAddress(cfg.ipv6_addr_my, udp_bind_port), false);
            std::cerr << "bind local ipv6 udp port :" << socket->address().port() << std::endl;
            LOG_INFO("bind local ipv6 udp port:" << socket->address().port());
        } catch (Poco::Exception& exc) {
            std::cerr << "socket bind ipv6 fail, exception: " << exc.displayText() << std::endl;
            return 1;
        }
        // 设置接收缓冲区大小
        int bufsize = 4 * 1024 * 1024; // 4MB
        socket->setReceiveBufferSize(bufsize);
        local_hole_ip   = socket->address().host().toString();
        loacl_hole_port = socket->address().port();
        std::cerr << "local addr:" << socket->address().toString() << std::endl;
        LOG_INFO("local addr:" << socket->address().toString());
    }

    if (!use_ipv6) {
        socket = new Poco::Net::DatagramSocket();
        try {
            // socket->bind(Poco::Net::SocketAddress("0.0.0.0", 0), false);
            socket->bind(Poco::Net::SocketAddress("0.0.0.0", udp_bind_port), false);
            std::cerr << "bind local ipv4 udp port :" << socket->address().port() << std::endl;
            LOG_INFO("bind local ipv4 udp port:" << socket->address().port());
        } catch (Poco::Exception& exc) {
            std::cerr << "socket bind ipv4 fail, exception: " << exc.displayText() << std::endl;
            return 1;
        }
        int bufsize = 4 * 1024 * 1024; // 4MB
        socket->setReceiveBufferSize(bufsize);

        if (!IS_TEST) {
            int32_t    nat_type = UNKNOWN_NAT;
            StunClient stun1(socket);
            int        stun_cont = 3;
            for (int i = 0; i < stun_cont; i++) {
                Poco::Net::SocketAddress stun_addr(stun_addr_str);
                stun1.Start(stun_addr.host().toString(), stun_addr.port());
                while (stun1.isFinished() == false) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1000));
                }

                if (stun1.getNatType() < UDP_BLOCKED) {
                    nat_type            = stun1.getNatType();
                    local_hole_addr_str = stun1.getPublicAddr();
                    size_t pos          = local_hole_addr_str.find(':');
                    if (pos != std::string::npos) {
                        local_hole_ip        = local_hole_addr_str.substr(0, pos);
                        std::string port_str = local_hole_addr_str.substr(pos + 1);
                        try {
                            loacl_hole_port = std::stoi(port_str);
                        } catch (...) {
                            std::cerr << "Invalid port:" << port_str << " number, nat_type:" << nat_type << std::endl;
                            return 1;
                        }
                    } else {
                        std::cerr << "Invalid local_hole_addr_str:" << local_hole_addr_str
                                  << " format! Use IP:port, nat_type:" << nat_type << std::endl;
                        return 1;
                    }
                    break;
                }
                nat_type = stun1.getNatType();
                std::cerr << "stun fail nat_type:" << nat_type << ", continue stun" << std::endl;
            }
            nat_type = stun1.getNatType();
            if (nat_type >= UDP_BLOCKED) {
                std::cerr << "stun fail count:" << stun_cont << ", exit" << std::endl;
                return -1;
            }

            std::cout << "local_hole_addr_str:" << local_hole_addr_str << ", nat_type:" << nat_type << std::endl;
        }
    }

    Poco::Net::SocketAddress local_hole_addr = Poco::Net::SocketAddress(local_hole_ip, loacl_hole_port);
    local_hole_addr_str                      = local_hole_addr.toString();

    ProxyInfo proxy_info(ProxyNode::ProxyType::TCP_KCP_UDP, is_producer, socket);
    proxy_info.local_hole_addr_str = local_hole_addr.toString();
    proxy_info.reliable_type       = reliable_type;
    proxy_info.encrypt_type        = encrypt_type;
    if (cfg.custom_agreed_key_gen) {
        proxy_info.cryptor_seed_my   = cfg.cryptor_seed_my;
        proxy_info.cryptor_seed_peer = cfg.cryptor_seed_peer;
    }
    if (IS_TEST) {
        if (is_producer) {
            proxy_info.proxy_local_ip    = "127.0.0.1";
            proxy_info.proxy_local_port  = 8081;
            proxy_info.remote_proxy_ip   = TEST_LOOPBACK_IP;
            proxy_info.remote_proxy_port = 4567;
        } else {
            proxy_info.proxy_local_ip    = "0.0.0.0";
            proxy_info.proxy_local_port  = 4567;
            proxy_info.remote_proxy_ip   = TEST_LOOPBACK_IP;
            proxy_info.remote_proxy_port = 8081;
        }
    } else {
        proxy_info.proxy_local_ip    = cfg.proxy_local_ip;
        proxy_info.proxy_local_port  = cfg.proxy_local_port;
        proxy_info.remote_proxy_ip   = cfg.remote_proxy_ip;
        proxy_info.remote_proxy_port = cfg.remote_proxy_port;
    }
    std::string local_proxy_info_str = ProxyInfo::Encode(proxy_info);
    // std::cout << "local_proxy_info_str: " << std::endl << local_proxy_info_str << std::endl;
    std::string local_proxy_info_str_crypt =
        CryptoUtil::Encrypt(CryptoUtil::GenerateDeterministicHash(pair_key), local_proxy_info_str);
    // std::cout << "local_proxy_info_str_crypt: " << std::endl << local_proxy_info_str_crypt << std::endl;
    //  std::string temp111 = CryptoUtil::Decrypt(CryptoUtil::GenerateDeterministicHash(pair_key),
    //  local_proxy_info_str_crypt);
    std::string local_proxy_info_str_crypt_hex =
        CryptoUtil::Bytes2HexString(local_proxy_info_str_crypt.c_str(), local_proxy_info_str_crypt.size());
    // 使用 std::remove_if 去除所有空格字符
    local_proxy_info_str_crypt_hex.erase(
        std::remove_if(local_proxy_info_str_crypt_hex.begin(), local_proxy_info_str_crypt_hex.end(),
                       [](char c) { return std::isspace(static_cast<unsigned char>(c)); }),
        local_proxy_info_str_crypt_hex.end());
    std::cout << "you environment information ciphertext (below the begin and end):" << std::endl;
    std::cout << "begin" << std::endl;
    std::cout << local_proxy_info_str_crypt_hex << std::endl;
    std::cout << "end" << std::endl;
    // std::string local_proxy_info_str_crypt2 = CryptoUtil::HexString2Bytes(local_proxy_info_str_crypt_hex);
    // if (local_proxy_info_str_crypt == local_proxy_info_str_crypt2) {
    //     std::cout << "local_proxy_info_str_crypt == local_proxy_info_str_crypt2" << std::endl;
    // }

    std::string remote_hole_ip;
    int         remote_hole_port = 0;
    if (IS_TEST) {
        std::string temp_local_ip;
        uint16_t    temp_local_port = 0;
        std::string temp_remote_ip;
        uint16_t    temp_remote_port = 0;
        if (is_producer) {
            temp_local_port  = PRODUCER_PORT;
            temp_remote_port = CONSUME_PORT;
        } else {
            temp_local_port  = CONSUME_PORT;
            temp_remote_port = PRODUCER_PORT;
        }
        if (use_ipv6) {
            temp_local_ip  = "";
            temp_remote_ip = "";
        } else {
            temp_local_ip  = TEST_LOOPBACK_IP;
            temp_remote_ip = TEST_LOOPBACK_IP;
        }
        local_hole_addr_str = temp_local_ip + ":" + std::to_string(temp_local_port);
        remote_hole_ip      = temp_remote_ip;
        remote_hole_port    = temp_remote_port;
    } else {
        if (pair_key != "not") {

            std::string remote_proxy_info_str_crypt_hex;
            std::cout << "Enter remote environment information ciphertext: ";
            std::getline(std::cin, remote_proxy_info_str_crypt_hex);
            std::string remote_proxy_info_str_crypt = CryptoUtil::HexString2Bytes(remote_proxy_info_str_crypt_hex);
            std::string remote_proxy_info_str =
                CryptoUtil::Decrypt(CryptoUtil::GenerateDeterministicHash(pair_key), remote_proxy_info_str_crypt);
            ProxyInfo   remote_proxy_info = ProxyInfo::Decode(remote_proxy_info_str);
            std::string pair_info         = proxy_info.IsPair(remote_proxy_info);
            if (!pair_info.empty()) {
                std::cerr << pair_info << "pair" << std::endl;
                std::cerr << "proxy_info:" << std::endl;
                std::cerr << proxy_info.ToString() << std::endl;
                std::cerr << std::endl;
                std::cerr << "remote_proxy_info:" << std::endl;
                std::cerr << remote_proxy_info.ToString() << std::endl;
                LOG_ERROR(pair_info << "pair"
                                    << ", proxy_info:" << proxy_info.ToString()
                                    << ", remote_proxy_info:" << remote_proxy_info.ToString());
                return 1;
            }
            if (!PocoIpUtils::parseIpPort(remote_proxy_info.local_hole_addr_str, remote_hole_ip, remote_hole_port)) {
                std::cerr << "parse ip port fail!" << std::endl;
                std::cerr << "proxy_info:" << std::endl;
                std::cerr << proxy_info.ToString() << std::endl;
                std::cerr << std::endl;
                std::cerr << "remote_proxy_info:" << std::endl;
                std::cerr << remote_proxy_info.ToString() << std::endl;
                LOG_ERROR("parse ip port fail"
                          << ", proxy_info:" << proxy_info.ToString()
                          << ", remote_proxy_info:" << remote_proxy_info.ToString());
                return 1;
            }
            if (use_ipv6 && !PocoIpUtils::isIpv6Addr(remote_hole_ip)) {
                std::cerr << "ip port is not ipv6" << std::endl;
                std::cerr << "proxy_info:" << std::endl;
                std::cerr << proxy_info.ToString() << std::endl;
                std::cerr << std::endl;
                std::cerr << "remote_proxy_info:" << std::endl;
                std::cerr << remote_proxy_info.ToString() << std::endl;
                LOG_ERROR("ip port is not ipv6"
                          << ", proxy_info:" << proxy_info.ToString()
                          << ", remote_proxy_info:" << remote_proxy_info.ToString());
                return 1;
            }
        } else {
            std::cout << "Enter remote hole_addr:";
            std::getline(std::cin, input);
            if (!PocoIpUtils::parseIpPort(input, remote_hole_ip, remote_hole_port)) {
                std::cerr << "parse ip port fail!" << std::endl;
                LOG_INFO("parse ip port fail!");
                return 1;
            }
            if (use_ipv6 && !PocoIpUtils::isIpv6Addr(remote_hole_ip)) {
                std::cerr << "ip port is not ipv6" << std::endl;
                LOG_INFO("ip port is not ipv6");
                return 1;
            }
        }
    }

    if (local_hole_addr_str.empty()) {
        std::cerr << "local_hole_addr_str is empty!" << std::endl;
        LOG_INFO("local_hole_addr_str is empty!");
        return 1;
    }

    socket->setBlocking(false);
    socket->setSendBufferSize(1024 * 1024 * 2);
    socket->setReceiveBufferSize(1024 * 1024 * 2);
    std::cerr << "socket getBlocking:" << socket->getBlocking() << std::endl;
    UdpHole udp_hole(socket, remote_hole_ip, remote_hole_port);
    udp_hole.SetBlock();

    Poco::Net::DatagramSocket tmp;
    Poco::Net::SocketAddress  remote_hole_addr = Poco::Net::SocketAddress(remote_hole_ip, remote_hole_port);
    tmp.connect(remote_hole_addr);
    std::string from_addr = tmp.address().host().toString();
    tmp.close();
    std::cerr << "will send hole msg from:" << from_addr << ", to:" << remote_hole_addr.toString() << std::endl;
    LOG_INFO("will send hole msg from:" << from_addr << ", to:" << remote_hole_addr.toString());

    proxy_info.remote_hole_addr_str = remote_hole_addr.toString();

    std::cerr << "waiting hole......" << std::endl;
    LOG_INFO("waiting hole......");
    int32_t hole_state = udp_hole.Star();
    if (hole_state != UdpHole::CONNECTD) {
        std::cerr << "hole fail hole_state:" << udp_hole.HoleStateToString() << std::endl;
        return 1;
    }
    std::cerr << "hole success!" << std::endl;
    LOG_INFO("hole success!");

    int32_t max_thread_count = Poco::Environment::processorCount();
    int32_t cpu_begin_index  = 0;
    if (!is_producer) {
        cpu_begin_index += max_thread_count / 2;
    }
    ProxyManager proxy_manager;
    proxy_manager.Init(cpu_begin_index++);
    proxy_manager.AddAsyncWorkerManager(++cpu_begin_index % max_thread_count);
    proxy_manager.AddAsyncWorkerManager(++cpu_begin_index % max_thread_count);
    proxy_manager.AddAsyncWorkerManager(++cpu_begin_index % max_thread_count);

    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    proxy_manager.AddProxyNode(&proxy_info);

    if (is_producer) {
        std::cerr << "AddProxyNode success peer can visit you addr:" << proxy_info.proxy_local_ip << ":"
                  << std::to_string(proxy_info.proxy_local_port) << std::endl;
        LOG_INFO("AddProxyNode success peer can visit you addr:" << proxy_info.proxy_local_ip << ":"
                                                                 << std::to_string(proxy_info.proxy_local_port));
    } else {
        std::cerr << "AddProxyNode success you visit"
                  << ", addr:" << proxy_info.proxy_local_ip << ":" << std::to_string(proxy_info.proxy_local_port)
                  << ", be equivalent to peer:" << proxy_info.remote_proxy_ip << ":"
                  << std::to_string(proxy_info.remote_proxy_port) << std::endl;
        LOG_INFO("AddProxyNode success you visit"
                 << ", addr:" << proxy_info.proxy_local_ip << ":" << std::to_string(proxy_info.proxy_local_port)
                 << ", be equivalent to visit peer:" << proxy_info.remote_proxy_ip << ":"
                 << std::to_string(proxy_info.remote_proxy_port));
    }

    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1000));
    }

    return 0;
}

static bool ValidateUdpConfig(const AppConfig& cfg)
{
    if (cfg.pair_key.empty()) {
        std::cerr << "Set pair_key or use pair_key=not for manual pairing." << std::endl;
        return false;
    }
    if (cfg.reliable_type != -1) {
        std::cerr << "UDP mode requires reliable_type=-1 (KCP is not implemented for UDP)." << std::endl;
        return false;
    }
    if (cfg.encrypt_type != -1 && cfg.encrypt_type != 0) {
        std::cerr << "UDP mode supports encrypt_type=-1 or 0." << std::endl;
        return false;
    }
    if (cfg.encrypt_type == 0
        && (!cfg.custom_agreed_key_gen || cfg.cryptor_seed_my.empty() || cfg.cryptor_seed_peer.empty())) {
        std::cerr << "UDP encrypt_type=0 requires custom_agreed_key_gen=1 and nonempty cryptor_seed_my and "
                     "cryptor_seed_peer."
                  << std::endl;
        return false;
    }
    if (cfg.local_hole_port < 0 || cfg.local_hole_port > 65535) {
        std::cerr << "local_hole_port must be between 0 and 65535." << std::endl;
        return false;
    }
    if (cfg.proxy_local_port <= 0 || cfg.proxy_local_port > 65535) {
        std::cerr << "proxy_local_port must be between 1 and 65535." << std::endl;
        return false;
    }
    if (!PocoIpUtils::isIpv4Addr(cfg.proxy_local_ip) && !PocoIpUtils::isIpv6Addr(cfg.proxy_local_ip)) {
        std::cerr << "proxy_local_ip must be a valid IP address." << std::endl;
        return false;
    }
    if (cfg.use_ipv6) {
        if (cfg.ipv4_lan) {
            std::cerr << "ipv4_lan=1 requires use_ipv6=0." << std::endl;
            return false;
        }
        if (cfg.ipv6_addr_my.empty() && cfg.ipv6_addr_api.empty()) {
            std::cerr << "Set ipv6_addr_my or ipv6_addr_api for IPv6." << std::endl;
            return false;
        }
        if (!cfg.ipv6_addr_my.empty() && !PocoIpUtils::isIpv6Addr(cfg.ipv6_addr_my)) {
            std::cerr << "Invalid ipv6_addr_my." << std::endl;
            return false;
        }
    } else {
        if (!PocoIpUtils::isIpv4Addr(cfg.ipv4_addr_my)) {
            std::cerr << "Invalid ipv4_addr_my. Use a local IPv4 address or leave it empty." << std::endl;
            return false;
        }
        const Poco::Net::IPAddress ip(cfg.ipv4_addr_my);
        if (!ip.isWildcard() && !ip.isLoopback()) {
            const auto addresses = PocoIpUtils::getIPv4Addresses();
            if (std::find(addresses.begin(), addresses.end(), cfg.ipv4_addr_my) == addresses.end()) {
                std::cerr << "ipv4_addr_my is unavailable. Select an active local IPv4 address or leave it empty."
                          << std::endl;
                return false;
            }
        }
        if (cfg.ipv4_lan) {
            return true;
        }
        auto pos = cfg.stun_addr.find(':');
        if (pos == std::string::npos || pos == 0 || !PocoIpUtils::isValidPort(cfg.stun_addr.substr(pos + 1))
            || std::stoi(cfg.stun_addr.substr(pos + 1)) == 0) {
            std::cerr << "Set stun_addr to host:port for IPv4." << std::endl;
            return false;
        }
    }
    return true;
}

// LAN pairing must advertise a concrete address. Ask the OS for the source
// of the default route using a numeric documentation address. No packet is sent.
static std::string DefaultLanIPv4()
{
    try {
        Poco::Net::DatagramSocket route;
        route.connect(Poco::Net::SocketAddress(Poco::Net::IPAddress("192.0.2.1"), 9));
        const auto source = route.address().host();
        if (!source.isWildcard() && !source.isLoopback()) {
            return source.toString();
        }
    } catch (const Poco::Exception&) {
        // An isolated LAN may have no default gateway.
    }
    std::set<std::string> candidates;
    for (const auto& address: PocoIpUtils::getIPv4Addresses()) {
        if (!PocoIpUtils::isIpv4Addr(address)) {
            continue;
        }
        const Poco::Net::IPAddress ip(address);
        if (!ip.isWildcard() && !ip.isLoopback() && !ip.isMulticast() && !ip.isBroadcast()) {
            candidates.insert(address);
        }
    }
    return candidates.size() == 1 ? *candidates.begin() : std::string();
}

static std::atomic<bool> udp_stop_requested{false};
static_assert(std::atomic<bool>::is_always_lock_free);

static void RequestUdpStop(int)
{
    udp_stop_requested.store(true, std::memory_order_relaxed);
}

// 控制台只接收角色、十六进制配对码或地址。兼容 UTF-8 和中文 Windows 控制台的全角输入。
static std::string ReadUdpInput()
{
    std::string line;
    if (!std::getline(std::cin, line)) {
        return {};
    }
    const auto* bytes = reinterpret_cast<const unsigned char*>(line.data());
    Poco::UTF8Encoding utf8;
    std::string text;
    for (size_t i = 0; i < line.size(); ++i) {
        int c = bytes[i];
        if (c < 128) {
            text += static_cast<char>(c);
            continue;
        }
        if (c == 0xA3 && i + 1 < line.size() && bytes[i + 1] >= 0xA1 && bytes[i + 1] <= 0xFE) {
            c = bytes[++i] - 0x80; // GBK 全角 ASCII
        } else if (c == 0xA1 && i + 1 < line.size()) {
            const int next = bytes[++i];
            if (next == 0xA1) c = ' ';
            else if (next == 0xA3) c = '.';
            else if (next == 0xBE) c = '[';
            else if (next == 0xBF) c = ']';
            else return line;
        } else if (i + 2 < line.size()) {
            c = utf8.queryConvert(bytes + i, 3);
            i += 2;
            if (c >= 0xFF01 && c <= 0xFF5E) c -= 0xFEE0;
            else if (c == 0x3000) c = ' ';
            else if (c == 0x3002) c = '.';
            else if (c == 0x3010) c = '[';
            else if (c == 0x3011) c = ']';
            else if (c == 0xFEFF && i == 2) continue;
            else return line;
        } else {
            return line;
        }
        text += static_cast<char>(c);
    }
    return Poco::trim(text);
}

static bool ReadUdpPeer(const AppConfig& cfg, ProxyInfo& local, std::string& ip, int& port)
{
    std::string endpoint;
    if (cfg.pair_key == "not") {
        std::cout << "Share this address with the peer: " << local.local_hole_addr_str << std::endl;
        std::cout << "Enter remote hole_addr:";
        endpoint = ReadUdpInput();
    } else {
        const auto key   = CryptoUtil::GenerateDeterministicHash(cfg.pair_key);
        const auto bytes = CryptoUtil::Encrypt(key, ProxyInfo::Encode(local));
        if (bytes.empty()) {
            std::cerr << "Cannot create local pairing information." << std::endl;
            return false;
        }
        auto code = CryptoUtil::Bytes2HexString(bytes.data(), bytes.size());
        code.erase(std::remove(code.begin(), code.end(), ' '), code.end());
        std::cout << "Share the pairing information between begin and end:\nbegin\n" << code << "\nend" << std::endl;
        std::cout << "Enter remote environment information ciphertext: ";
        code = ReadUdpInput();
        code.erase(std::remove_if(code.begin(), code.end(), [](unsigned char c) { return std::isspace(c); }), code.end());
        if (code.empty()) {
            std::cerr << "Missing remote pairing information." << std::endl;
            return false;
        }
        if (code.size() % 2 || code.size() <= 2 * CryptoUtil::AEAD_OVERHEAD) {
            std::cerr << "Incomplete remote pairing information." << std::endl;
            return false;
        }
        if (code.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
            std::cerr << "Invalid remote pairing information. Paste only the hexadecimal text." << std::endl;
            return false;
        }
        const auto decoded = CryptoUtil::Decrypt(key, CryptoUtil::HexString2Bytes(code));
        if (decoded.empty()) {
            std::cerr << "Cannot read pairing information. Check pair_key and the copied text." << std::endl;
            return false;
        }
        const auto remote = ProxyInfo::Decode(decoded);
        const auto error  = local.IsPair(remote);
        if (!error.empty()) {
            std::cerr << error << "pair fail" << std::endl;
            LOG_ERROR(error << "pair fail");
            return false;
        }
        if (!PocoIpUtils::isIpv4Addr(remote.proxy_local_ip) && !PocoIpUtils::isIpv6Addr(remote.proxy_local_ip)) {
            std::cerr << "Invalid application address in the peer pairing information." << std::endl;
            return false;
        }
        local.remote_proxy_ip   = remote.proxy_local_ip;
        local.remote_proxy_port = remote.proxy_local_port;
        endpoint = remote.local_hole_addr_str;
    }

    if (!PocoIpUtils::parseIpPort(endpoint, ip, port) || cfg.use_ipv6 != (ip.find(':') != std::string::npos)
        || Poco::Net::IPAddress(ip).isWildcard()) {
        std::cerr << "Invalid remote UDP address. Use " << (cfg.use_ipv6 ? "[IPv6]:port" : "IPv4:port")
                  << " with a port between 1 and 65535." << std::endl;
        return false;
    }
    return true;
}

int start_udp2udp(int args, char* argv[])
{
    AppConfig cfg;
    cfg.reliable_type = -1;
    struct stat info;
    if (args >= 2 || stat("./config.txt", &info) == 0) {
        cfg.is_test = false;
        // Direct UDP routes to the producer's own target. Ignore stale remote_proxy_* in legacy files.
        if (!LoadConfigFromTxt(args >= 2 ? argv[1] : "./config.txt", cfg, false) || !ValidateUdpConfig(cfg)) {
            return 1;
        }
    }

    const bool  IS_TEST         = cfg.is_test;
    bool        is_producer     = cfg.is_producer;
    const bool  use_ipv6        = cfg.use_ipv6;
    const bool use_stun = !IS_TEST && !use_ipv6 && !cfg.ipv4_lan;
    if (cfg.ipv4_lan && cfg.ipv4_addr_my == "0.0.0.0") {
        cfg.ipv4_addr_my = DefaultLanIPv4();
        if (cfg.ipv4_addr_my.empty()) {
            std::cerr << "Cannot select an IPv4 LAN address. Set ipv4_addr_my manually." << std::endl;
            return 1;
        }
    }
    Poco::Net::SocketAddress stun_addr;
    if (use_stun) {
        try {
            stun_addr = Poco::Net::SocketAddress(Poco::Net::SocketAddress::IPv4, cfg.stun_addr);
        } catch (const Poco::Exception& e) {
            std::cerr << "Invalid stun_addr: " << e.displayText() << std::endl;
            return 1;
        }
    }

    if (use_ipv6) {
        if (cfg.ipv6_addr_my.empty()) {
            std::string resp_msg;
            int         res_code = PocoHttpReq::Get(cfg.ipv6_addr_api, resp_msg);
            cfg.ipv6_addr_my     = NormalizeIPv6(Poco::trim(resp_msg));
            if (res_code != 200 || !PocoIpUtils::isPublicIPv6(cfg.ipv6_addr_my)) {
                std::cerr << "Failed to obtain a public IPv6 address from ipv6_addr_api (status " << res_code
                          << "). Set ipv6_addr_my manually." << std::endl;
                return 1;
            }
        }
        bool local = cfg.ipv6_addr_my == "::1";
        for (const auto& addr: PocoIpUtils::getIPv6Addresses()) {
            if (NormalizeIPv6(addr) == cfg.ipv6_addr_my) {
                local = true;
                break;
            }
        }
        if (!local) {
            std::cerr << "ipv6_addr_my not in local ipv6 list: " << cfg.ipv6_addr_my << std::endl;
            return 1;
        }
    }

#if defined(_WIN32)
    //// 创建服务器 socket 触发windows防火墙弹窗
    int trigger_firewall_port       = 35790;
    int trigger_firewall_port_range = 100;
    // trigger_firewall_port           = 8081;
    // trigger_firewall_port_range     = 2;
    std::string trigger_firewall_ip;
    if (use_ipv6) {
        trigger_firewall_ip = cfg.ipv6_addr_my == "::1" ? "::1" : "::";
    } else {
        trigger_firewall_ip = IS_TEST ? TEST_LOOPBACK_IP : cfg.ipv4_addr_my;
    }
    Poco::Net::ServerSocket trigger_firewall_socket;
    for (int i = 0; i < trigger_firewall_port_range; i++) {
        try {
            trigger_firewall_socket.bind(Poco::Net::SocketAddress(trigger_firewall_ip, trigger_firewall_port));
            trigger_firewall_socket.listen(0); // 设置监听队列大小为0,开始监听（触发警报核心步骤）
            trigger_firewall_socket.close();
            break;
        } catch (const Poco::IOException& e) {
            if (e.displayText().find("Address already in use") != std::string::npos) {
                ++trigger_firewall_port;
            } else {
                std::cerr << "Windows listener bind failed. Check " << (use_ipv6 ? "ipv6_addr_my" : "ipv4_addr_my")
                          << ": " << e.displayText() << std::endl;
                return 1;
            }
        }
        if (i == trigger_firewall_port_range - 1) {
            std::cerr << "can not use listen " << (use_ipv6 ? "ipv6" : "ipv4")
                      << " port at:" << trigger_firewall_port - trigger_firewall_port_range << "-"
                      << trigger_firewall_port - 1 << std::endl;
            return 1;
        }
    }

#endif

    const std::string log_path = GetLogPath();
    const auto log_file_lev = DEBUG_LOG_LEVEL;
    log4cplus::Initializer initializer;

    if (IS_TEST) {
        std::cout << "IS_TEST (loopback only)\nEnter server or client (client:0,server:1): ";
        const auto input = ReadUdpInput();
        if (input != "0" && input != "1") {
            return 1;
        }
        is_producer = input == "1";
    }

    if (!is_producer) {
        LogHelper::Init(&LogHelper::ProxyLogger, (log_path + "udp2udp_proxy_0.log"), (GB), 1);
    } else {
        LogHelper::Init(&LogHelper::ProxyLogger, (log_path + "udp2udp_proxy_1.log"), (GB), 1);
    }
    LogHelper::SetLogLevel(&LogHelper::ProxyLogger, log_file_lev);

    const int udp_bind_port = IS_TEST ? (is_producer ? PRODUCER_PORT : CONSUME_PORT) : cfg.local_hole_port;
    const std::string bind_ip = use_ipv6 ? cfg.ipv6_addr_my : (IS_TEST ? TEST_LOOPBACK_IP : cfg.ipv4_addr_my);
    Poco::Net::DatagramSocket socket;
    try {
        socket.bind(Poco::Net::SocketAddress(bind_ip, udp_bind_port), false);
    } catch (const Poco::Exception& e) {
        std::cerr << "UDP bind failed. Check " << (use_ipv6 ? "ipv6_addr_my" : "ipv4_addr_my")
                  << " and local_hole_port: " << e.displayText() << std::endl;
        return 1;
    }
    socket.setReceiveBufferSize(4 * 1024 * 1024);
    Poco::Net::SocketAddress local_hole_addr = socket.address();
    std::cerr << "local addr:" << local_hole_addr.toString() << std::endl;
    LOG_INFO("local addr:" << local_hole_addr.toString());

    if (cfg.ipv4_lan) {
        if (local_hole_addr.host().isWildcard() || !local_hole_addr.port()) {
            std::cerr << "Invalid IPv4 LAN endpoint. Set ipv4_addr_my manually." << std::endl;
            return 1;
        }
        std::cout << "IPv4 LAN direct, local_hole_addr_str:" << local_hole_addr.toString() << std::endl;
    }
    if (use_stun) {
        StunClient stun(&socket);
        bool mapped = false;
        for (int attempt = 0; attempt < 3 && !mapped; ++attempt) {
            stun.Start(stun_addr.host().toString(), stun_addr.port());
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
            while (!stun.isFinished() && std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            if (!stun.hasMapping()) {
                std::cerr << "STUN attempt " << attempt + 1 << " failed" << std::endl;
                continue;
            }
            local_hole_addr = Poco::Net::SocketAddress(stun.getPublicAddr());
            mapped = local_hole_addr.port() != 0;
            std::cout << "local_hole_addr_str:" << local_hole_addr.toString()
                      << ", nat_type:" << stun.getNatType() << std::endl;
        }
        if (!mapped) {
            std::cerr << "STUN failed after 3 attempts" << std::endl;
            return 1;
        }
    }

    ProxyInfo proxy_info(ProxyNode::ProxyType::UDP_UDP, is_producer, &socket);
    proxy_info.udp_client_idle_ms  = cfg.udp_client_idle_ms;
    proxy_info.local_hole_addr_str = local_hole_addr.toString();
    proxy_info.reliable_type       = cfg.reliable_type;
    proxy_info.encrypt_type        = IS_TEST ? -1 : cfg.encrypt_type;
    if (cfg.custom_agreed_key_gen) {
        proxy_info.cryptor_seed_my   = cfg.cryptor_seed_my;
        proxy_info.cryptor_seed_peer = cfg.cryptor_seed_peer;
    }
    if (IS_TEST) {
        proxy_info.proxy_local_ip    = "127.0.0.1";
        proxy_info.proxy_local_port  = is_producer ? 8081 : 4567;
        proxy_info.remote_proxy_ip   = "127.0.0.1";
        proxy_info.remote_proxy_port = is_producer ? 4567 : 8081;
    } else {
        proxy_info.proxy_local_ip    = cfg.proxy_local_ip;
        proxy_info.proxy_local_port  = cfg.proxy_local_port;
        // Legacy pairing decoders require both fields before the peer has shared its address.
        // These wire defaults are never displayed or used as UDP forwarding targets.
        proxy_info.remote_proxy_ip   = TEST_LOOPBACK_IP;
        proxy_info.remote_proxy_port = 1;
    }

    std::string remote_hole_ip;
    int         remote_hole_port = 0;
    if (IS_TEST) {
        remote_hole_ip   = TEST_LOOPBACK_IP;
        remote_hole_port = is_producer ? CONSUME_PORT : PRODUCER_PORT;
    } else if (!ReadUdpPeer(cfg, proxy_info, remote_hole_ip, remote_hole_port)) {
        return 1;
    }

    socket.setBlocking(false);
    socket.setSendBufferSize(1024 * 1024 * 2);
    socket.setReceiveBufferSize(1024 * 1024 * 2);
    std::cerr << "socket getBlocking:" << socket.getBlocking() << std::endl;
    {
        UdpHole udp_hole(&socket, remote_hole_ip, remote_hole_port);
        udp_hole.SetBlock();

        const Poco::Net::SocketAddress remote_hole_addr(remote_hole_ip, remote_hole_port);
        auto source = socket.address().host();
        if (source.isWildcard()) {
            Poco::Net::DatagramSocket route;
            route.connect(remote_hole_addr);
            source = route.address().host();
        }
        const std::string from_addr = source.toString();
        std::cerr << "will send hole msg from:" << from_addr << ", to:" << remote_hole_addr.toString() << std::endl;
        LOG_INFO("will send hole msg from:" << from_addr << ", to:" << remote_hole_addr.toString());

        proxy_info.remote_hole_addr_str = remote_hole_addr.toString();

        std::cerr << "waiting hole......" << std::endl;
        LOG_INFO("waiting hole......");
        int32_t hole_state = udp_hole.Star();
        if (hole_state != UdpHole::CONNECTD) {
            std::cerr << "hole fail hole_state:" << udp_hole.HoleStateToString() << std::endl;
            return 1;
        }
        proxy_info.udp_handshake = udp_hole.GetPeerHandshake();
    }
    std::cerr << "hole success!" << std::endl;
    LOG_INFO("hole success!");

    std::signal(SIGINT, RequestUdpStop);
    std::signal(SIGTERM, RequestUdpStop);

    int32_t max_thread_count = Poco::Environment::processorCount();
    int32_t cpu_begin_index  = 0;
    if (!is_producer) {
        cpu_begin_index += max_thread_count / 2;
    }
    ProxyManager proxy_manager;
    if (proxy_manager.Init(cpu_begin_index) != 0) {
        std::cerr << "ProxyManager initialization failed" << std::endl;
        return 1;
    }
    if (!proxy_manager.AddProxyNode(&proxy_info)) {
        std::cerr << "AddProxyNode failed" << std::endl;
        LOG_ERROR("AddProxyNode failed");
        return 1;
    }

    const Poco::Net::SocketAddress application(proxy_info.proxy_local_ip, proxy_info.proxy_local_port);
    std::string ready = is_producer ? "AddProxyNode success local service:" : "AddProxyNode success local listener:";
    ready += application.toString();
    if (!IS_TEST && cfg.pair_key != "not") {
        const Poco::Net::SocketAddress declared(proxy_info.remote_proxy_ip, proxy_info.remote_proxy_port);
        ready += is_producer ? ", peer-declared listener:" : ", peer-declared service:";
        ready += declared.toString();
    }
    std::cerr << ready << std::endl;
    LOG_INFO(ready);

    while (!udp_stop_requested.load(std::memory_order_relaxed)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    return 0;
}

int main(int args, char* argv[])
{
    try {
        return start_udp2udp(args, argv);
    } catch (const Poco::Exception& e) {
        std::cerr << "UDP proxy error: " << e.displayText() << std::endl;
    } catch (const std::exception& e) {
        std::cerr << "UDP proxy error: " << e.what() << std::endl;
    }
    return 1;
}

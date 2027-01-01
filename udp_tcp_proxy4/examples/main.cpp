#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <sys/stat.h>
#include <thread>
#include <vector>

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

constexpr auto LOCAL_IP  = "192.168.31.2";
constexpr auto REMOTE_IP = "192.168.31.2";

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
    // 是否双方约定秘钥种子进行秘钥生成
    bool custom_agreed_key_gen = false;

    // 配对秘钥,用于生成配对加密信息，填not则不使用
    std::string pair_key;

    // 本地打洞端口
    int local_hole_port = 0;

    std::string ipv6_addr_my;
    std::string ipv6_addr_peer;
    // ipv6地址探测api，返回当前公网ipv6地址
    std::string ipv6_addr_api;

    std::string proxy_local_ip;
    int         proxy_local_port = 0;
    std::string remote_proxy_ip;
    int         remote_proxy_port = 0;

    // 可靠传输协议类型(目前仅支持kcp:0)
    int reliable_type = 0;
    // 加密传输类型(-1:不加密;0: X25519-ECDH秘钥协商 + XChaCha20-Poly1305-IETF版 加密)
    int encrypt_type = 0;

    std::string cryptor_seed_my;
    std::string cryptor_seed_peer;

    // nat探测服务器地址
    std::string stun_addr;
};

std::string TrimString(const std::string& str)
{
    // 找到第一个非空白、非控制字符的位置
    size_t start = str.find_first_not_of(" \t\r\n\v\f");
    if (start == std::string::npos) {
        return ""; // 全是空白字符，返回空字符串
    }

    // 找到最后一个非空白、非控制字符的位置
    size_t end = str.find_last_not_of(" \t\r\n\v\f");

    // 截取有效部分并返回
    return str.substr(start, end - start + 1);
}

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

// ================= 新增：读取 txt =================
bool LoadConfigFromTxt(const std::string& path, AppConfig& cfg)
{
    bool          res = true;
    std::ifstream file(path);
    if (!file.is_open()) {
        std::cerr << "open config file failed: " << path << " (absolute: " << GetAbsolutePath(path) << ")\n";
        res = false;
        return res;
    }

    std::string line;
    while (std::getline(file, line)) {
        // 第一步：清理整行的前后空白和控制字符
        std::string clean_line = TrimString(line);
        if (clean_line.empty() || clean_line[0] == '#')
            continue;

        auto pos = clean_line.find('=');
        if (pos == std::string::npos)
            continue;

        // 第二步：分别清理key和val的空白字符
        std::string key = TrimString(clean_line.substr(0, pos));
        std::string val = TrimString(clean_line.substr(pos + 1));

        // 空值跳过（避免转换int时出错）
        if (val.empty()) {
            continue;
        }

        try { // 增加异常捕获，避免非法数值导致程序崩溃
            if (key == "is_producer")
                cfg.is_producer = (val == "1");
            else if (key == "pair_key")
                cfg.pair_key = val;
            else if (key == "local_hole_port")
                cfg.local_hole_port = std::stoi(val);
            else if (key == "use_ipv6")
                cfg.use_ipv6 = (val == "1");
            else if (key == "ipv6_addr_my")
                cfg.ipv6_addr_my = val;
            else if (key == "ipv6_addr_peer")
                cfg.ipv6_addr_peer = val;
            else if (key == "ipv6_addr_api")
                cfg.ipv6_addr_api = val;
            else if (key == "proxy_local_ip")
                cfg.proxy_local_ip = val;
            else if (key == "proxy_local_port")
                cfg.proxy_local_port = std::stoi(val);
            else if (key == "remote_proxy_ip")
                cfg.remote_proxy_ip = val;
            else if (key == "remote_proxy_port")
                cfg.remote_proxy_port = std::stoi(val);
            else if (key == "reliable_type")
                cfg.reliable_type = std::stoi(val);
            else if (key == "encrypt_type")
                cfg.encrypt_type = std::stoi(val);
            else if (key == "custom_agreed_key_gen")
                cfg.custom_agreed_key_gen = (val == "1");
            else if (key == "cryptor_seed_my")
                cfg.cryptor_seed_my = val;
            else if (key == "cryptor_seed_peer")
                cfg.cryptor_seed_peer = val;
            else if (key == "stun_addr")
                cfg.stun_addr = val;

        } catch (const std::exception& e) {
            std::cerr << "parse config error, key: " << key << ", val: " << val << ", error: " << e.what() << std::endl;
            // 解析错误时可以选择返回false，也可以忽略该字段继续
            res = false;
            break;
        }
        if (cfg.use_ipv6 && !cfg.ipv6_addr_peer.empty()) {
            // 去掉中括号
            if (cfg.ipv6_addr_peer.front() == '[' && cfg.ipv6_addr_peer.back() == ']') {
                cfg.ipv6_addr_peer = cfg.ipv6_addr_peer.substr(1, cfg.ipv6_addr_peer.size() - 2);
            }
            if (cfg.ipv6_addr_my.front() == '[' && cfg.ipv6_addr_my.back() == ']') {
                cfg.ipv6_addr_my = cfg.ipv6_addr_my.substr(1, cfg.ipv6_addr_my.size() - 2);
            }

            // 去掉 %en0 等后缀
            auto pos = cfg.ipv6_addr_peer.find('%');
            if (pos != std::string::npos) {
                cfg.ipv6_addr_peer = cfg.ipv6_addr_peer.substr(0, pos);
            }
            pos = cfg.ipv6_addr_my.find('%');
            if (pos != std::string::npos) {
                cfg.ipv6_addr_my = cfg.ipv6_addr_my.substr(0, pos);
            }
        }
    }
    file.close();
    return res;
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
    // std::string stun_addr   = IS_TEST ? "10.8.16.142:3478" : cfg.stun_addr;
    // std::string stun_addr   = IS_TEST ? "192.168.255.133:3478" : cfg.stun_addr;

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
            temp_local_ip = LOCAL_IP;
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
            proxy_info.remote_proxy_ip   = REMOTE_IP;
            proxy_info.remote_proxy_port = 4567;
        } else {
            proxy_info.proxy_local_ip    = "0.0.0.0";
            proxy_info.proxy_local_port  = 4567;
            proxy_info.remote_proxy_ip   = REMOTE_IP;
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
            temp_local_ip  = LOCAL_IP;
            temp_remote_ip = LOCAL_IP;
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

int start_udp2udp(int args, char* argv[])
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
    // std::string stun_addr   = IS_TEST ? "10.8.16.142:3478" : cfg.stun_addr;
    // std::string stun_addr   = IS_TEST ? "192.168.255.133:3478" : cfg.stun_addr;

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
        LogHelper::Init(&LogHelper::ProxyLogger, (log_path + "udp2udp_proxy_0.log"), (GB), 1);
    } else {
        LogHelper::Init(&LogHelper::ProxyLogger, (log_path + "udp2udp_proxy_1.log"), (GB), 1);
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
            temp_local_ip = LOCAL_IP;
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

    ProxyInfo proxy_info(ProxyNode::ProxyType::UDP_UDP, is_producer, socket);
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
            proxy_info.remote_proxy_ip   = REMOTE_IP;
            proxy_info.remote_proxy_port = 4567;
        } else {
            proxy_info.proxy_local_ip    = "0.0.0.0";
            proxy_info.proxy_local_port  = 4567;
            proxy_info.remote_proxy_ip   = REMOTE_IP;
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
            temp_local_ip  = LOCAL_IP;
            temp_remote_ip = LOCAL_IP;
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
                std::cerr << pair_info << "pair fail" << std::endl;
                std::cerr << "proxy_info:" << std::endl;
                std::cerr << proxy_info.ToString() << std::endl;
                std::cerr << std::endl;
                std::cerr << "remote_proxy_info:" << std::endl;
                std::cerr << remote_proxy_info.ToString() << std::endl;
                LOG_ERROR(pair_info << "pair fail"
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

int main(int args, char* argv[])
{
    int err = 0;
    // err     = start_tcp2kcp2udp(args, argv);
    err = start_udp2udp(args, argv);
    system("pause");
    return err;
}
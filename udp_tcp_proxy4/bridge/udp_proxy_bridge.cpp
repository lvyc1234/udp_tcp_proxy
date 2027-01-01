#include "udp_proxy_bridge.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <limits>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <utility>

#include <Poco/JSON/Object.h>
#include <Poco/JSON/Parser.h>
#include <Poco/Net/HTTPClientSession.h>
#include <Poco/Net/HTTPRequest.h>
#include <Poco/Net/HTTPResponse.h>
#include <Poco/String.h>
#include <Poco/URI.h>

#include "crypto_util.h"
#include "logger.h"
#include "poco_ip_addr_util.h"
#include "proxy_manager.h"
#include "stun_client.h"
#include "udp_hole.h"

namespace {
using namespace std::chrono_literals;
using Poco::JSON::Object;
using Poco::Net::DatagramSocket;
using Poco::Net::IPAddress;
using Poco::Net::SocketAddress;

// Only these fixed strings can cross the FFI boundary. Exceptions from parsers
// and third-party libraries may contain the caller's raw secrets.
struct Error
{
    const char* message;
};

void require(bool ok, const char* message)
{
    if (!ok) throw Error{message};
}

std::string field(const Object& obj, const char* key, const char* fallback = "")
{
    if (!obj.has(key)) return fallback;
    const auto value = obj.get(key);
    require(value.isString(), "配置项应为字符串");
    const auto text = value.extract<std::string>();
    require(text.find('\0') == std::string::npos, "配置包含无效字符");
    return Poco::trim(text);
}

int number(const Object& obj, const char* key, int minValue, int maxValue, const char* fallback = "")
{
    const auto text = field(obj, key, fallback);
    require(!text.empty() && text.size() <= 10 && text.find_first_not_of("0123456789") == std::string::npos,
            "端口或超时参数格式不正确");
    const auto value = std::stoll(text);
    require(value >= minValue && value <= maxValue, "端口或超时参数超出有效范围");
    return static_cast<int>(value);
}

bool flag(const Object& obj, const char* key, const char* fallback = "0")
{
    const auto text = field(obj, key, fallback);
    require(text == "0" || text == "1", "配置开关应为 0 或 1");
    return text == "1";
}

std::string stripBrackets(const std::string& address)
{
    return address.size() > 2 && address.front() == '[' && address.back() == ']'
               ? address.substr(1, address.size() - 2) : address;
}

bool validIp(const std::string& ip)
{
    return PocoIpUtils::isIpv4Addr(ip) || PocoIpUtils::isIpv6Addr(ip);
}

// Ask the OS which address a UDP socket would use, without sending a datagram.
// The general route hint and the actual STUN route may differ on a VPN.
std::string sourceFor(const SocketAddress& destination)
{
    DatagramSocket route;
    route.connect(destination);
    const auto source = route.address().host();
    return source.isWildcard() ? "" : source.toString();
}

std::string defaultIPv4()
{
    try {
        return sourceFor(SocketAddress(IPAddress("192.0.2.1"), 9));
    } catch (const Poco::Exception&) {
        return {};
    }
}

std::string lanIPv4()
{
    const auto route = defaultIPv4();
    if (!route.empty() && !IPAddress(route).isLoopback()) return route;

    // An isolated LAN need not have a gateway. Never guess which of multiple
    // interface addresses to share, or advertise a wildcard to the other host.
    std::string chosen;
    for (const auto& ip : PocoIpUtils::getIPv4Addresses()) {
        if (!PocoIpUtils::isIpv4Addr(ip)) continue;
        const IPAddress address(ip);
        if (address.isWildcard() || address.isLoopback() || address.isMulticast() || address.isBroadcast()) continue;
        require(chosen.empty() || chosen == ip, "没有默认路由且存在多个本机地址，请手动选择局域网 IPv4 网卡");
        chosen = ip;
    }
    require(!chosen.empty(), "没有可用的局域网 IPv4 地址，请检查网络并手动选择网卡");
    return chosen;
}

std::string queryIPv6(const std::string& url)
{
    // A server must return one address. Bound both the wait and the response
    // size rather than copying an arbitrary HTTP body into the GUI process.
    using namespace Poco::Net;
    const Poco::URI uri(url);
    require(uri.getScheme() == "http" && !uri.getHost().empty(), "请填写有效的 HTTP 查询地址");
    HTTPClientSession http(uri.getHost(), uri.getPort() ? uri.getPort() : 80);
    http.setTimeout(Poco::Timespan(5, 0));
    const auto path = uri.getPathEtc();
    HTTPRequest request(HTTPRequest::HTTP_GET, path.empty() ? "/" : path, HTTPMessage::HTTP_1_1);
    http.sendRequest(request);
    HTTPResponse response;
    auto& body = http.receiveResponse(response);
    require(response.getStatus() == HTTPResponse::HTTP_OK, "IPv6 地址查询失败");
    char buffer[128];
    body.read(buffer, sizeof(buffer));
    require(body.eof(), "查询接口未返回有效的 IPv6 地址");
    const auto ip = stripBrackets(Poco::trim(std::string(buffer, static_cast<size_t>(body.gcount()))));
    require(PocoIpUtils::isPublicIPv6(ip), "查询结果不是公网 IPv6 地址");
    return ip;
}

std::string bindAddress(const Object& cfg, bool test, bool v6, bool lan)
{
    if (test) return "127.0.0.1";
    std::string ip = field(cfg, v6 ? "ipv6_addr_my" : "ipv4_addr_my");
    if (v6) {
        ip = ip.empty() ? queryIPv6(field(cfg, "ipv6_addr_api")) : stripBrackets(ip);
        require(PocoIpUtils::isIpv6Addr(ip) && !IPAddress(ip).isWildcard(), "本机 IPv6 地址无效");
    } else {
        if (ip.empty() || ip == "0.0.0.0") return lan ? lanIPv4() : "0.0.0.0";
        require(PocoIpUtils::isIpv4Addr(ip), "本机 IPv4 地址无效");
    }

    const IPAddress selected(ip);
    if (!selected.isLoopback()) {
        const auto addresses = v6 ? PocoIpUtils::getIPv6Addresses() : PocoIpUtils::getIPv4Addresses();
        const bool found = std::any_of(addresses.begin(), addresses.end(), [&](const std::string& local) {
            return IPAddress(local) == selected;
        });
        require(found, "所选网卡地址不可用，请检查网络或重新选择网卡");
    }
    return selected.toString();
}

void configureProxy(const Object& cfg, ProxyInfo& info, bool test)
{
    require(field(cfg, "reliable_type", "-1") == "-1", "此客户端仅支持 UDP 转发");
    info.proxy_local_ip = field(cfg, "proxy_local_ip");
    require(validIp(info.proxy_local_ip), "本机业务地址无效");
    if (test) require(IPAddress(info.proxy_local_ip).isLoopback(), "自测只能使用回环地址");
    info.proxy_local_port = static_cast<uint16_t>(number(cfg, "proxy_local_port", 1, 65535));
    info.udp_client_idle_ms = number(cfg, "udp_client_idle_ms", 1, (std::numeric_limits<int>::max)(), "60000");
    info.reliable_type = -1;
    // Required by legacy ProxyInfo decoders, never used as a forwarding target.
    info.remote_proxy_ip = "127.0.0.1";
    info.remote_proxy_port = 1;
    const std::string encryption = test ? "-1" : field(cfg, "encrypt_type", "0");
    require(encryption == "-1" || encryption == "0", "不支持此加密方式");
    info.encrypt_type = encryption == "0" ? 0 : -1;
    if (info.encrypt_type == 0) {
        info.cryptor_seed_my = field(cfg, "cryptor_seed_my");
        info.cryptor_seed_peer = field(cfg, "cryptor_seed_peer");
        require(flag(cfg, "custom_agreed_key_gen") && !info.cryptor_seed_my.empty() &&
                    !info.cryptor_seed_peer.empty(), "启用加密需要填写双方种子");
    }
}

const char* natName(int type)
{
    switch (type) {
        case NO_NAT: return "No NAT";
        case FULL_CONE_NAT: return "Full Cone";
        case RESTRICTED_CONE_NAT: return "Restricted Cone";
        case PORT_RESTRICTED_CONE_NAT: return "Port Restricted Cone";
        case SYMMETRIC_NAT: return "Symmetric NAT";
        case UDP_BLOCKED: return "UDP blocked";
        default: return "Unknown";
    }
}

std::string makeCode(const ProxyInfo& local, const std::string& key)
{
    if (key.empty()) return local.local_hole_addr_str;
    const auto bytes = CryptoUtil::Encrypt(key, ProxyInfo::Encode(local));
    require(!bytes.empty(), "无法生成配对码");
    auto text = CryptoUtil::Bytes2HexString(bytes.data(), static_cast<int32_t>(bytes.size()));
    text.erase(std::remove(text.begin(), text.end(), ' '), text.end());
    return text;
}

struct Peer
{
    SocketAddress hole;
    std::string service;
};

Peer parsePeer(std::string text, const std::string& key, const ProxyInfo& local, bool test)
{
    Peer peer;

    if (!key.empty()) {
        text.erase(std::remove_if(text.begin(), text.end(), [](unsigned char c) { return std::isspace(c); }),
                   text.end());
        require(text.size() > 2 * CryptoUtil::AEAD_OVERHEAD && text.size() % 2 == 0 &&
                    text.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos,
                "请粘贴完整的十六进制配对码");
        const auto plain = CryptoUtil::Decrypt(key, CryptoUtil::HexString2Bytes(text));
        require(!plain.empty(), "无法读取配对码，请检查口令和配对码");
        const auto remote = ProxyInfo::Decode(plain);
        require(local.IsPair(remote).empty(), "请检查双方角色、加密方式和交叉填写的种子");
        require(validIp(remote.proxy_local_ip), "配对码中的业务地址无效");
        peer.service = SocketAddress(remote.proxy_local_ip, remote.proxy_local_port).toString();
        text = remote.local_hole_addr_str;
    }

    int port = 0;
    std::string ip;
    require(PocoIpUtils::parseIpPort(text, ip, port), "对端打洞地址或端口格式无效");
    const IPAddress address(ip);
    const SocketAddress own(local.local_hole_addr_str);
    require(!address.isWildcard() && !address.isMulticast() && !address.isBroadcast(), "对端地址不可用");
    require(!test || address.isLoopback(), "自测只能连接回环地址");
    peer.hole = SocketAddress(address, static_cast<uint16_t>(port));
    require(own.family() == peer.hole.family(), "两端所选 IP 协议版本不一致");
    require(own != peer.hole, "请填写对端的打洞地址，不能使用本机地址");
    return peer;
}

struct Snapshot
{
    std::string state = "starting";
    std::string error, code, localHole, peerHole, peerService, nat, localIp;
    int attempt = 0;
};

class Session
{
public:
    ~Session()
    {
        stop();
        if (worker.joinable()) worker.join();
    }

    void start(std::string json)
    {
        worker = std::thread([this, input = std::move(json)]() mutable {
            const char* error = nullptr;
            try {
                run(std::move(input));
            } catch (const Error& e) {
                error = e.message;
            } catch (...) {
                error = "无法启动代理，请检查配置和网络";
            }
            // All socket and worker objects have been destroyed before the
            // terminal state becomes visible. Retrying can reuse the ports.
            std::lock_guard<std::mutex> lock(mutex);
            snapshot.code.clear();
            snapshot.peerHole.clear();
            snapshot.peerService.clear();
            snapshot.error = cancelled || !error ? "" : error;
            snapshot.state = cancelled || !error ? "stopped" : "error";
        });
    }

    bool pair(const char* text)
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (cancelled || pending || (snapshot.state != "pair" && snapshot.state != "ready")) return false;
        submitted = text;
        snapshot.state = "pair";
        snapshot.error.clear();
        snapshot.peerHole.clear();
        snapshot.peerService.clear();
        pending = !submitted.empty();
        if (pending) changed.notify_one();
        return true;
    }

    bool connect()
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (cancelled || snapshot.state != "ready") return false;
        snapshot.state = "opening";
        snapshot.code.clear();
        changed.notify_one();
        return true;
    }

    void stop()
    {
        std::lock_guard<std::mutex> lock(mutex);
        cancelled = true;
        if (snapshot.state == "error") {
            snapshot.error.clear();
            snapshot.state = "stopped";
        }
        changed.notify_one();
    }

    std::string poll()
    {
        Snapshot view;
        bool server;
        {
            std::lock_guard<std::mutex> lock(mutex);
            view = snapshot;
            server = producer;
        }
        const auto txPackets = stats->tx_packets.load(std::memory_order_relaxed);
        const auto rxPackets = stats->rx_packets.load(std::memory_order_relaxed);
        if (view.state == "waiting" && (server ? txPackets : rxPackets)) view.state = "live";

        Object json;
        json.set("state", view.state);
        json.set("error", view.error);
        json.set("code", view.code);
        json.set("local_hole", view.localHole);
        json.set("peer_hole", view.peerHole);
        json.set("peer_service", view.peerService);
        json.set("local_ip", view.localIp);
        json.set("nat", view.nat);
        json.set("stun_attempt", view.attempt);
        json.set("tx_bytes", stats->tx_bytes.load(std::memory_order_relaxed));
        json.set("rx_bytes", stats->rx_bytes.load(std::memory_order_relaxed));
        json.set("tx_packets", txPackets);
        json.set("rx_packets", rxPackets);
        std::ostringstream result;
        json.stringify(result);
        return result.str();
    }

private:
    using Clock = std::chrono::steady_clock;

    bool waitForStop(std::chrono::milliseconds duration)
    {
        std::unique_lock<std::mutex> lock(mutex);
        return changed.wait_for(lock, duration, [&] { return cancelled; });
    }

    bool probe(DatagramSocket& socket, const Object& cfg, SocketAddress& mapped)
    {
        const auto value = cfg.get("stun_addr");
        require(value.isString(), "请填写 STUN 服务器和端口");
        const auto server = Poco::trim(value.extract<std::string>());
        const auto colon = server.find(':');
        require(colon != std::string::npos && colon != 0 && server.find('\0') == std::string::npos &&
                    server.find_first_of(" /\\\t\r\n") == std::string::npos &&
                    PocoIpUtils::isValidPort(server.substr(colon + 1)) && std::stoi(server.substr(colon + 1)) != 0,
                "STUN 地址格式错误，请填写主机名或 IPv4 地址和端口");
        const SocketAddress stunAddr(SocketAddress::IPv4, server);
        require(!stunAddr.host().isWildcard() && !stunAddr.host().isMulticast() && !stunAddr.host().isBroadcast(),
                "STUN 服务器地址不可用，请更换服务器");
        if (socket.address().host().isWildcard()) {
            // Keep the actual tunnel socket unconnected for STUN and the peer.
            const auto source = sourceFor(stunAddr);
            std::lock_guard<std::mutex> lock(mutex);
            snapshot.localIp = source;
        }

        StunClient client(&socket);
        for (int n = 1; n <= 3; ++n) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (cancelled) return false;
                snapshot.attempt = n;
            }
            client.Start(stunAddr.host().toString(), stunAddr.port());
            const auto deadline = Clock::now() + 8s;
            while (!client.isFinished() && Clock::now() < deadline) {
                if (waitForStop(25ms)) return false;
            }
            if (!client.hasMapping()) continue;
            mapped = SocketAddress(client.getPublicAddr());
            if (mapped.port() && !mapped.host().isBroadcast() && !mapped.host().isMulticast()) {
                std::lock_guard<std::mutex> lock(mutex);
                snapshot.nat = natName(client.getNatType());
                return !cancelled;
            }
        }
        throw Error{"STUN 探测三次均未取得有效映射。请更换服务器或检查网卡和 UDP 网络。两端在同一局域网时可选择局域网直连。"};
    }

    bool exchange(const ProxyInfo& local, const std::string& key, bool test, Peer& peer)
    {
        const auto code = makeCode(local, key);
        std::unique_lock<std::mutex> lock(mutex);
        producer = local.is_producer;
        snapshot.localHole = local.local_hole_addr_str;
        snapshot.code = code;
        snapshot.state = "pair";

        for (;;) {
            changed.wait(lock, [&] { return cancelled || pending || snapshot.state == "opening"; });
            if (cancelled) return false;
            if (snapshot.state == "opening") return true;
            std::string input = std::move(submitted);
            lock.unlock();

            const char* error = nullptr;
            try {
                peer = parsePeer(std::move(input), key, local, test);
            } catch (const Error& e) {
                error = e.message;
            } catch (...) {
                error = "对端配对信息无效，请检查后重试";
            }

            lock.lock();
            pending = false;
            if (error) {
                // Retain the original socket and local code on failure.
                snapshot.error = error;
            } else {
                snapshot.peerHole = peer.hole.toString();
                snapshot.peerService = peer.service;
                snapshot.state = "ready";
            }
        }
    }

    bool handshake(DatagramSocket& socket, const Peer& peer, ProxyInfo& local)
    {
        socket.setBlocking(false);
        socket.setSendBufferSize(2 * 1024 * 1024);
        socket.setReceiveBufferSize(2 * 1024 * 1024);
        local.remote_hole_addr_str = peer.hole.toString();
        if (!peer.service.empty()) {
            const SocketAddress service(peer.service);
            local.remote_proxy_ip = service.host().toString();
            local.remote_proxy_port = service.port();
        }
        UdpHole hole(&socket, peer.hole.host().toString(), peer.hole.port());
        // Non-blocking startup keeps cancellation responsive. Its destructor
        // joins the receive thread before the socket is transferred to libuv.
        hole.Star();
        const auto deadline = Clock::now() + 24s;
        while (hole.GetHoleState() != UdpHole::CONNECTD) {
            require(hole.GetHoleState() != UdpHole::DISCONNECTD && Clock::now() < deadline,
                    "UDP 打洞失败，请确认两端均已开始连接并检查网络和防火墙");
            if (waitForStop(25ms)) return false;
        }
        local.udp_handshake = hole.GetPeerHandshake();
        return true;
    }

    void run(std::string input)
    {
        // This library never changes the process working directory or signal
        // handlers. The Flutter UI obtains its events via polling, not log files.
        static log4cplus::Initializer initializer;
        static std::once_flag loggerSetup;
        std::call_once(loggerSetup, [] { LogHelper::ProxyLogger.setLogLevel(log4cplus::OFF_LOG_LEVEL); });

        Poco::JSON::Parser parser;
        parser.setDepth(8);
        const auto cfg = parser.parse(input).extract<Object::Ptr>();
        require(cfg != nullptr, "配置格式不正确");
        const bool test = flag(*cfg, "is_test");
        const bool v6 = !test && flag(*cfg, "use_ipv6");
        const bool lan = flag(*cfg, "ipv4_lan");
        require(!lan || (!test && !v6), "局域网直连仅适用于 IPv4，不能与 IPv6 或本机自测同时启用");
        const int port = number(*cfg, "local_hole_port", 0, 65535, "0");
        const std::string pass = test ? "not" : field(*cfg, "pair_key");
        require(!pass.empty(), "请输入配对口令，或改用手动配对");

        DatagramSocket socket;
        ProxyInfo local(ProxyNode::UDP_UDP, flag(*cfg, "is_producer"), &socket);
        configureProxy(*cfg, local, test);
        local.udp_stats = stats;
        SocketAddress mapped;
        try {
            const auto source = bindAddress(*cfg, test, v6, lan);
            if (waitForStop(0ms)) return;
            socket.bind(SocketAddress(source, static_cast<uint16_t>(port)), false);
            socket.setReceiveBufferSize(4 * 1024 * 1024);
            mapped = socket.address();
            if (lan) {
                require(!mapped.host().isWildcard() && mapped.port() != 0, "局域网直连需要有效的本机网卡地址和端口");
            }
            {
                std::lock_guard<std::mutex> lock(mutex);
                snapshot.localIp = mapped.host().toString();
            }
        } catch (const Poco::Exception&) {
            throw Error{v6 ? "无法取得或绑定本机地址，请检查网卡、打洞端口和 IPv6 查询设置"
                           : "无法绑定本机 IPv4 地址，请检查网卡和本机打洞端口是否被占用"};
        }
        if (!test && !v6 && !lan) {
            try {
                if (!probe(socket, *cfg, mapped)) return;
            } catch (const Error&) {
                throw;
            } catch (...) {
                throw Error{"无法访问 STUN 服务器，请检查主机名、IPv4 路由和网络连接"};
            }
        }

        local.local_hole_addr_str = mapped.toString();
        Peer peer;
        const auto key = pass == "not" ? std::string() : CryptoUtil::GenerateDeterministicHash(pass);
        if (!exchange(local, key, test, peer) || !handshake(socket, peer, local) || waitForStop(0ms)) return;
        ProxyManager manager;
        require(manager.Init() == 0, "代理工作线程启动失败");
        require(manager.AddProxyNode(&local) != nullptr, "代理启动失败，请检查业务地址、端口占用和加密设置");
        std::unique_lock<std::mutex> lock(mutex);
        snapshot.state = "waiting";
        changed.wait(lock, [&] { return cancelled; });
    }

    const std::shared_ptr<UdpTrafficStats> stats = std::make_shared<UdpTrafficStats>();
    std::mutex mutex;
    std::condition_variable changed;
    bool cancelled = false, pending = false, producer = false;
    std::string submitted;
    Snapshot snapshot;
    std::thread worker;
};
} // namespace

extern "C" {
const char* utp_default_ipv4(void)
{
    try {
        thread_local std::string result;
        result = defaultIPv4();
        return result.c_str();
    } catch (...) {
        return "";
    }
}

void* utp_create(const char* json)
{
    if (!json) return nullptr;
    try {
        auto session = std::make_unique<Session>();
        session->start(json);
        return session.release();
    } catch (...) {
        return nullptr;
    }
}

int utp_pair(void* handle, const char* text)
{
    try {
        return handle && text && static_cast<Session*>(handle)->pair(text);
    } catch (...) {
        return 0;
    }
}

int utp_connect(void* handle)
{
    try {
        return handle && static_cast<Session*>(handle)->connect();
    } catch (...) {
        return 0;
    }
}

const char* utp_poll(void* handle)
{
    if (handle) {
        try {
            thread_local std::string result;
            result = static_cast<Session*>(handle)->poll();
            return result.c_str();
        } catch (...) {}
    }
    return R"({"state":"error","error":"无法读取代理状态"})";
}

void utp_stop(void* handle)
{
    try {
        if (handle) static_cast<Session*>(handle)->stop();
    } catch (...) {}
}

void utp_destroy(void* handle)
{
    delete static_cast<Session*>(handle);
}
}

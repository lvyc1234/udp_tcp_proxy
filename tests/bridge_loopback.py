"""在同一进程内测试 Flutter 的 C 接口。用法：python -B tests/bridge_loopback.py <动态库>"""

import argparse
import ctypes
import json
import socket
import struct
import sys
import time
from contextlib import ExitStack
from pathlib import Path

from stun_loopback import reply
from udp_loopback import HOST, Peer, config, exchange, local_socket


def load_library(path):
    lib = ctypes.CDLL(str(path.resolve(strict=True)))
    handle, text = ctypes.c_void_p, ctypes.c_char_p
    for function, result, args in (
        (lib.utp_create, handle, [text]),
        (lib.utp_pair, ctypes.c_int, [handle, text]),
        (lib.utp_connect, ctypes.c_int, [handle]),
        (lib.utp_poll, text, [handle]),
        (lib.utp_stop, None, [handle]),
        (lib.utp_destroy, None, [handle]),
    ):
        function.argtypes, function.restype = args, result
    return lib


def settings(producer, port, mode, stun=None):
    # 和命令行版复用测试参数，但新版客户端无需手填对端业务地址。
    source = config(producer, mode != "test", port, 1, idle_ms=60000)
    values = dict(row.split("=", 1) for row in source.splitlines() if not row.startswith("remote_proxy_"))
    if mode == "test":
        values.update(is_test="1", use_ipv6="0", pair_key="not")
    elif mode == "ipv6":
        values["ipv6_addr_my"] = "::1"
    else:
        values.update(use_ipv6="0", stun_addr=f"{HOST}:{stun.getsockname()[1]}")
        if not producer:
            values["ipv4_addr_my"] = "127.0.0.2" if sys.platform.startswith("linux") else HOST
    return values


class Bridge:
    def __init__(self, stack, lib, values):
        self.lib = lib
        self.handle = lib.utp_create(json.dumps(values).encode("utf-8"))
        if not self.handle:
            raise RuntimeError("utp_create returned NULL")
        stack.callback(lib.utp_destroy, self.handle)

    def poll(self):
        data = self.lib.utp_poll(self.handle)
        if not data or b"loopback-seed-" in data or b"loopback-test-only" in data:
            raise AssertionError("missing snapshot or exposed plaintext pairing credentials")
        return json.loads(data)

    def wait(self, state, condition=lambda _: True, timeout=8):
        deadline = time.monotonic() + timeout
        while True:
            info = self.poll()
            if info["state"] == state and condition(info):
                return info
            if info["state"] == "error" or time.monotonic() >= deadline:
                raise AssertionError(f"expected {state}, got {info['state']}: {info['error']}")
            time.sleep(0.01)

    def submit(self, code):
        if self.lib.utp_pair(self.handle, code.encode("utf-8")) != 1:
            raise AssertionError("pairing submission rejected")

    def connect(self):
        if self.lib.utp_connect(self.handle) != 1:
            raise AssertionError("confirmation rejected")

    def stop(self):
        self.lib.utp_stop(self.handle)
        stopped = self.wait("stopped", timeout=4)
        if stopped["code"] or stopped["peer_hole"] or stopped["peer_service"]:
            raise AssertionError("session retained stale pairing details after stop")

    def check_counts(self, state, tx, rx, tx_packets, rx_packets):
        keys = ("tx_bytes", "rx_bytes", "tx_packets", "rx_packets")
        expected = tx, rx, tx_packets, rx_packets
        info = self.wait(state, lambda x: x["tx_packets"] >= tx_packets and x["rx_packets"] >= rx_packets)
        result = tuple(info[key] for key in keys)
        if result != expected:
            raise AssertionError(f"traffic {keys}: expected {expected}, got {result}")


def check_cancel(lib):
    with ExitStack() as stack:
        silent = local_socket(stack)
        port = silent.getsockname()[1]
        bad = Bridge(stack, lib, dict(settings(False, port, "ipv6"), proxy_local_port="0"))
        if not bad.wait("error")["error"]:
            raise AssertionError("missing configuration error")
        invalid = Bridge(stack, lib, dict(settings(False, port, "ipv4", silent), ipv4_addr_my="::1"))
        if not invalid.wait("error")["error"]:
            raise AssertionError("invalid IPv4 interface was silently ignored")

        probing = Bridge(stack, lib, settings(False, port, "ipv4", silent))
        silent.recvfrom(1024)  # 已开始探测，不回复请求，取消不应等待全部 STUN 超时。
        probing.stop()
        pending = Bridge(stack, lib, settings(False, port, "test"))
        pending.wait("pair")
        pending.stop()
        opening = Bridge(stack, lib, settings(False, port, "test"))
        opening.wait("pair")
        opening.submit(f"{HOST}:{port}")
        opening.wait("ready")
        opening.connect()
        opening.wait("opening")
        opening.stop()


def check_cli(lib, executable, producer):
    """交换独立进程产生的真实配对码，确保图形端与命令行端可以互换角色。"""
    with ExitStack() as stack:
        service, client, reserved = [local_socket(stack) for _ in range(3)]
        listener = reserved.getsockname()
        ports = listener[1], service.getsockname()[1]
        native = Bridge(stack, lib, settings(producer, ports[producer], "ipv6"))
        native.code = native.wait("pair")["code"].encode("ascii")
        cli = Peer(stack, executable, "cli", config(not producer, True, ports[not producer], ports[producer]))
        native.submit(cli.code.decode("ascii"))
        if native.wait("ready")["peer_service"] != f"{HOST}:{ports[not producer]}":
            raise AssertionError("incorrect business address from CLI pairing code")
        reserved.close()
        cli.pair(native)
        native.connect()
        cli.ready()
        native.wait("waiting")
        exchange(service, client, listener, b"interop", b"")
        native.check_counts("live", 13 if producer else 7, 7 if producer else 13, 2, 2)
        native.stop()


def run(lib, mode):
    with ExitStack() as stack:
        service, client, reserved, stun = [local_socket(stack) for _ in range(4)]
        listener = reserved.getsockname()
        ports = listener[1], service.getsockname()[1]
        peers = []
        for producer, port in enumerate(ports):
            values = settings(bool(producer), port, mode, stun)
            peer = Bridge(stack, lib, values)
            if mode == "ipv4":
                request, sender = stun.recvfrom(1024)
                if sender[0] != values.get("ipv4_addr_my", HOST):
                    raise AssertionError(f"wrong STUN source {sender}")
                reply(stun, request, sender, struct.pack("!HHHH4s", 1, 8, 1, sender[1], socket.inet_aton(sender[0])))
            info = peer.wait("pair")
            if mode == "ipv4" and (info["local_hole"] != f"{sender[0]}:{sender[1]}" or
                                    (not producer and info["local_ip"] != sender[0])):
                raise AssertionError("reported IPv4 interface/mapping mismatch")
            if mode == "test" and info["code"] != info["local_hole"]:
                raise AssertionError("expected a manual IPv4 address")
            if mode != "test" and not bytes.fromhex(info["code"]):
                raise AssertionError("missing pairing code")
            peers.append((peer, info))

        for index, (peer, _) in enumerate(peers):
            other = peers[1 - index][1]
            if lib.utp_connect(peer.handle):
                raise AssertionError("connected before pairing")
            peer.submit("invalid")
            peer.wait("pair", lambda x: bool(x["error"]))
            peer.submit(other["code"])
            ready = peer.wait("ready")
            declared = "" if mode == "test" else f"{HOST}:{ports[1-index]}"
            if ready["error"] or ready["peer_hole"] != other["local_hole"] or ready["peer_service"] != declared:
                raise AssertionError("incorrect peer metadata after retry")
            peer.submit("")
            cleared = peer.wait("pair")
            if cleared["peer_hole"] or cleared["peer_service"]:
                raise AssertionError("stale peer metadata after cancellation")
            peer.submit(other["code"])
            peer.wait("ready")

        reserved.close()
        a, b = peers[0][0], peers[1][0]
        a.connect()
        b.connect()
        for peer in (a, b):
            peer.check_counts("waiting", 0, 0, 0, 0)
        # 请求已送达服务，尚未收到业务回复，两端都应显示等待响应。
        client.sendto(b"", listener)
        request, source = service.recvfrom(65535)
        if request:
            raise AssertionError("empty request was modified")
        a.check_counts("waiting", 0, 0, 1, 0)
        b.check_counts("waiting", 0, 0, 0, 1)
        # 零长度回复也应使双方从等待响应切换为已验证。
        service.sendto(b"", source)
        response, origin = client.recvfrom(65535)
        if response or origin != listener:
            raise AssertionError("unexpected empty response or source")
        for peer in (a, b):
            peer.check_counts("live", 0, 0, 1, 1)
        payloads = (b"a", b"", bytes(range(256)) * 4, b"tail")
        exchange(service, client, listener, *payloads)
        tx = sum(map(len, payloads))
        rx = tx + len(b"reply:") * sum(bool(data) for data in payloads)
        packets = len(payloads) + 1
        a.check_counts("live", tx, rx, packets, packets)
        b.check_counts("live", rx, tx, packets, packets)
        a.stop()
        b.stop()
        holes = [entry["local_hole"].rsplit(":", 1) for _, entry in peers]

        # 一旦报告 stopped，原业务端口和两个打洞端口应能立即重绑，无需等 destroy。
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as reopened:
            reopened.bind(listener)
        for host, port in holes:
            family = socket.AF_INET6 if mode == "ipv6" else socket.AF_INET
            with socket.socket(family, socket.SOCK_DGRAM) as reopened:
                reopened.bind((host.strip("[]"), int(port)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("--cli", type=Path, help="额外验证与指定命令行程序双向互通")
    parser.add_argument("--rounds", type=int, default=1)
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    library = load_library(args.library)
    check_cancel(library)
    print("PASS: invalid config and cancellation during STUN, pairing and handshake", flush=True)
    if args.cli:
        for role in (False, True):
            check_cli(library, args.cli.resolve(strict=True), role)
        print("PASS: native library and CLI interoperability in both roles", flush=True)
    for iteration in range(args.rounds):
        for transport in ("test", "ipv4", "ipv6"):
            run(library, transport)
            print(f"PASS: round {iteration+1}/{args.rounds}, {transport}: pairing, traffic, shutdown", flush=True)

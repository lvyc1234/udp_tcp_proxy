"""本机 UDP 回归测试。用法：python tests/udp_loopback.py <可执行文件> --rounds 10"""

import argparse
import os
import queue
import re
import select
import socket
import subprocess
import tempfile
import threading
import time
from collections import deque
from contextlib import ExitStack
from pathlib import Path


HOST = "127.0.0.1"
IDLE_MS = 500


def config(producer, encrypted, local, remote, idle_ms=IDLE_MS, host=HOST):
    # 隧道只走 ::1，业务走 IPv4 或 IPv6 回环。无需 STUN、地址查询或真实配对信息。
    return f"""is_producer={int(producer)}
use_ipv6=1
ipv6_addr_my=[::1]
local_hole_port=0
pair_key=loopback-test-only
proxy_local_ip={host}
proxy_local_port={local}
remote_proxy_ip={host}
remote_proxy_port={remote}
udp_client_idle_ms={idle_ms}
reliable_type=-1
encrypt_type={0 if encrypted else -1}
custom_agreed_key_gen={int(encrypted)}
cryptor_seed_my=loopback-seed-{int(producer)}
cryptor_seed_peer=loopback-seed-{int(not producer)}
"""


def isolated_dir(stack):
    # GetLogPath 会查找 ../log 和 ../../log，两层父目录都必须在本次测试内。
    folder = Path(stack.enter_context(tempfile.TemporaryDirectory())) / "run" / "bin"
    folder.mkdir(parents=True)
    return folder


class Peer:
    def __init__(self, stack, executable, name, settings):
        folder = isolated_dir(stack)
        (folder / "config.txt").write_text(settings, encoding="ascii")
        # 同时覆盖默认配置发现与显式指定配置路径。
        args = [executable] if name == "producer" else [executable, "config.txt"]
        self.name = name
        self.lines = queue.Queue()
        self.log = deque(maxlen=100)
        self.proc = stack.enter_context(subprocess.Popen(
            args, cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT
        ))
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()
        stack.callback(self.stop)
        self.until(rb"^begin$")
        self.code = self.until(rb"^[0-9a-fA-F]+$")
        self.until(rb"^end$")

    def read(self):
        startup = True
        for line in self.proc.stdout:
            self.log.append(line)
            if startup:
                self.lines.put(line.strip())
                startup = b"AddProxyNode success" not in line and b"AddProxyNode failed" not in line
        self.lines.put(None)

    def diagnostic(self):
        return f"{self.name}, status={self.proc.poll()}\n" + b"".join(self.log.copy()).decode(errors="replace")

    def until(self, pattern):
        deadline = time.monotonic() + 10
        while True:
            try:
                line = self.lines.get(timeout=max(0, deadline - time.monotonic()))
            except queue.Empty:
                raise TimeoutError(f"waiting for {pattern!r}: {self.diagnostic()}") from None
            if line is None:
                raise RuntimeError(f"exited before {pattern!r}: {self.diagnostic()}")
            if re.search(pattern, line):
                return line

    def pair(self, other):
        self.proc.stdin.write(other.code + b"\n")
        self.proc.stdin.flush()

    def ready(self, busy=False):
        line = self.until(rb"AddProxyNode (?:success|failed)")
        if (b"AddProxyNode failed" in line) != busy:
            raise RuntimeError(f"unexpected startup result: {self.diagnostic()}")

    def stop(self):
        if self.proc.poll() is None:
            self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
            raise
        finally:
            self.reader.join()
        # 启动失败本身也可能返回 1，不能据此漏掉检测器的报错。
        if any(b"Sanitizer:" in line or b"runtime error:" in line for line in self.log):
            raise RuntimeError(self.diagnostic())

    def check_exit(self, expected):
        if self.proc.returncode != expected:
            raise RuntimeError(f"expected status {expected}: {self.diagnostic()}")


def local_socket(stack, host=HOST):
    family = socket.AF_INET6 if host == "::1" else socket.AF_INET
    sock = stack.enter_context(socket.socket(family, socket.SOCK_DGRAM))
    if os.name == "nt":
        sock.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
    sock.bind((host, 0))
    sock.settimeout(3)
    return sock


def exchange(service, client, listener, *payloads):
    # 连续发送后再读，逐包检查边界和顺序。零长度报文也要收到零长度回复。
    for data in payloads:
        client.sendto(data, listener)
    for index, data in enumerate(payloads):
        request, address = service.recvfrom(65535)
        if request != data or address[0] != listener[0]:
            raise AssertionError(f"unexpected request #{index} at service")
        service.sendto(b"reply:" + request if request else b"", address)
    for index, data in enumerate(payloads):
        reply, origin = client.recvfrom(65535)
        if reply != (b"reply:" + data if data else b"") or origin[:2] != listener[:2]:
            raise AssertionError(f"unexpected response #{index} at client")


def run(executable, encrypted, busy=False, packets=0, host=HOST):
    with ExitStack() as stack:
        service, first, second, reserved = [local_socket(stack, host) for _ in range(4)]
        port = service.getsockname()[1]
        listener = reserved.getsockname()
        producer = Peer(stack, executable, "producer", config(True, encrypted, port, listener[1], host=host))
        consumer = Peer(stack, executable, "consumer", config(False, encrypted, listener[1], port, host=host))
        if not busy:
            reserved.close()
        producer.pair(consumer)
        consumer.pair(producer)
        producer.ready()
        consumer.ready(busy)
        if busy:
            consumer.proc.wait(timeout=5)
        else:
            # 不等启动宽限期、不重试，确保首包在两个方向都能到达。
            exchange(service, first, listener, b"")
            exchange(service, first, listener, b"x", bytes(range(256)) * 4, b"yz", b"", b"a" * 1200, b"end")
            exchange(service, first, listener, bytes(range(256)) * 128)
            for index in range(packets):
                exchange(service, first, listener, index.to_bytes(8, "big") + b"z" * 1192)
            second.sendto(b"busy", listener)
            if select.select([service], [], [], 0.1)[0]:
                raise AssertionError("second client took over an active mapping")
            exchange(service, first, listener, b"still active")
            # 映射过期后，在下一个客户端接入前丢弃来自服务端的迟到回复。
            first.sendto(b"delayed", listener)
            data, address = service.recvfrom(65535)
            if data != b"delayed":
                raise AssertionError("unexpected delayed request")
            time.sleep(IDLE_MS / 1000 + 0.15)
            service.sendto(b"late reply", address)
            if select.select([first, second], [], [], 0.1)[0]:
                raise AssertionError("reply sent to expired client")
            exchange(service, second, listener, b"new client")
            for peer in (producer, consumer):
                if peer.proc.poll() is not None:
                    raise RuntimeError(f"unexpected exit: {peer.diagnostic()}")
    # POSIX terminate() 发送 SIGTERM，要求正常退出。Windows 会直接终止进程。
    if os.name != "nt":
        producer.check_exit(0)
    if busy or os.name != "nt":
        consumer.check_exit(1 if busy else 0)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--rounds", type=int, default=1)
    parser.add_argument("--packets", type=int, default=0, help="每轮每种模式额外收发的 1200 字节报文数")
    args = parser.parse_args()
    if args.rounds < 1:
        parser.error("--rounds must be positive")
    if args.packets < 0:
        parser.error("--packets must be nonnegative")
    executable = args.executable.resolve(strict=True)
    with ExitStack() as stack:
        folder = isolated_dir(stack)
        invalid = config(False, False, 4567, 5201, idle_ms=0)
        valid = config(False, False, 4567, 5201)
        for settings, stdin, expected in (
            (invalid, b"", b"udp_client_idle_ms"),
            (valid.replace("reliable_type=-1", "reliable_type=0"), b"", b"reliable_type"),
            (valid, b"", b"Missing remote pairing"),
            (valid, b"ab12\n", b"Incomplete remote pairing"),
        ):
            (folder / "config.txt").write_text(settings, encoding="ascii")
            result = subprocess.run([executable], cwd=folder, input=stdin,
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=5)
            if (result.returncode != 1 or expected not in result.stdout or
                    b"Sanitizer:" in result.stdout or b"runtime error:" in result.stdout):
                raise AssertionError(f"expected {expected!r}: {result.returncode}, {result.stdout!r}")
    print("PASS: invalid configuration and early exits", flush=True)
    run(executable, encrypted=False, busy=True)
    print("PASS: occupied UDP port", flush=True)
    for encrypted in (False, True):
        run(executable, encrypted, host="::1")
        print(f"PASS: IPv6 loopback, encrypted={encrypted}", flush=True)
    for i in range(args.rounds):
        for encrypted in (False, True):
            run(executable, encrypted, packets=args.packets)
            print(f"PASS: round {i+1}/{args.rounds}, encrypted={encrypted}", flush=True)


if __name__ == "__main__":
    main()

"""离线验证 IPv4 网卡选择、局域网直连、配对及双向转发。用法：python tests/ipv4_interface.py <可执行文件>"""

import argparse
import queue
import select
import socket
import struct
import subprocess
import sys
import threading
from collections import deque
from contextlib import ExitStack
from pathlib import Path

from stun_loopback import reply
from udp_loopback import HOST, Peer, config, exchange, isolated_dir, local_socket


def settings(server, producer, port, bind, manual, lan=None, encrypted=False):
    base = config(producer, encrypted, port, 1234).replace("use_ipv6=1", "use_ipv6=0")
    text = "".join(line for line in base.splitlines(True) if not line.startswith("remote_proxy_"))
    if producer:
        # 服务端沿用旧格式，故意填入与实际访问端不符的描述。访问端完全省略两项。
        text += "remote_proxy_ip=192.0.2.77\nremote_proxy_port=1234\n"
    if manual:
        text = text.replace("pair_key=loopback-test-only", "pair_key=not")
    if bind is not None:
        text += f"ipv4_addr_my={bind}\n"
    if lan is not None:
        text += f"ipv4_lan={int(lan)}\n"
    if lan and not producer:
        # 局域网直连允许缺少 STUN 配置，也应完全忽略已有配置中的无效值。
        return text + ("stun_addr=unused\n" if manual else "")
    return text + f"stun_addr={HOST}:{server.getsockname()[1]}\n"


class IPv4Peer(Peer):
    def __init__(self, stack, executable, producer, port, bind, manual, lan, encrypted):
        server = local_socket(stack)
        folder = isolated_dir(stack)
        text = settings(server, producer, port, bind, manual, lan, encrypted)
        (folder / "config.txt").write_text(text, encoding="ascii")
        self.name = "producer" if producer else "consumer"
        self.lines = queue.Queue()
        self.log = deque(maxlen=100)
        self.proc = stack.enter_context(subprocess.Popen(
            [executable], cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT
        ))
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()
        stack.callback(self.stop)

        bound = self.until(rb"local addr:")
        self.source = HOST if bind in (None, "", "0.0.0.0") else bind
        if lan:
            sender = (self.source, int(bound.rsplit(b":", 1)[1]))
            advertised = self.until(rb"IPv4 LAN direct, local_hole_addr_str:")
            if not advertised.endswith(f":{sender[0]}:{sender[1]}".encode("ascii")) or not sender[1]:
                raise AssertionError(f"unexpected LAN address {advertised!r}")
            if select.select([server], [], [], 0)[0]:
                raise AssertionError("unexpected STUN probe in LAN mode")
        else:
            # STUN 返回实际收到的源 IP 和端口，打洞和业务转发必须复用同一套接字。
            request, sender = server.recvfrom(1024)
            reply(server, request, sender, struct.pack("!HHHH4s", 1, 8, 1, sender[1], socket.inet_aton(sender[0])))
        expected = f"local addr:{bind or '0.0.0.0'}:{sender[1]}".encode("ascii")
        if sender[0] != self.source or not bound.endswith(expected):
            raise AssertionError(f"unexpected IPv4 bind {bound!r}, source {sender!r}")
        if manual:
            line = self.until(rb"^Share this address with the peer: ")
            self.code = line.split()[-1]
            if self.code != f"{sender[0]}:{sender[1]}".encode("ascii"):
                raise AssertionError(f"unexpected manual address {self.code!r}")
        else:
            self.until(rb"^begin$")
            self.code = self.until(rb"^[0-9a-fA-F]+$")
            self.until(rb"^end$")

    def check_ready(self, declared):
        self.ready()
        output = b"".join(self.log.copy())
        if f"will send hole msg from:{self.source},".encode("ascii") not in output:
            raise AssertionError("incorrect source in the hole-punching log")
        if any(value in output for value in (b"192.0.2.77", b"loopback-test-only", b"loopback-seed-")):
            raise AssertionError("legacy address or plaintext key material in the output")
        if declared is None:
            if b"peer-declared" in output or b"equivalent to" in output:
                raise AssertionError("manual pairing must not claim to know the peer's application address")
        elif declared.encode("ascii") not in output:
            raise AssertionError("missing application address from the peer pairing code")


def check_pair(executable, default, manual, lan=None, encrypted=False):
    with ExitStack() as stack:
        service, client, reserved = [local_socket(stack) for _ in range(3)]
        target, listener = service.getsockname()[1], reserved.getsockname()
        # Linux 的回环网段允许使用区别于默认路由地址的来源，其他系统可能要显式配置别名。
        selected = "127.0.0.2" if sys.platform.startswith("linux") else HOST
        a = IPv4Peer(stack, executable, False, listener[1], selected, manual, lan, encrypted)
        b = IPv4Peer(stack, executable, True, target, default, manual, lan, encrypted)
        reserved.close()
        a.pair(b)
        b.pair(a)
        a.check_ready(None if manual else f"peer-declared service:{HOST}:{target}")
        b.check_ready(None if manual else f"peer-declared listener:{HOST}:{listener[1]}")
        exchange(service, client, listener, b"first", b"", b"last")


def check_invalid(executable):
    with ExitStack() as stack:
        server = local_socket(stack)
        folder = isolated_dir(stack)
        invalid = ("127.1", "127.0.0.1:1", "::1", "localhost", "300.1.1.1", "192.0.2.254")
        cases = [(settings(server, False, 4567, bind, True), b"ipv4_addr_my") for bind in invalid]
        valid = settings(server, False, 4567, HOST, True)
        for value in ("", "2", "yes"):
            cases.append((valid + f"ipv4_lan={value}\n", b"ipv4_lan"))
        cases.append((valid.replace("use_ipv6=0", "use_ipv6=1") + "ipv4_lan=1\n", b"ipv4_lan"))
        cases.append((settings(server, False, 4567, "192.0.2.254", True, lan=True), b"ipv4_addr_my"))
        for text, expected in cases:
            (folder / "config.txt").write_text(text, encoding="ascii")
            result = subprocess.run([executable], cwd=folder, input=b"", stdout=subprocess.PIPE,
                                    stderr=subprocess.STDOUT, timeout=6)
            if (result.returncode != 1 or expected not in result.stdout
                    or select.select([server], [], [], 0)[0] or b"local addr:" in result.stdout):
                raise AssertionError(f"expected {expected!r} rejection before STUN: {result.stdout!r}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    binary = parser.parse_args().executable.resolve(strict=True)
    check_invalid(binary)
    print("PASS: reject invalid or unavailable IPv4 before STUN", flush=True)
    for value, use_manual, flag in ((None, False, None), ("", True, None), ("0.0.0.0", False, False)):
        check_pair(binary, value, use_manual, lan=flag, encrypted=not use_manual)
        print(f"PASS: selected IPv4 with default={value!r}, manual={use_manual}", flush=True)
    for use_manual in (False, True):
        for secure in (False, True):
            check_pair(binary, HOST, use_manual, lan=True, encrypted=secure)
            print(f"PASS: LAN without STUN, manual={use_manual}, encrypted={secure}", flush=True)

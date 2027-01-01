"""本机模拟 IPv4 STUN 服务。用法：python tests/stun_loopback.py <可执行文件>"""

import argparse
import select
import socket
import struct
import subprocess
from contextlib import ExitStack
from pathlib import Path

from udp_loopback import HOST, config, isolated_dir, local_socket


COOKIE = 0x2112A442


def address(kind, port):
    ip = int.from_bytes(socket.inet_aton(HOST), "big")
    if kind == 0x0020:  # XOR-MAPPED-ADDRESS
        port ^= COOKIE >> 16
        ip ^= COOKIE
    return struct.pack("!HHHHI", kind, 8, 1, port, ip)


def reply(server, request, sender, attrs):
    header = struct.pack("!HH", 0x0101, len(attrs)) + request[4:20]
    server.sendto(header + attrs, sender)


def check(executable, mode):
    with ExitStack() as stack:
        server, other = local_socket(stack), local_socket(stack)
        folder = isolated_dir(stack)
        settings = config(False, False, 4567, 5201).replace("use_ipv6=1", "use_ipv6=0")
        settings += f"stun_addr={HOST}:{server.getsockname()[1]}\n"
        (folder / "config.txt").write_text(settings, encoding="ascii")
        proc = stack.enter_context(subprocess.Popen(
            [executable], cwd=folder, stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT))
        stack.callback(proc.kill)
        request, sender = server.recvfrom(1024)
        if mode == "xor-retry":
            if request[4:8] != COOKIE.to_bytes(4, "big"):
                raise AssertionError("missing STUN magic cookie")
            if select.select([server], [], [], 0.05)[0] or server.recvfrom(1024) != (request, sender):
                raise AssertionError("expected a delayed retry of the same transaction")
        # 模拟 NAT 映射，只改变端口。测试在配对前结束，不向映射端口发包。
        port = sender[1] % 65535 + 1
        attrs = address(0x0020 if mode == "xor-retry" else 1, port)
        if mode in ("ignored", "rejected", "silent", "symmetric"):
            attrs += address(0x802C if mode == "symmetric" else 5, other.getsockname()[1])
        reply(server, request, sender, attrs)
        if mode in ("ignored", "rejected"):
            change, sender = server.recvfrom(1024)
            if mode == "ignored":
                reply(server, change, sender, attrs)
            else:  # 420 Unknown Attribute
                error = struct.pack("!HHHH", 9, 4, 0, 0x0414)
                server.sendto(struct.pack("!HH", 0x0111, len(error)) + change[4:20] + error, sender)
        elif mode == "symmetric":
            probe, sender = other.recvfrom(1024)
            reply(other, probe, sender, address(1, port % 65535 + 1))

        output = proc.communicate(timeout=6)[0]
        expected = f"local_hole_addr_str:{HOST}:{port}, nat_type:{4 if mode == 'symmetric' else 6}"
        if (proc.returncode != 1 or expected.encode() not in output or b"Missing remote pairing" not in output
                or b"STUN attempt" in output or b"Sanitizer:" in output or b"runtime error:" in output):
            raise AssertionError(f"{mode}: {output!r}")
        if mode in ("xor-retry", "legacy") and select.select([server], [], [], 0)[0]:
            raise AssertionError("unnecessary probe after a mapping-only response")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    binary = parser.parse_args().executable.resolve(strict=True)
    for case in ("legacy", "xor-retry", "ignored", "rejected", "silent", "symmetric"):
        check(binary, case)
        print(f"PASS: STUN {case}", flush=True)

"""离线验证打洞及套接字交接。用法：python tests/udp_handshake.py <可执行文件>"""

import argparse
import os
import re
import select
import subprocess
import time
from contextlib import ExitStack
from pathlib import Path

from udp_loopback import config, isolated_dir, local_socket


def run(executable, case):
    with ExitStack() as stack:
        peer = local_socket(stack, "::1")
        other = local_socket(stack, "::1")
        service = local_socket(stack)
        folder = isolated_dir(stack)
        settings = config(True, False, service.getsockname()[1], 4567)
        settings = re.sub(r"(?m)^pair_key=.*$", "pair_key=not", settings)
        (folder / "config.txt").write_text(settings, encoding="ascii")
        proc = stack.enter_context(subprocess.Popen(
            [executable], cwd=folder, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT
        ))
        stack.callback(proc.kill)
        proc.stdin.write(f"[::1]:{peer.getsockname()[1]}\n".encode("ascii"))
        proc.stdin.flush()

        peer.settimeout(10)
        hello, address = peer.recvfrom(1024)
        peer.settimeout(3)
        if not re.fullmatch(rb"HOLE[0-9a-fA-F]{3}000", hello) or hello[4:7] == b"000":
            raise AssertionError(f"invalid initial handshake: {hello!r}")
        local = hello[4:7]
        remote = b"abc" if local != b"abc" else b"def"
        start = b"HOLE" + remote + b"000"
        proof = b"HOLE" + remote + local
        ack = b"HOLE" + local + remote

        if case == "lost-hello":
            # 丢弃初包，等待重发。首个到达代理的报文已经携带本端 ID。
            if peer.recvfrom(1024) != (hello, address):
                raise AssertionError("expected hello retransmission")
        elif case == "legacy":
            # 旧版先发送 000，再学习本端 ID，重复初包不应造成连续应答。
            for _ in range(8):
                peer.sendto(start, address)
            if peer.recvfrom(1024) != (ack, address):
                raise AssertionError("incorrect response to legacy hello")
        elif case == "reordered":
            # 上一轮留下的初包只能作为候选。有效确认中的 ID 优先。
            peer.sendto(b"HOLE123000", address)
            if peer.recvfrom(1024) != (b"HOLE" + local + b"123", address):
                raise AssertionError("missing candidate response")
        elif case == "invalid":
            other.sendto(proof, address)
            peer.sendto(b"HOLEzzz" + local, address)
            peer.sendto(b"HOLE" + remote + remote, address)
            peer.sendto(b"unrelated", address)
        if select.select([peer, other, service], [], [], 0.05)[0]:
            raise AssertionError("unexpected response before confirmation")

        peer.sendto(proof, address)
        if case == "lost-ack":
            # 模拟两份确认同时丢失。对方按原间隔重发后，只允许补发一次。
            for _ in range(2):
                if peer.recvfrom(1024) != (ack, address):
                    raise AssertionError("missing initial acknowledgement")
            time.sleep(1)
            peer.sendto(proof, address)
            peer.sendto(proof, address)
        # 不等待应用就绪，验证接收线程把紧邻确认的首个业务包留给转发层。
        peer.sendto(b"first", address)
        first, upstream = service.recvfrom(1024)
        if first != b"first":
            raise AssertionError(f"expected first datagram, got {first!r}")
        service.sendto(b"reply", upstream)
        for confirmations in range(3):
            packet, origin = peer.recvfrom(1024)
            if origin != address or packet not in (ack, b"reply"):
                raise AssertionError(f"unexpected tunnel output: {packet!r}")
            if packet == b"reply":
                if not confirmations or (case == "lost-ack" and confirmations != 1):
                    raise AssertionError("missing final acknowledgement")
                break
        else:
            raise AssertionError("excess handshake responses")

        # 旧版末包可能是原样反射，迟到的握手不能泄漏给服务。相似的业务包须保留。
        other.sendto(b"wrong source", address)
        for payload in (proof, start, ack, b"HOLEfffeee", b"end"):
            peer.sendto(payload, address)
        for expected in (b"HOLEfffeee", b"end"):
            if service.recvfrom(1024) != (expected, upstream):
                raise AssertionError("control packet leaked or application datagram lost")
        proc.terminate()
        output = proc.communicate(timeout=5)[0]
        if ((os.name != "nt" and proc.returncode != 0) or
                b"Sanitizer:" in output or b"runtime error:" in output):
            raise AssertionError(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    binary = parser.parse_args().executable.resolve(strict=True)
    for case in ("lost-hello", "lost-ack", "legacy", "reordered", "invalid"):
        run(binary, case)
        print(f"PASS: UDP handshake {case}", flush=True)

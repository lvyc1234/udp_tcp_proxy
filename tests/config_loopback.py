"""回环验证配置和配对输入。用法：python tests/config_loopback.py <可执行文件>"""

import argparse
import queue
import subprocess
import threading
from collections import deque
from contextlib import ExitStack
from pathlib import Path

from udp_loopback import Peer, config, exchange, isolated_dir, local_socket


def manual(settings):
    return settings.replace("pair_key=loopback-test-only", "pair_key=not")


class ManualPeer(Peer):
    def __init__(self, stack, executable, name, settings):
        folder = isolated_dir(stack)
        # 首行 is_producer=0 若被 BOM 隐去，消费者会误用生产者角色。
        (folder / "peer.conf").write_text(manual(settings), encoding="utf-8-sig")
        self.name = name
        self.lines = queue.Queue()
        self.log = deque(maxlen=100)
        self.proc = stack.enter_context(subprocess.Popen(
            [executable, "peer.conf"], cwd=folder, stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT))
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()
        stack.callback(self.stop)
        address = self.until(rb"^Share this address with the peer: \[::1\]:[1-9][0-9]*$")
        port = address.rsplit(b":", 1)[1].decode("ascii")
        self.code = f"【：：１】：{port}\r".encode("gbk" if name == "producer" else "utf-8")


def check_pair(executable, peer):
    with ExitStack() as stack:
        service, client, reserved = [local_socket(stack) for _ in range(3)]
        target, listener = service.getsockname()[1], reserved.getsockname()
        a = peer(stack, executable, "consumer", config(False, False, listener[1], target))
        # 明文转发时，一方保留了未使用的种子也应该能配对。
        settings = config(True, False, target, listener[1]).replace("custom_agreed_key_gen=0", "custom_agreed_key_gen=1")
        b = peer(stack, executable, "producer", settings)
        reserved.close()
        if peer is Peer:
            b.code = b" \t" + b.code[:17] + b" " + b.code[17:] + b"\r"
        a.pair(b)
        b.pair(a)
        a.ready()
        b.ready()
        exchange(service, client, listener, b"first")


def check_errors(executable):
    # 启用加密时，同样的种子不匹配必须在打洞前报告。
    with ExitStack() as stack:
        a = Peer(stack, executable, "consumer", config(False, True, 4567, 5201))
        settings = config(True, True, 5201, 4567).replace("loopback-seed-1", "different-test-seed")
        b = Peer(stack, executable, "producer", settings)
        a.pair(b)
        b.pair(a)
        for endpoint in (a, b):
            endpoint.until(rb"cryptor_seed_.*not match.*pair fail")
            endpoint.proc.wait(timeout=5)
            endpoint.check_exit(1)
    valid = config(False, False, 4567, 5201)
    cases = [
        (valid.replace("is_producer=0", "is_producer="), b"", b"is_producer"),
        (valid.replace("proxy_local_ip=127.0.0.1", "proxy_local_ip=127.1"), b"", b"proxy_local_ip"),
        (valid, b"zz" * 41, b"Invalid remote pairing"),
    ]
    for address in (b"::1:4567", b"[::1]", b"[::1]:0", b"[::1]:65536", b"[::1]:7x", b"127.0.0.1:4567"):
        cases.append((manual(valid), address, b"Invalid remote UDP address"))
    for settings, line, expected in cases:
        with ExitStack() as stack:
            folder = isolated_dir(stack)
            (folder / "config.txt").write_text(settings, encoding="utf-8-sig")
            result = subprocess.run([executable], cwd=folder, input=line + b"\n",
                                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=5)
            if (result.returncode != 1 or expected not in result.stdout or b"waiting hole" in result.stdout
                    or b"Sanitizer:" in result.stdout or b"runtime error:" in result.stdout):
                raise AssertionError(f"{line!r} expected {expected!r}: {result.stdout!r}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    binary = parser.parse_args().executable.resolve(strict=True)
    check_errors(binary)
    check_pair(binary, ManualPeer)
    check_pair(binary, Peer)
    print("PASS: configuration, manual addresses and pairing text")

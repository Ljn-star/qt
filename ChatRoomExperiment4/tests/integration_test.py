#!/usr/bin/env python3
"""End-to-end network test for the Qt chat room server."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import time
import uuid
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SERVER = ROOT / "build-ChatRoomExperiment4" / "server" / "debug" / "ChatServer.exe"
RESULTS = ROOT / "ChatRoomExperiment4" / "test-results"
PORT = 45741


class ChatSocket:
    def __init__(self, name: str) -> None:
        self.name = name
        self.socket = socket.create_connection(("127.0.0.1", PORT), timeout=3)
        self.socket.settimeout(0.15)
        self.buffer = b""
        self.packets: list[dict] = []

    def send(self, packet: dict) -> None:
        data = json.dumps(packet, ensure_ascii=False, separators=(",", ":"))
        self.socket.sendall(data.encode("utf-8") + b"\n")

    def _read_available(self) -> None:
        while True:
            try:
                chunk = self.socket.recv(65536)
            except socket.timeout:
                break
            except ConnectionResetError:
                break
            if not chunk:
                break
            self.buffer += chunk

        while b"\n" in self.buffer:
            line, self.buffer = self.buffer.split(b"\n", 1)
            if line.strip():
                self.packets.append(json.loads(line.decode("utf-8")))

    def wait_for(self, predicate, timeout: float = 4.0, label: str = "") -> dict:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            self._read_available()
            for index, packet in enumerate(self.packets):
                if predicate(packet):
                    return self.packets.pop(index)
            time.sleep(0.03)
        raise AssertionError(f"{self.name}: 等待超时 {label}")

    def clear(self) -> None:
        self._read_available()
        self.packets.clear()

    def close(self) -> None:
        try:
            self.socket.close()
        except OSError:
            pass


def wait_until(predicate, timeout: float = 5.0) -> None:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if predicate():
            return
        time.sleep(0.05)
    raise AssertionError("条件等待超时")


def start_server(log_path: Path) -> subprocess.Popen:
    env = os.environ.copy()
    qt_bin = r"C:\Qt\6.11.2\mingw_64\bin"
    mingw_bin = r"C:\Qt\Tools\mingw1310_64\bin"
    env["PATH"] = qt_bin + os.pathsep + mingw_bin + os.pathsep + env["PATH"]
    log_path.parent.mkdir(parents=True, exist_ok=True)
    if log_path.exists():
        log_path.unlink()

    process = subprocess.Popen(
        [
            str(SERVER),
            "--headless",
            "--auto-start",
            "--port",
            str(PORT),
            "--log-file",
            str(log_path),
            "--auto-quit-after",
            "60000",
        ],
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    def ready() -> bool:
        if process.poll() is not None:
            return False
        try:
            with socket.create_connection(("127.0.0.1", PORT), timeout=0.2):
                return True
        except OSError:
            return False

    wait_until(ready, 8)
    return process


def login(client: ChatSocket, name: str) -> None:
    client.send({"type": "login", "name": name})
    packet = client.wait_for(
        lambda p: p.get("type") == "login_ok", label=f"{name} login_ok"
    )
    assert packet.get("name") == name


def wait_user_count(client: ChatSocket, count: int) -> list[str]:
    packet = client.wait_for(
        lambda p: p.get("type") == "users" and p.get("online") == count,
        timeout=5,
        label=f"{client.name} users={count}",
    )
    return packet["users"]


def message_with_id(message_id: str):
    return lambda packet: (
        packet.get("type") == "message"
        and packet.get("clientMessageId") == message_id
    )


def main() -> int:
    if not SERVER.exists():
        raise FileNotFoundError(f"未找到服务端程序：{SERVER}")

    RESULTS.mkdir(parents=True, exist_ok=True)
    log_path = RESULTS / "server-integration.log"
    summary: list[str] = []
    server = start_server(log_path)
    clients: list[ChatSocket] = []

    try:
        a = ChatSocket("Alice")
        clients.append(a)
        login(a, "Alice")

        b = ChatSocket("Bob")
        clients.append(b)
        login(b, "Bob")
        assert wait_user_count(a, 2) == ["Alice", "Bob"]

        c = ChatSocket("Chen")
        clients.append(c)
        login(c, "Chen")
        for client in clients:
            users = wait_user_count(client, 3)
            assert users == ["Alice", "Bob", "Chen"]
        summary.append("PASS 3 个客户端同时在线，用户列表均同步为 Alice/Bob/Chen")

        for client in clients:
            client.clear()
        broadcast_id = str(uuid.uuid4())
        a.send(
            {
                "type": "message",
                "scope": "broadcast",
                "text": "广播测试：三位客户端均在线",
                "clientMessageId": broadcast_id,
            }
        )
        for client in clients:
            packet = client.wait_for(
                message_with_id(broadcast_id), label="broadcast delivery"
            )
            assert packet["sender"] == "Alice"
            assert packet["scope"] == "broadcast"
        summary.append("PASS Alice 的广播消息在三个客户端各出现 1 次")

        a.clear()
        b.clear()
        duplicate_id = str(uuid.uuid4())
        a.send(
            {
                "type": "message",
                "scope": "broadcast",
                "text": "重复消息测试",
                "clientMessageId": duplicate_id,
            }
        )
        b.wait_for(message_with_id(duplicate_id), label="first duplicate source")
        duplicate_ack = a.wait_for(
            lambda p: (
                p.get("type") == "ack"
                and p.get("clientMessageId") == duplicate_id
                and p.get("accepted") is True
            ),
            label="first ack",
        )
        assert duplicate_ack["accepted"] is True
        b.clear()
        c.clear()
        a.send(
            {
                "type": "message",
                "scope": "broadcast",
                "text": "重复消息测试",
                "clientMessageId": duplicate_id,
            }
        )
        duplicate_ack = a.wait_for(
            lambda p: (
                p.get("type") == "ack"
                and p.get("clientMessageId") == duplicate_id
                and p.get("accepted") is False
            ),
            label="duplicate ack",
        )
        assert duplicate_ack["accepted"] is False
        time.sleep(0.4)
        b._read_available()
        c._read_available()
        assert not any(
            packet.get("clientMessageId") == duplicate_id
            for packet in b.packets + c.packets
        )
        summary.append("PASS 相同 clientMessageId 的重复消息被服务端拦截，未再次广播")

        for client in clients:
            client.clear()
        private_id = str(uuid.uuid4())
        b.send(
            {
                "type": "message",
                "scope": "private",
                "target": "Chen",
                "text": "私聊测试：仅 Bob 与 Chen 可见",
                "clientMessageId": private_id,
            }
        )
        c.wait_for(message_with_id(private_id), label="private receiver")
        b.wait_for(message_with_id(private_id), label="private sender")
        time.sleep(0.4)
        a._read_available()
        assert not any(
            packet.get("clientMessageId") == private_id for packet in a.packets
        )
        summary.append("PASS Bob 私聊 Chen，消息未转发给 Alice")

        for client in clients:
            client.clear()
        rapid_ids = [str(uuid.uuid4()) for _ in range(30)]
        for index, message_id in enumerate(rapid_ids):
            a.send(
                {
                    "type": "message",
                    "scope": "broadcast",
                    "text": f"并发消息 {index + 1}",
                    "clientMessageId": message_id,
                }
            )
        for client in clients:
            received: set[str] = set()
            deadline = time.monotonic() + 8
            while len(received) < len(rapid_ids) and time.monotonic() < deadline:
                client._read_available()
                for packet in client.packets:
                    if (
                        packet.get("type") == "message"
                        and packet.get("clientMessageId") in rapid_ids
                    ):
                        received.add(packet["clientMessageId"])
                time.sleep(0.03)
            assert len(received) == len(rapid_ids), (
                f"{client.name} 只收到 {len(received)}/30 条并发消息"
            )
        summary.append("PASS 连续快速发送 30 条消息，三个客户端均无丢失")

        c.close()
        clients.remove(c)
        assert wait_user_count(a, 2) == ["Alice", "Bob"]
        summary.append("PASS Chen 主动退出后，服务端与其他客户端的用户列表同步为 2 人")

        c2 = ChatSocket("Chen-Reconnect")
        clients.append(c2)
        login(c2, "Chen")
        assert wait_user_count(a, 3) == ["Alice", "Bob", "Chen"]
        summary.append("PASS 客户端退出后可重新登录，用户列表恢复为 3 人")

        b.close()
        clients.remove(b)
        assert wait_user_count(a, 2) == ["Alice", "Chen"]
        summary.append("PASS Bob 直接关闭连接模拟异常断开，服务端未崩溃并清理在线用户")

        server.terminate()
        server.wait(timeout=5)
        server = start_server(log_path)
        a2 = ChatSocket("AfterRestart")
        clients.append(a2)
        login(a2, "AfterRestart")
        assert wait_user_count(a2, 1) == ["AfterRestart"]
        summary.append("PASS 服务端关闭后重启，新客户端可重新连接并登录")

        summary_path = RESULTS / "summary.txt"
        summary_path.write_text("\n".join(summary) + "\n", encoding="utf-8")
        print("\n".join(summary))
        return 0
    finally:
        for client in clients:
            client.close()
        if server.poll() is None:
            server.terminate()
            try:
                server.wait(timeout=5)
            except subprocess.TimeoutExpired:
                server.kill()


if __name__ == "__main__":
    sys.exit(main())

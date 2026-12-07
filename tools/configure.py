"""Configure BigWM over an encrypted, one-use LAN session confirmed on USB."""

import argparse
import hashlib
import ipaddress
import re
import secrets
import subprocess
import sys
import tempfile
import tkinter as tk
from pathlib import Path
from tkinter import messagebox, simpledialog
from urllib.parse import urlsplit, urlunsplit

from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from websockets.sync.client import connect
from websockets.exceptions import WebSocketException

from read_pair_frame import read_pair_frame

CONTEXT = b"BigWM Smart Home configuration v2"
TOKEN = re.compile(r"[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+\.[A-Za-z0-9_-]+")
LOCAL = tuple(ipaddress.IPv4Network(net) for net in ("10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16"))


def validate_config(endpoint, token):
    if not 32 <= len(token) <= 511 or not TOKEN.fullmatch(token):
        raise ValueError("请粘贴完整的 Home Assistant 测试令牌。")
    if len(endpoint) >= 192 or not re.fullmatch(r"https://[a-zA-Z0-9.-]+(?::[0-9]{1,5})?", endpoint):
        raise ValueError("请输入 HTTPS 地址，可包含端口。")
    url = urlsplit(endpoint)
    if url.port == 0 or any(not label or len(label) > 63 or label.startswith("-") or label.endswith("-")
                            for label in url.hostname.split(".")):
        raise ValueError("HTTPS 主机名或端口无效。")


class SetupDialog(simpledialog.Dialog):
    def __init__(self, parent, endpoint):
        self.address = endpoint
        super().__init__(parent, title="大万 Smart Home")

    def body(self, frame):
        tk.Label(frame, text="Home Assistant HTTPS 地址").grid(row=0, column=0, sticky="w")
        tk.Label(frame, text="访问令牌").grid(row=1, column=0, sticky="w")
        self.endpoint = tk.Entry(frame, width=50)
        self.endpoint.insert(0, self.address)
        self.token = tk.Entry(frame, width=50, show="*")
        self.endpoint.grid(row=0, column=1, padx=6, pady=5)
        self.token.grid(row=1, column=1, padx=6, pady=5)
        return self.token if self.address else self.endpoint

    def validate(self):
        try:
            validate_config(self.endpoint.get().strip(), self.token.get().strip())
            return True
        except ValueError as error:
            messagebox.showerror("检查连接配置", str(error), parent=self)
            return False

    def apply(self):
        self.result = (self.endpoint.get().strip(), self.token.get().strip())
        self.token.delete(0, tk.END)


def read_usb_frame(sdk, port):
    screenshot = sdk / "tools" / "screenshot.py"
    if not screenshot.is_file():
        raise ValueError("找不到 OneOS 官方截图工具。请指定 SDK 根目录。")
    with tempfile.TemporaryDirectory(prefix="bigwm-pair-") as folder:
        for attempt in range(10):
            target = Path(folder) / f"frame-{attempt}.png"
            result = subprocess.run(
                [sys.executable, str(screenshot), "--port", port, "--out", str(target)],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=40)
            if result.returncode:
                continue
            try:
                return read_pair_frame(target)
            except (OSError, ValueError):
                pass
    raise ValueError("没有检测到配对画面。请在大万上点 Set up from PC 并允许一次。")


def send_config(metadata, endpoint, token):
    page, device_public = metadata
    parsed = urlsplit(page)
    if (parsed.scheme != "http" or not parsed.hostname or not parsed.port or parsed.username or
        parsed.password or parsed.query or parsed.fragment or
        not re.fullmatch(r"/[A-Za-z0-9_/-]+", parsed.path) or
        not any(ipaddress.IPv4Address(parsed.hostname) in net for net in LOCAL)):
        raise ValueError("设备未提供有效的局域网配对地址。")
    client = X25519PrivateKey.generate()
    client_public = client.public_key().public_bytes_raw()
    shared = client.exchange(X25519PublicKey.from_public_bytes(device_public))
    key = hashlib.blake2b(CONTEXT + shared + client_public + device_public, digest_size=32).digest()
    nonce = secrets.token_bytes(12)
    body = ChaCha20Poly1305(key).encrypt(nonce, (endpoint + "\n" + token).encode("ascii"), CONTEXT)
    ws = urlunsplit(("ws", parsed.netloc, parsed.path.rstrip("/") + "/ws", "", ""))
    with connect(ws, origin="http://" + parsed.netloc, proxy=None, compression=None, ping_interval=None,
                 open_timeout=5, close_timeout=2, max_size=4096) as channel:
        channel.send(b"BWM2" + client_public + nonce + body)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk-root", type=Path, required=True)
    parser.add_argument("--port", required=True)
    parser.add_argument("--endpoint", default="", help="Optional HTTPS address. The token is entered in the hidden dialog.")
    args = parser.parse_args()
    try:
        print("等待大万端确认配对。", flush=True)
        metadata = read_usb_frame(args.sdk_root, args.port)
        root = tk.Tk()
        root.withdraw()
        root.attributes("-topmost", True)
        try:
            configuration = SetupDialog(root, args.endpoint).result
        finally:
            root.destroy()
        if not configuration:
            print("已取消设置。", flush=True)
            return 1
        send_config(metadata, *configuration)
        print("配置已加密发送。大万会自动尝试连接 Home Assistant。", flush=True)
        return 0
    except (OSError, ValueError, WebSocketException, subprocess.TimeoutExpired) as error:
        print(f"设置未完成（{type(error).__name__}）。", flush=True)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())

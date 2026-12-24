#!/usr/bin/env python3
"""いまどこロケーターの代わりに、LAN 経由で運用地の見本を JLOG へ送る（docs/lan-link.md）。
使い方: python send_sample_lan.py 登録コード [LIVE|LAST|WAIT|TEST|OFF] [回数] [JLOG の IP アドレス]
アドレスを省くと、同じ LAN にブロードキャストして探す。ほかのファイルは要らない。"""
import datetime
import hashlib
import hmac
import secrets
import socket
import sys
import time

PORT = 17391
PLACE = [
    ("MY_GRIDSQUARE", "PM63ns"), ("MY_DXCC", "339"), ("MY_COUNTRY", "Japan"),
    ("MY_STATE", "38"), ("MY_CNTY", "3806"), ("APP_IMADOKO_CNTY_KIND", "JCC"),
    ("MY_CITY_INTL", "愛媛県西条市"),
    ("MY_POTA_REF", "JP-0146"), ("APP_IMADOKO_POTA_NAME", "石鎚国定公園"),
    ("MY_SOTA_REF", "JA5/EH-001"), ("APP_IMADOKO_SOTA_NAME", "Ishiduchisan (Tengudake)"),
    ("APP_IMADOKO_CHECK", "SOTA"),
]


def message(state):
    fields = [("APP_IMADOKO_PROTOCOL", "1"), ("APP_IMADOKO_STATE", state)]
    if state not in ("OFF", "WAIT"):
        now = datetime.datetime.now(datetime.timezone.utc)
        fields += [("APP_IMADOKO_TIME", now.strftime("%Y%m%dT%H%M%SZ")), *PLACE]
    head = "imadoko-locator <ADIF_VER:5>3.1.7 <PROGRAMID:7>IMADOKO <PROGRAMVERSION:5>0.7.0 <EOH>\n"
    body = "".join(f"<{name}:{len(value.encode())}>{value} " for name, value in fields)
    return head + body + "<EOR>\n"


def main():
    code = sys.argv[1].upper().replace("-", "").replace(" ", "").translate(str.maketrans("OIL", "011"))
    state = sys.argv[2].upper() if len(sys.argv) > 2 else "LIVE"
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    target = sys.argv[4] if len(sys.argv) > 4 else "255.255.255.255"
    key = hmac.new(b"imadoko-lan-1", code.encode(), hashlib.sha256).digest()

    def seal(body):
        return b"IMADOKO-LAN1 " + hmac.new(key, body.encode(), hashlib.sha256).hexdigest()[:32].encode() + b"\n" + body.encode()

    def ask(s, body, to, want):
        """送って、2 秒以内に届いた正しい返事と、その送り主を返す。"""
        s.sendto(seal(body), to)
        end = time.monotonic() + 2
        while (left := end - time.monotonic()) > 0:
            s.settimeout(left)
            try:
                data, sender = s.recvfrom(4096)
            except (TimeoutError, ConnectionResetError):
                continue
            text = data.partition(b"\n")[2].decode("utf-8", "replace")
            if hmac.compare_digest(seal(text), data) and text.startswith(want):
                return text, sender
        return None, None

    nonce, device = secrets.token_hex(16), "5a5a5a5a5a5a5a5a"
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        answer, jlog = ask(s, f"HELLO {device} {nonce}\n見本", (target, PORT), f"WELCOME {nonce} ")
        if not answer:
            sys.exit("JLOG の返事がありません。登録コード、LAN の受け取りの設定、ファイアウォールを確かめてください。")
        first, _, name = answer.partition("\n")
        session = first.split(" ")[2]
        print(f"見つかりました: {name} {jlog[0]}")
        for i in range(count):
            if i:
                time.sleep(5)
            head = f"{nonce} {session} {i + 1}\n"
            answer, _ = ask(s, "PLACE " + head + message(state), jlog, "ACK " + head)
            print(state, "届きました" if answer else "返事がありません")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main()

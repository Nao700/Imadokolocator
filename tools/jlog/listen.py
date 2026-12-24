#!/usr/bin/env python3
"""Shows what いまどこロケーター sends to JLOG. Stop JLOG first: it uses the same port.

  python tools/jlog/listen.py                    from this PC
  python tools/jlog/listen.py --lan              from the LAN; prints the code to type in
  python tools/jlog/listen.py --lan CODE         the same with the code of before
"""
import argparse
import hashlib
import hmac
import secrets
import socket
import time

LETTERS = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"


def fields(message: bytes) -> dict[str, str]:
    """The fields of an ADI record. Lengths count bytes of UTF-8."""
    out, i = {}, message.upper().find(b"<EOH>") + 5
    while (i := message.find(b"<", i)) >= 0 and (end := message.find(b">", i)) >= 0:
        name, _, size = message[i + 1 : end].partition(b":")
        i = end + 1
        if name.upper() == b"EOR":
            break
        if size.isdigit():
            out[name.decode("ascii").upper()] = message[i : i + int(size)].decode("utf-8")
            i += int(size)
    return out


def check_letter(code: str) -> str:
    return LETTERS[sum((i + 1) * LETTERS.index(c) for i, c in enumerate(code[:15])) % 31]


def make_code() -> str:
    code = "".join(secrets.choice(LETTERS) for _ in range(15))
    code += check_letter(code)
    return "-".join(code[i : i + 4] for i in range(0, 16, 4))


def normalize(code: str) -> str:
    code = code.upper().replace("-", "").replace(" ", "").translate(str.maketrans("OIL", "011"))
    if len(code) != 16 or set(code) - set(LETTERS) or code[15] != check_letter(code):
        raise SystemExit("not a code: " + code)
    return code


class LanReceiver:
    """The receiving side of docs/lan-link.md."""

    def __init__(self, code: str, name: str):
        self.key = hmac.new(b"imadoko-lan-1", normalize(code).encode(), hashlib.sha256).digest()
        self.name = name
        self.sessions: dict[tuple[str, str], dict] = {}  # by device and nonce; never forgotten here

    def seal(self, body: bytes) -> bytes:
        mac = hmac.new(self.key, body, hashlib.sha256).hexdigest()[:32]
        return b"IMADOKO-LAN1 " + mac.encode() + b"\n" + body

    def receive(self, datagram: bytes) -> tuple[bytes, str, bytes]:
        """The answer, the name of the device and its message. Empty when there is none."""
        head, _, body = datagram.partition(b"\n")
        if len(datagram) > 4096 or not hmac.compare_digest(self.seal(body), datagram):
            return b"", "", b""
        first, _, rest = body.partition(b"\n")
        match first.decode("ascii").split(" "):
            case ["HELLO", device, nonce]:
                s = self.sessions.setdefault(
                    (device, nonce), {"id": secrets.token_hex(16), "seq": 0, "name": rest.decode("utf-8", "replace")})
                return self.seal(f"WELCOME {nonce} {s['id']}\n{self.name}".encode()), "", b""
            case ["PLACE", nonce, session, seq]:
                for (_, n), s in self.sessions.items():
                    if n == nonce and s["id"] == session and int(seq) > s["seq"]:
                        s["seq"] = int(seq)
                        return self.seal(f"ACK {nonce} {session} {seq}\n".encode()), s["name"], rest
        return b"", "", b""


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--lan", nargs="?", const="", metavar="CODE")
    parser.add_argument("--port", type=int)
    args = parser.parse_args()
    lan = None
    if args.lan is not None:
        code = args.lan or make_code()
        lan = LanReceiver(code, socket.gethostname())
    address = ("0.0.0.0" if lan else "127.0.0.1", args.port or (17391 if lan else 17390))
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(address)
        print("%s:%d" % address, "code " + code if lan else "", flush=True)
        while True:
            try:
                message, sender = s.recvfrom(65535)
            except ConnectionResetError:  # Windows: an answer reached nobody
                continue
            source = ""
            if lan:
                answer, source, message = lan.receive(message)
                if answer:
                    s.sendto(answer, sender)
                if not message:
                    continue
                source = f"{source} ({sender[0]})"
            print(time.strftime("%H:%M:%S"), source, len(message), "bytes", fields(message), flush=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass

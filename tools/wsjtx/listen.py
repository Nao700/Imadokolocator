#!/usr/bin/env python3
"""Stands in for WSJT-X and shows the grid locators that いまどこロケーター sends to it.

The app looks for a process called wsjtx.exe, so run this with a copy of
python.exe of that name, made in the folder of python.exe:

  wsjtx.exe tools/wsjtx/listen.py
"""
import socket
import struct
import time


def parse(datagram: bytes) -> tuple[int, int, list[bytes]]:
    """Schema, type and the byte strings of a message."""
    magic, schema, kind = struct.unpack_from(">III", datagram)
    if magic != 0xADBCCBDA:
        raise ValueError("not a message of WSJT-X")
    strings, i = [], 12
    while i < len(datagram):
        (size,) = struct.unpack_from(">I", datagram, i)
        strings.append(datagram[i + 4 : i + 4 + size])
        i += 4 + size
    return schema, kind, strings


def main() -> None:
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("0.0.0.0", 0))  # a port chosen by the system, like WSJT-X
        print("port", s.getsockname()[1], flush=True)
        while True:
            print(time.strftime("%H:%M:%S"), *parse(s.recvfrom(65535)[0]), flush=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass

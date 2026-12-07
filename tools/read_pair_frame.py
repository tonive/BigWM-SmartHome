"""Decode temporary public pairing metadata from a locally captured OneOS PNG."""

import struct
import zlib


def read_pair_frame(path):
    image = path.read_bytes()
    if image[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("Expected a OneOS PNG screenshot")
    chunks = []
    offset = 8
    while offset + 12 <= len(image):
        size, kind = struct.unpack_from(">I4s", image, offset)
        data = image[offset + 8:offset + 8 + size]
        offset += size + 12
        if kind == b"IHDR":
            width, height, depth, color, comp, filt, interlace = struct.unpack(">IIBBBBB", data)
            if (width, height, depth, color, comp, filt, interlace) != (800, 480, 8, 2, 0, 0, 0):
                raise ValueError("Unexpected OneOS screen format")
        elif kind == b"IDAT":
            chunks.append(data)
        elif kind == b"IEND":
            break
    stride = 800 * 3 + 1
    pixels = zlib.decompress(b"".join(chunks))
    if len(pixels) != stride * 480:
        raise ValueError("Incomplete OneOS screen")
    values = []
    for index in range(264):
        x = 32 + (index % 32) * 23
        y = 160 + (index // 32) * 26
        if pixels[y * stride]:
            raise ValueError("Unexpected OneOS row filter")
        start = y * stride + 1 + x * 3
        red, green, blue = pixels[start:start + 3]
        digit = (red + 8) // 17
        if abs(green - 84) > 8 or abs(blue - 159) > 8 or abs(red - digit * 17) > 6:
            raise ValueError("未在 7B 屏幕找到已授权的配对画面。")
        values.append(digit)
    data = bytes(a * 16 + b for a, b in zip(values[::2], values[1::2]))
    if data[:4] != b"BWP1" or not 1 <= data[4] <= 95 or not any(data[100:]):
        raise ValueError("配对画面校验失败。")
    return data[5:5 + data[4]].decode("ascii"), data[100:]

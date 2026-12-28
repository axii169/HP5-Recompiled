"""Build the Russian Xbox 360 resource set from the user's PC archives."""

import argparse
import collections
import os
import re
import shutil
import struct
import subprocess
import tempfile
import threading
import wave
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass
from pathlib import Path
from zipfile import ZipFile

import numpy as np
from PIL import Image


ROOT = Path(__file__).resolve().parents[1]
ARCHIVES = ("data.big", "data2.big", "data3.big", "movies.big", "movies2.big", "music.big")
FONT_FILES = ("ascender_uni_211.xfn", "miraphor.xfn")
CONTROL_TOKEN = re.compile(r"\\\[([A-Z0-9_]+)\\\]")
XBOX_CONTROL_ALIASES = {
    "BUTTON_MP_FORWARD": "BUTTON_SELECT",
    "BUTTON_PS2_SELECT": "BUTTON_MAP",
    "DISCOVERY_LOOKAROUND": "BUTTON_MOVE_CONTROL",
    "VIEW_BUTTON": "BUTTON_DISCOVERY_HOLD",
}


def align(value, boundary):
    return (value + boundary - 1) & -boundary


def u32(data, offset, order=">"):
    return struct.unpack_from(order + "I", data, offset)[0]


def words(data, offset, count, order=">"):
    return struct.unpack_from(f"{order}{count}I", data, offset)


def packed(values, order=">"):
    return struct.pack(f"{order}{len(values)}I", *values)


class BigArchive:
    def __init__(self, stream):
        self.stream = stream
        header = stream.read(16)
        assert header[:4] in (b"BIGF", b"BIG4")
        self.header = header
        count, table_end = words(header, 8, 2)
        table = stream.read(table_end - 16)
        self.entries = {}
        at = 0
        for _ in range(count):
            offset, size = words(table, at, 2)
            name_end = table.index(0, at + 8)
            name = table[at + 8:name_end].decode("ascii")
            self.entries[name] = offset, size
            at = name_end + 1
        self.footer = table[at:]

    def read(self, name):
        offset, size = self.entries[name]
        self.stream.seek(offset)
        data = self.stream.read(size)
        assert len(data) == size, name
        return data

    def rewrite(self, output, replacements):
        assert replacements.keys() <= self.entries.keys()
        with output.open("wb") as dest:
            # Keep every original sector intact for assets streamed by the game.
            self.stream.seek(0)
            shutil.copyfileobj(self.stream, dest, 4 << 20)
            offsets = self.entries.copy()
            for name, data in replacements.items():
                aligned = align(dest.tell(), 0x8000)
                dest.write(bytes(aligned - dest.tell()))
                offsets[name] = aligned, len(data)
                dest.write(data)
            end = dest.tell()
            dest.seek(0)
            dest.write(self.header[:4] + packed([end], "<") + self.header[8:])
            for name, entry in offsets.items():
                dest.write(packed(entry) + name.encode("ascii") + b"\0")
            dest.write(self.footer)


def decode_rpk(data):
    assert data[:2] == b"\x15\xfb", "Unsupported pack header"
    expected = u32(data, 2)
    at = 6
    result = bytearray()
    while at < len(data):
        cmd = data[at]
        at += 1
        if cmd >= 0xFC:
            result.extend(data[at:at + (cmd & 3)])
            assert len(result) == expected
            return bytes(result)
        if cmd >= 0xE0:
            count = (cmd - 0xDF) * 4
            result.extend(data[at:at + count])
            at += count
            continue
        a = data[at]
        at += 1
        if cmd >= 0xC0:
            b, c = data[at:at + 2]
            at += 2
            literal, length = cmd & 3, ((cmd & 12) << 6) + c + 5
            distance = ((cmd & 16) << 12) + (a << 8) + b + 1
        elif cmd >= 0x80:
            b = data[at]
            at += 1
            literal, length = a >> 6, (cmd & 63) + 4
            distance = ((a & 63) << 8) + b + 1
        else:
            literal, length = cmd & 3, ((cmd & 28) >> 2) + 3
            distance = ((cmd & 96) << 3) + a + 1
        result.extend(data[at:at + literal])
        at += literal
        assert distance <= len(result)
        tail = result[-distance:]
        result.extend((tail * ((length + distance - 1) // distance))[:length])
    raise ValueError("Truncated RefPack stream")


def encode_rpk(data):
    result = bytearray(b"\x15\xfb" + packed([len(data)]))
    at = 0
    while len(data) - at >= 4:
        count = min(112, (len(data) - at) & -4)
        result.append(0xDF + count // 4)
        result.extend(data[at:at + count])
        at += count
    result.append(0xFC + len(data) - at)
    result.extend(data[at:])
    return result


@dataclass
class Asset:
    record: int
    name: str
    start: int
    size: int


def chunks(data, start, end, order):
    while start < end:
        tag, size = struct.unpack_from(order + "4sI", data, start)
        assert 8 <= size <= end - start, (tag, start, size, end)
        yield tag if order == ">" else tag[::-1], start, size
        start += size


class ResourcePack:
    def __init__(self, data, xbox):
        self.data = decode_rpk(data) if xbox else data
        assert self.data[:4] == (b"STRM" if xbox else b"MRTS")
        self.order = ">" if xbox else "<"
        self.assets = {}
        for tag, at, length in chunks(self.data, 8, len(self.data), self.order):
            if tag == b"DATA":
                self.data_header = at
            if tag != b"AGRP":
                continue
            for tag, record, length in chunks(self.data, at + 8, at + length, self.order):
                if tag != b"ASET":
                    continue
                start, size, name_at = words(self.data, record + 24, 3, self.order)
                assert start + size <= len(self.data)
                path = self.data[name_at:self.data.index(0, name_at)].decode("ascii")
                name = path.rsplit("\\", 1)[-1].lower()
                self.assets[name] = Asset(record, name, start, size)

    def read(self, name):
        asset = self.assets[name]
        return self.data[asset.start:asset.start + asset.size]

    def rewrite(self, replacements):
        assert self.order == ">" and replacements.keys() <= self.assets.keys()
        output = bytearray(self.data[:self.data_header + 8])
        previous = len(output)
        for asset in sorted(self.assets.values(), key=lambda item: item.start):
            output.extend(self.data[previous:asset.start])
            start = len(output)
            data = replacements.get(asset.name, self.read(asset.name))
            output.extend(data)
            previous = asset.start + asset.size
            # Keep every following asset's original alignment.
            output.extend(bytes((previous - len(output)) % 128))
            struct.pack_into(">II", output, asset.record + 24, start, len(data))
        output.extend(self.data[previous:])
        struct.pack_into(">I", output, 4, len(output))
        struct.pack_into(">I", output, self.data_header + 4, len(output) - self.data_header)
        return encode_rpk(output)


def text_table(data, order):
    _, version, count = words(data, 0, 3, order)
    assert version == 0x20040519
    keys = [words(data, 12 + i * 8, 2, order) for i in range(count)]
    start = 12 + count * 8
    assert data[start:start + 4] == b"LOCH"
    loc = start + u32(data, start + 4, "<")
    assert data[loc:loc + 4] == b"LOCL"
    length, _, count = words(data, loc + 4, 3, "<")
    index = [u32(data, loc + 16 + 4 * i, "<") for i in range(count)] + [length]
    strings = [data[loc + a:loc + b] for a, b in zip(index, index[1:])]
    return keys, data[start:loc], strings


def translate_text(xbox, pc):
    keys, _, _ = text_table(xbox, ">")
    pc_keys, _, pc_strings = text_table(pc, "<")
    russian = {key: pc_strings[index] for key, index in pc_keys}
    xbox_keys = {key for key, _ in keys}
    print(f"  Text: {len(xbox_keys & russian.keys())} Xbox strings matched", flush=True)
    return replace_control_icons(xbox, rewrite_text_table(xbox, russian))


def rewrite_text_table(data, replacements):
    keys, metadata, strings = text_table(data, ">")
    for key, index in keys:
        if key in replacements:
            strings[index] = replacements[key]
    start = 16 + 4 * len(strings)
    offsets = []
    for item in strings:
        offsets.append(start)
        start += len(item)
    return (
        data[:12 + 8 * len(keys)] + metadata + b"LOCL"
        + packed([start, 0, len(strings), *offsets], "<") + b"".join(strings)
    )


def replace_control_icons(xbox, russian):
    xbox_keys, _, xbox_strings = text_table(xbox, ">")
    ru_keys, _, ru_strings = text_table(russian, ">")
    original = {key: xbox_strings[index].decode("utf-16-le") for key, index in xbox_keys}
    replacements = {}
    for key, index in ru_keys:
        text = ru_strings[index].decode("utf-16-le")
        tokens = list(CONTROL_TOKEN.finditer(text))
        native = [rf"\[{XBOX_CONTROL_ALIASES.get(tag, tag)}\]"
                  for tag in CONTROL_TOKEN.findall(original[key])]
        if key == 0x855D4C5D:  # The title screen renders the button name as plain text.
            text = CONTROL_TOKEN.sub("START", text)
        elif any(token[1].startswith("CONTROL_") for token in tokens):
            if len(tokens) == len(native):
                # The same PC action can use different Xbox icons in different menus.
                for token, icon in reversed(list(zip(tokens, native))):
                    if token[1].startswith("CONTROL_"):
                        text = text[:token.start()] + icon + text[token.end():]
            elif len(tokens) == 1 and native:
                text = text.replace(tokens[0][0], " / ".join(native))
            assert not any(token.startswith("CONTROL_") for token in CONTROL_TOKEN.findall(text)), hex(key)
        elif key == 0x7C8E608E and not tokens:  # Jack Gobstone instructions.
            text = text.replace(" (", r" \[ICON_GOBJACK\] (", 1)
        encoded = text.encode("utf-16-le")
        if encoded != ru_strings[index]:
            replacements[key] = encoded
    print(f"  Text: restored Xbox icons in {len(replacements)} strings", flush=True)
    return rewrite_text_table(russian, replacements)


def font_atlas(source):
    assert source[:4] == b"FntX" and u32(source, 0x14, "<") == 128
    count = struct.unpack_from("<H", source, 10)[0]
    texture_start, descriptor = (u32(source, at, "<") for at in (0x1C, 0x30))
    tex_header = bytearray(source[descriptor:texture_start + 16])
    tex_length, width, height = (u32(tex_header, at, "<") for at in (12, 24, 28))
    assert tex_length == width * height
    image = Image.frombytes("L", (width, height), source[texture_start + 16:texture_start + 16 + tex_length])
    records = [source[128 + i * 16:144 + i * 16] for i in range(count)]
    return image, {struct.unpack_from("<H", row)[0]: row for row in records}


def glyph_bitmap(image, row):
    width, height, x, y = struct.unpack_from("<BBHH", row, 2)
    return image.crop((x, y, x + width, y + height))


def import_x360_font(original, source):
    image, records = font_atlas(source)
    fallback_image, fallback = font_atlas(original)
    width, height = image.size
    atlas = Image.new("L", (width, height + fallback_image.height))
    atlas.paste(image)
    # The donor font stores Cyrillic in the Windows-1251 slots. The PC
    # translation and our menus use Unicode, so remap only the glyph records.
    cyrillic = range(0xC0, 0x100)
    assert all(code in records for code in cyrillic)
    glyphs = {ord(bytes([code]).decode("cp1251")) if code in cyrillic else code: bytearray(row)
              for code, row in records.items()}
    x, y, line = 1, height + 1, 0

    def add_bitmap(code, bitmap, row, rise=0):
        nonlocal x, y, line
        if x + bitmap.width + 1 > width:
            x, y, line = 1, y + line + 2, 0
        atlas.paste(bitmap, (x, y))
        row = bytearray(row)
        struct.pack_into("<BBHH", row, 2, bitmap.width, bitmap.height, x, y)
        row[10] = (row[10] - rise) & 0xFF
        glyphs[code] = row
        x += bitmap.width + 2
        line = max(line, bitmap.height)

    for code in sorted(fallback.keys() - glyphs.keys()):
        add_bitmap(code, glyph_bitmap(fallback_image, fallback[code]), fallback[code])

    dot = glyph_bitmap(image, records[ord(".")])
    dot = dot.crop(dot.getbbox())
    for code, base in ((0x401, 0x415), (0x451, 0x435)):
        # The donor lacks Ё. Use its Е and its period so the accent matches.
        row = glyphs[base]
        letter = glyph_bitmap(image, row)
        rise = dot.height + 1
        bitmap = Image.new("L", (letter.width, letter.height + rise))
        bitmap.paste(letter, (0, rise))
        bitmap.paste(dot, (max(0, letter.width // 4 - dot.width // 2), 0))
        bitmap.paste(dot, (max(0, 3 * letter.width // 4 - dot.width // 2), 0))
        add_bitmap(code, bitmap, row, rise)

    new_height = y + line + 1
    pixels = atlas.crop((0, 0, width, new_height)).tobytes()
    rows = []
    for code, row in sorted(glyphs.items()):
        struct.pack_into("<H", row, 0, code)
        row[11:14] = bytes(3)  # Neither source's kerning indices address the merged glyph table.
        rows.append(row)
    old_table_end = 128 + len(records) * 16
    extra = (len(rows) - len(records)) * 16
    kern, texture_start, descriptor = (u32(source, at, "<") for at in (0x18, 0x1C, 0x30))
    tex_header = bytearray(source[descriptor:texture_start + 16])
    header = bytearray(source[:128])
    struct.pack_into("<H", header, 10, len(rows))
    for at, value in ((0x18, kern), (0x1C, texture_start), (0x30, descriptor)):
        if value:
            struct.pack_into("<I", header, at, value + extra)
    struct.pack_into("<I", tex_header, 4, len(tex_header) + len(pixels))
    struct.pack_into("<I", tex_header, 12, len(pixels))
    struct.pack_into("<I", tex_header, 28, new_height)
    for at in (32, 36):
        struct.pack_into("<H", tex_header, at + 2, new_height)
    result = header + b"".join(rows) + source[old_table_end:descriptor] + tex_header + pixels
    result += bytes(align(len(result), 16) - len(result))
    struct.pack_into("<I", result, 4, len(result))
    return result


def mpeg_granule_size(data, at):
    flags = data[at]
    version, rate = flags >> 6, (flags >> 4) & 3
    assert version in (2, 3) and rate != 3
    channels = 1 if flags & 12 == 12 else 2
    side_bits = 59 if version == 3 else 63
    start = 9 + (4 * channels if version == 3 and data[at + 1] & 128 else 0)
    bit_lengths = 0
    for channel in range(channels):
        bit = start + channel * side_bits
        value = int.from_bytes(data[at + bit // 8:at + bit // 8 + 3], "big")
        bit_lengths += (value >> (12 - bit % 8)) & 0xFFF
    return (start + channels * side_bits + bit_lengths + 7) // 8


def convert_layer3(data, channels, *, bank_padding=False):
    """Adapt SCHl v1a frames to the Xbox bank's SNS v1b framing."""
    output = []
    at = 0
    while at < len(data):
        if not any(data[at:at + min(4, len(data) - at)]):
            if len(data) - at <= 3 or not any(data[at:]):
                break
        flag = data[at]
        if bank_padding and len(data) - at < 16:
            # BNK aligns clip starts and may leave bytes from the platform header.
            if flag == 0 and (at + 1 == len(data) or data[at + 1] >> 6 < 2):
                break
        if flag == 0:
            end = at + 1 + mpeg_granule_size(data, at + 1)
            assert end <= len(data)
            output.append(data[at:end])
        else:
            assert flag == 0xEE and output and output[-1][0] == 0, (flag, at)
            offset, count = struct.unpack_from(">HH", data, at + 1)
            end = at + 5 + 2 * count * channels
            assert end <= len(data)
            granule = output.pop()[1:]
            pcm = data[at + 5:end]
            if channels == 2:
                pcm = b"".join(pcm[i:i + 2] for ch in (0, 2) for i in range(ch, len(pcm), 4))
            output.append(b"\xee" + granule + struct.pack(">HHI", max(0, offset - count), count, 0) + pcm)
        at = end
    return output


def swap_text(text):
    assert len(text) % 2 == 0
    return text.decode("utf-16-le", "surrogatepass").encode("utf-16-be", "surrogatepass")


def speech_metadata(tag, data):
    if tag == b"SUB2":
        return packed([u32(data, 0, "<")]) + swap_text(data[4:])
    if tag == b"LIP1":
        return struct.pack(">HHIH", *struct.unpack_from("<HHIH", data)) + data[10:]
    assert tag == b"MUL2"
    count = u32(data, 0, "<")
    result = bytearray(packed([count]))
    at = 4
    for _ in range(count):
        fields = words(data, at, 4, "<")
        at += 16
        result.extend(packed(fields))
        end = at + fields[-1] * 2
        result.extend(swap_text(data[at:end]))
        at = end
    assert at == len(data)
    return result


def pc_audio_format(header):
    # Both streamed and embedded PC audio store these tags after the
    # extended header.
    format_at = header.rfind(b"\xfd\x80")
    assert format_at >= 0
    tags = {}
    at = format_at + 1
    while header[at] != 0xFF:
        tag, size = header[at:at + 2]
        tags[tag] = int.from_bytes(header[at + 2:at + 2 + size], "big")
        at += 2 + size
    return tags, format_at


def schl_header(bank, offset):
    tag, length = struct.unpack_from("<4sI", bank, offset)
    assert tag == b"SCHl"
    header = bank[offset + 8:offset + length]
    tags, format_at = pc_audio_format(header)
    metadata = {}
    at = 0
    while (at := header.find(b"\x14", at)) >= 0 and at + 6 < format_at:
        if header[at + 1] == 0xff:
            length = int.from_bytes(header[at + 2:at + 6], "big")
            first = at + 6
        else:
            length = header[at + 1]
            first = at + 2
        # This word counts metadata chunks. Gameplay dialogue frequently has
        # HASH, SUB2, TRK1 and LIP1, while movie cues often have just two.
        limit = first + length
        if 12 <= length and limit <= format_at and header[first + 4:first + 8] == b"HASH":
            count = u32(header, first, "<")
            at = first + 4
            for _ in range(count):
                name, size = struct.unpack_from("<4sI", header, at)
                end = at + 8 + size
                assert end <= limit
                if name in (b"SUB2", b"LIP1", b"MUL2"):
                    metadata[name] = speech_metadata(name, header[at + 8:end])
                at = end
            assert at == limit
            break
        at += 1
    return tags, metadata


class SpeechDecoder:
    def __init__(self, executable, directory):
        self.executable = executable
        self.directory = directory

    def decode(self, track, *, sns_config=None):
        stem = self.directory / str(threading.get_ident())
        if sns_config is None:
            source = stem.with_suffix(".asf")
            source.write_bytes(track)
        else:
            source = stem.with_suffix(".snr")
            source.write_bytes(packed(sns_config))
            stem.with_suffix(".sns").write_bytes(track)
        output = stem.with_suffix(".wav")
        subprocess.run([str(self.executable), "-o", str(output), str(source)],
                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, check=True,
                       creationflags=subprocess.CREATE_NO_WINDOW if os.name == "nt" else 0)
        with wave.open(str(output), "rb") as wav:
            if wav.getsampwidth() != 2:
                raise ValueError(f"Expected 16-bit audio from {source.name}")
            data = wav.readframes(wav.getnframes())
            return np.frombuffer(data, dtype="<i2").reshape(-1, wav.getnchannels()), wav.getframerate()


def encode_xas(samples, channels):
    """Encode EA XAS v1 blocks, keeping the PC mix on the front channels."""
    pcm = np.zeros((align(len(samples), 128), channels), dtype=np.int32)
    pcm[:len(samples), :samples.shape[1]] = samples
    groups = pcm.reshape(-1, 128, channels).transpose(0, 2, 1).reshape(-1, channels, 4, 32)
    history = groups[..., :2] & ~15
    values = groups[..., 2:]
    exponent = np.ceil(np.log2(np.maximum(1, np.max(np.abs(values), axis=-1)) / 7))
    exponent = np.clip(exponent, 0, 12).astype(np.int32)
    step = 1 << exponent
    codes = np.clip(np.rint(values / step[..., None]), -8, 7).astype(np.int8)
    error = np.sum((values - codes * step[..., None]) ** 2, axis=-1, dtype=np.int64)

    residual = values - (15 * groups[..., 1:-1] // 16)
    exponent1 = np.ceil(np.log2(np.maximum(1, np.max(np.abs(residual), axis=-1)) / 7))
    exponent1 = np.clip(exponent1, 0, 12).astype(np.int32)
    step1 = 1 << exponent1
    last = history[..., 1]
    codes1 = np.empty_like(codes)
    error1 = np.zeros_like(error)
    for index in range(values.shape[-1]):
        predicted = 15 * last // 16
        code = np.clip(np.rint((values[..., index] - predicted) / step1), -8, 7).astype(np.int32)
        last = np.clip(predicted + code * step1, -32768, 32767)
        difference = (values[..., index] - last).astype(np.int64)
        error1 += difference * difference
        codes1[..., index] = code
    predictor = error1 < error
    exponent = np.where(predictor, exponent1, exponent)
    codes = np.where(predictor[..., None], codes1, codes).astype(np.uint8) & 15
    pairs = (codes[..., ::2] << 4) | codes[..., 1::2]
    headers = np.ascontiguousarray((history[..., 0] & 0xFFF0) | predictor.astype(np.int32)
                                  | (((history[..., 1] & 0xFFF0) | (12 - exponent)) << 16), dtype="<u4")
    output = np.empty((len(groups), channels, 76), dtype=np.uint8)
    output[:, :, :16] = headers.view(np.uint8).reshape(-1, channels, 16)
    output[:, :, 16:] = pairs.transpose(0, 1, 3, 2).reshape(-1, channels, 60)
    return output


def xas_stream(samples, channels):
    frames = encode_xas(samples, channels)
    stream = bytearray()
    for start in range(0, len(frames), 8):
        end = min(start + 8, len(frames))
        count = min(len(samples) - start * 128, (end - start) * 128)
        payload = frames[start:end].tobytes()
        size = len(payload) + 8
        final = end == len(frames)
        padding = -(len(stream) + size) % 64 if final else 0
        stream.extend(packed([(size + padding) | (final << 31), count]))
        stream.extend(payload)
        stream.extend(bytes(padding))
    return stream


def speech_metadata_records(data, rows):
    for offset in sorted({row[0] for row in rows if row[0] != 0xFFFFFFFF}):
        key, length, pointer, count = words(data, offset, 4)
        assert pointer == offset + 12
        at = offset + 16
        contents = {}
        for _ in range(count):
            tag, size = struct.unpack_from(">4sI", data, at)
            contents[tag] = data[at + 8:at + 8 + size]
            at += 8 + size
        assert at == offset + 12 + length
        yield offset, key, contents


def speech_metadata_index(data):
    table_size = u32(data, 0)
    assert table_size % 12 == 0
    return [words(data, at, 3) for at in range(0, table_size, 12)]


def rewrite_speech_metadata(data, edits, replace_tags=()):
    rows = speech_metadata_index(data)
    result = bytearray(data[:u32(data, 0)])
    offsets = {}
    for offset, key, contents in speech_metadata_records(data, rows):
        if key in edits:
            for tag in replace_tags:
                contents.pop(tag, None)
        contents.update(edits.get(key, {}))
        payload = b"".join(tag + packed([len(value)]) + value for tag, value in contents.items())
        start = len(result)
        offsets[offset] = start
        result.extend(packed([key, 4 + len(payload), start + 12, len(contents)]))
        result.extend(payload)
    for i, row in enumerate(rows):
        struct.pack_into(">I", result, 12 * i, offsets.get(row[0], row[0]))
    return result


def translate_speech(xbox_pack, xbox_audio, pc_pack, pc_audio, decoder, jobs):
    names = {Path(asset).suffix: asset for asset in xbox_pack.assets}
    xb_header = xbox_pack.read(names[".sdh"])
    pc_header = pc_pack.read(next(n for n in pc_pack.assets if n.endswith(".sdh")))
    xb_rows = [words(xb_header, 4 + 20 * i, 5) for i in range(u32(xb_header, 0))]
    pc_rows = [words(pc_header, 4 + 12 * i, 3, "<") for i in range(u32(pc_header, 0, "<"))]
    russian = {key: (at, ms) for at, ms, key in pc_rows}
    # Cinematics use different IDs for their platform mixes. Pair them by
    # position only when the banks have the same sequence of clip durations.
    aliases = {}
    if len(xb_rows) == len(pc_rows):
        mismatched = [(x[2], y[2]) for x, y in zip(xb_rows, pc_rows) if x[2] != y[2]]
        equal_durations = [x[1] for x in xb_rows] == [y[1] for y in pc_rows]
        if equal_durations or (len(mismatched) == 1 and mismatched[0] == (xb_rows[0][2], pc_rows[0][2])):
            aliases = dict(mismatched)
    offsets = sorted({x[0] for x in xb_rows} | {len(xbox_audio)})
    ends = dict(zip(offsets, offsets[1:]))
    pc_offsets = sorted({row[0] for row in pc_rows} | {len(pc_audio)})
    pc_ends = dict(zip(pc_offsets, pc_offsets[1:]))

    def translate(row):
        at, ms, key, config, endpoint = row
        metadata_id = aliases.get(key, key)
        match = russian.get(metadata_id)
        if match is None:
            return ms, key, config, endpoint, xbox_audio[at:ends[at]], metadata_id, None
        pc_at, ms = match
        _, metadata = schl_header(pc_audio, pc_at)
        samples, rate = decoder.decode(memoryview(pc_audio)[pc_at:pc_ends[pc_at]])
        channels = max(samples.shape[1], ((config >> 18) & 63) + 1)
        stream = xas_stream(samples, channels)
        config = (config & 0xF0000000) | 0x04000000 | ((channels - 1) << 18) | rate
        endpoint = (endpoint & 0xC0000000) | len(samples)
        return ms, key, config, endpoint, stream, metadata_id, metadata

    audio = bytearray()
    header = bytearray(xb_header[:4])
    edits = {}
    translated = 0
    for ms, key, config, endpoint, stream, metadata_id, metadata in jobs.map(translate, xb_rows):
        if metadata is not None:
            edits[metadata_id] = metadata
            translated += 1
        header.extend(packed([len(audio), ms, key, config, endpoint]))
        audio.extend(stream)
        audio.extend(bytes(align(len(audio), 64) - len(audio)))
    if names.get(".dat"):
        assets = {names[".dat"]: rewrite_speech_metadata(xbox_pack.read(names[".dat"]), edits)}
    else:
        assets = {}
    assets[names[".sdh"]] = header
    print(f"  Matched {translated}/{len(xb_rows)} dialogue IDs", flush=True)
    return xbox_pack.rewrite(assets), audio


def translate_embedded(xbox, pc, decoder, jobs):
    assert pc[:4] == b"BNKl" and pc[4] == 5
    count = struct.unpack_from("<H", pc, 6)[0]
    headers = [at + u32(pc, at, "<") for at in range(20, 20 + count * 4, 4)]
    tracks = {}
    for at in headers:
        assert pc[at:at + 4] == b"PT\0\0"
        marker = pc.index(b"HASH", at + 4, at + 256)
        key = u32(pc, marker + 8, "<")
        # For these short BNK clips, the setup header is at most a few hundred bytes.
        format_start = pc.index(b"\xfd\x80", marker + 12, at + 2048)
        header_end = format_start + 1
        while pc[header_end] != 0xFF:
            header_end += 2 + pc[header_end + 1]
        tags, _ = pc_audio_format(pc[format_start:header_end + 1])
        tracks[key] = tags
    offsets = sorted({tags[0x88] for tags in tracks.values()} | {len(pc)})
    ends = dict(zip(offsets, offsets[1:]))
    count = u32(xbox, 0)
    rows = [words(xbox, 4 + 8 * i, 2) for i in range(count)]
    xbox_offsets = sorted({offset for offset, _ in rows} | {len(xbox)})
    xbox_ends = dict(zip(xbox_offsets, xbox_offsets[1:]))
    def translate(row):
        offset, key = row
        tags = tracks.get(key)
        if not tags:
            return key, xbox[offset:xbox_ends[offset]], False
        config = u32(xbox, offset)
        at = tags[0x88]
        channels = ((config >> 18) & 63) + 1
        assert tags[0xA0] == 0x17 and channels == tags.get(0x82, 1)
        granules = convert_layer3(pc[at:ends[at]], channels, bank_padding=True)
        encoded = b"".join(granules)
        samples = tags[0x85]
        # BNK stores raw EALayer3. Supply the header the decoder needs and
        # write XAS frames back without a streaming packet header.
        block = packed([(len(encoded) + 8) | 0x80000000, samples]) + encoded
        pcm, _ = decoder.decode(block, sns_config=[config, 0x40000000 | samples])
        encoded = encode_xas(pcm, channels).tobytes()
        config = (config & 0xF0FFFFFF) | 0x04000000
        return key, packed([config, len(pcm), len(encoded), len(pcm)]) + encoded, True

    result = bytearray(4 + count * 8)
    struct.pack_into(">I", result, 0, count)
    translated = 0
    for i, (key, data, changed) in enumerate(jobs.map(translate, rows)):
        struct.pack_into(">II", result, 4 + 8 * i, len(result), key)
        result.extend(data)
        translated += changed
    return result, translated, count


def read_pc_localization(directory):
    files = {}
    for path in sorted(directory.glob("*.zip")):
        with ZipFile(path) as zip_file:
            for entry in (n for n in zip_file.namelist() if n.lower().endswith(".big")):
                with zip_file.open(entry) as stream:
                    archive = BigArchive(stream)
                    for name in sorted(archive.entries, key=lambda name: archive.entries[name][0]):
                        if name.endswith(("/ru-ru.str", "/ru-ru_s.sdt")):
                            files[name] = archive.read(name)
    if "game/localised/ru-ru.str" not in files:
        raise ValueError("The supplied PC archives do not contain the Russian localization")
    return files


def link_or_copy(source, destination):
    try:
        os.link(source, destination)
    except OSError:
        shutil.copyfile(source, destination)


def build(pc_files, output, fonts, decoder, jobs):
    xbox_root = ROOT / "assets"
    replacements = collections.defaultdict(dict)
    with (xbox_root / "data.big").open("rb") as stream:
        archive = BigArchive(stream)
        name = "game/localised/en-us.rpk"
        xbox = ResourcePack(archive.read(name), xbox=True)
        pc = ResourcePack(pc_files["game/localised/ru-ru.str"], xbox=False)
        replacements["data.big"][name] = xbox.rewrite({
            "frontend.ltx": translate_text(xbox.read("frontend.ltx"), pc.read("frontend.ltx")),
            **{font: import_x360_font(xbox.read(font), (fonts / font).read_bytes()) for font in FONT_FILES},
        })

    locations = {}
    for archive_name in ARCHIVES:
        with (xbox_root / archive_name).open("rb") as stream:
            for name in BigArchive(stream).entries:
                locations[name] = archive_name
    for name in (n for n in locations if n.endswith("/en-us_s.sdt")):
        root = name.removesuffix("en-us_s.sdt")
        if root == "chapters/frontend/":
            # The PC release ships the same frontend audio in English and Russian.
            continue
        pack_name = root + "en-us.rpk"
        pc_pack = ResourcePack(pc_files[root + "ru-ru.str"], xbox=False)
        with (xbox_root / locations[pack_name]).open("rb") as stream:
            xbox_pack = ResourcePack(BigArchive(stream).read(pack_name), xbox=True)
        with (xbox_root / locations[name]).open("rb") as stream:
            xbox_audio = BigArchive(stream).read(name)
        print(root, flush=True)
        pack, audio = translate_speech(xbox_pack, xbox_audio, pc_pack,
                                      pc_files[root + "ru-ru_s.sdt"], decoder, jobs)
        replacements[locations[pack_name]][pack_name] = pack
        replacements[locations[name]][name] = audio

    crowds = []
    for name, archive_name in locations.items():
        if not name.endswith("/en-us.rpk") or "/carrousels/audio/" not in name:
            continue
        pc_name = name.removesuffix("en-us.rpk") + "ru-ru.str"
        if pc_name not in pc_files:
            continue
        pc_pack = ResourcePack(pc_files[pc_name], xbox=False)
        with (xbox_root / archive_name).open("rb") as stream:
            xbox_pack = ResourcePack(BigArchive(stream).read(name), xbox=True)
        xbox_m = next((asset for asset in xbox_pack.assets if asset.endswith("_m.sdt")), None)
        pc_m = next((asset for asset in pc_pack.assets if asset.endswith("_m.sdt")), None)
        if xbox_m and pc_m:
            try:
                bank, matched, total = translate_embedded(xbox_pack.read(xbox_m), pc_pack.read(pc_m), decoder, jobs)
            except (AssertionError, IndexError, KeyError, ValueError, struct.error, subprocess.CalledProcessError) as error:
                print(f"  Crowd bank left in English: {name} ({error!r})", flush=True)
                continue
            replacements[archive_name][name] = xbox_pack.rewrite({xbox_m: bank})
            crowds.append((matched, total))
    print(f"Crowd speech: {sum(row[0] for row in crowds)}/{sum(row[1] for row in crowds)} clips", flush=True)

    for name in ARCHIVES:
        source = xbox_root / name
        destination = output / name
        if replacements[name]:
            print(f"Writing {name}", flush=True)
            with source.open("rb") as stream:
                BigArchive(stream).rewrite(destination, replacements.pop(name))
        else:
            link_or_copy(source, destination)
    link_or_copy(xbox_root / "default.xex", output / "default.xex")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pc_archives", type=Path)
    parser.add_argument("--output", type=Path, default=ROOT / "assets" / "ru")
    parser.add_argument("--vgmstream", type=Path, default=ROOT / "local" / "vgmstream" / "vgmstream-cli.exe")
    parser.add_argument("--fonts", type=Path, default=ROOT / "resources" / "ru-fonts")
    args = parser.parse_args()
    output = args.output.resolve()
    if output.exists():
        parser.error(f"Output already exists: {output}")
    if not args.vgmstream.is_file():
        parser.error(f"vgmstream-cli was not found: {args.vgmstream}")
    with tempfile.TemporaryDirectory(prefix="hp5-ru-", dir=output.parent) as work:
        staging = Path(work) / "assets"
        staging.mkdir()
        decoder = SpeechDecoder(args.vgmstream.resolve(), Path(work))
        with ThreadPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as jobs:
            build(read_pc_localization(args.pc_archives), staging, args.fonts, decoder, jobs)
        staging.rename(output)
    print(output)


if __name__ == "__main__":
    main()

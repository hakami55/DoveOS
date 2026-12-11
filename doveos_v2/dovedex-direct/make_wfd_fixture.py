"""Synthetic TS with H.264 plus unrecognized private audio type 0x83.

No phone content is used. The audio payload is a synthetic tone, ignored by
the video-only player. This reproduces the observed demux probing condition.
"""
from pathlib import Path
import subprocess

def crc(data):
    value = 0xffffffff
    for byte in data:
        value ^= byte << 24
        for _ in range(8):
            value = ((value << 1) ^ (0x04c11db7 if value & 0x80000000 else 0)) & 0xffffffff
    return value

def make(folder):
    original = folder / 'synthetic-private-audio-original.ts'
    output = folder / 'synthetic-private-audio-wfd.ts'
    if output.exists():
        return output
    subprocess.run(['ffmpeg', '-hide_banner', '-loglevel', 'error', '-f', 'lavfi',
                    '-i', 'testsrc2=size=1280x720:rate=30', '-f', 'lavfi', '-i',
                    'sine=frequency=440:sample_rate=48000', '-t', '16', '-c:v', 'libx264',
                    '-preset', 'ultrafast', '-tune', 'zerolatency', '-b:v', '8M',
                    '-minrate', '8M', '-maxrate', '8M', '-bufsize', '8M',
                    '-x264-params', 'nal-hrd=cbr:keyint=30:scenecut=0:repeat-headers=1',
                    '-c:a', 'pcm_s16be', '-ar', '48000', '-ac', '2', '-f', 'mpegts',
                    str(original)], check=True, timeout=45)
    data = bytearray(original.read_bytes())
    pmt_pid = None
    changed = 0
    for offset in range(0, len(data), 188):
        packet = data[offset:offset+188]
        assert len(packet) == 188 and packet[0] == 0x47
        if not packet[1] & 0x40 or not packet[3] & 0x10:
            continue
        pid = ((packet[1] & 31) << 8) | packet[2]
        start = 4 + (1 + packet[4] if packet[3] & 0x20 else 0)
        if start >= 188:
            continue
        start += 1 + packet[start]
        if start + 3 > 188:
            continue
        size = 3 + (((packet[start+1] & 15) << 8) | packet[start+2])
        if start + size > 188:
            continue
        section = packet[start:start+size]
        assert crc(section) == 0
        if pid == 0 and section[0] == 0:
            pmt_pid = ((section[10] & 31) << 8) | section[11]
        elif pid == pmt_pid and section[0] == 2:
            first = 12 + (((section[10] & 15) << 8) | section[11])
            result = bytearray(section[:first])
            i = first
            while i < size - 4:
                info_size = ((section[i+3] & 15) << 8) | section[i+4]
                entry = bytearray(section[i:i+5+info_size])
                if entry[0] != 0x1b:
                    entry = bytearray([0x83, entry[1], entry[2], 0xf0, 0])
                    changed += 1
                result.extend(entry)
                i += 5 + info_size
            section_size = len(result) + 4 - 3
            result[1] = (result[1] & 0xf0) | (section_size >> 8)
            result[2] = section_size & 255
            result.extend(crc(result).to_bytes(4, 'big'))
            assert crc(result) == 0 and start + len(result) <= 188
            data[offset+start:offset+188] = result + b'\xff' * (188-start-len(result))
    assert changed > 10
    output.write_bytes(data)
    return output

if __name__ == '__main__':
    print(make(Path(__file__).resolve().parent / 'artifacts'))

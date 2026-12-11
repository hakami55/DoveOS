"""Fake-phone session tests for the full-support receiver (offline only).

Covers: AAC/UIBC capability offer, M4 UIBC port/setting parsing, UIBC TCP
channel, dock input conversion (mouse, right click, wheel, HID keyboard,
generic keyboard fallback), UIBC reconnect, IDR request after RTP loss,
phone-triggered TEARDOWN, unlimited sessions and local stop (SIGTERM).
Byte layouts are asserted exactly; they mirror HP's stock receiver and the
accepted dex-legacy Samsung mouse encoder. Not a substitute for a live test.
"""
import os, signal, socket, struct, subprocess, sys, tempfile, time
from test_receiver import Peer, message
CMD = sys.argv[1:]

def mouse(event, x, y):
    return b'DXI1' + b'\0' * 8 + bytes([3, 20, 0, 14, 0, event]) + struct.pack('>II', x, y)

def key(code, down):
    return b'DXI1' + b'\0' * 8 + bytes([3, 21, 0, 11, 0, 0 if down else 1, 0, code & 255, code >> 8, 0, 0])

def recv_exact(conn, n):
    b = b''
    while len(b) < n:
        c = conn.recv(n - len(b))
        if not c: raise EOFError('uibc closed')
        b += c
    return b

def pes_rtp(seq, pts=90000):
    # One TS packet starting a video PES (stream 0xE0) with a PTS, no pixels.
    p = (pts >> 30) & 7, (pts >> 15) & 0x7fff, pts & 0x7fff
    pts_bytes = bytes([0x21 | (p[0] << 1), p[1] >> 7, ((p[1] & 0x7f) << 1) | 1, p[2] >> 7, ((p[2] & 0x7f) << 1) | 1])
    pes = b'\x00\x00\x01\xe0\x00\x00\x80\x80\x05' + pts_bytes
    ts = b'\x47\x41\x00\x10' + pes + b'\xff' * (184 - len(pes))
    return struct.pack('!BBHII', 0x80, 33, seq & 0xffff, 100, 99) + ts

def rtp(seq):
    return struct.pack('!BBHII', 0x80, 33, seq & 0xffff, 100, 99) + b'\x47\x1f\xff\x10' + b'\xff' * 184

def session(kind):
    tmp = tempfile.mkdtemp(prefix='dovedex-uibc-')
    path = os.path.join(tmp, 'input.sock')
    sink = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); sink.bind(('127.0.0.1', 0)); sink.settimeout(2)
    uibc = socket.socket(); uibc.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    uibc.bind(('127.0.0.2', 0)); uibc.listen(); uibc.settimeout(5); uport = uibc.getsockname()[1]
    hid = kind != 'generic_keyboard'
    with socket.socket() as server:
        server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind(('127.0.0.2', 0)); port = server.getsockname()[1]; server.listen(); server.settimeout(6)
        seconds = '0' if kind in ('unlimited_stop',) else '20'
        p = subprocess.Popen(CMD + ['127.0.0.1', '127.0.0.2', seconds, str(port), str(sink.getsockname()[1]), path, os.path.join(tmp, 'video-edge.txt')],
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        try:
            conn, _ = server.accept(); conn.settimeout(3)
            with conn:
                peer = Peer(conn)
                peer.send(message('OPTIONS * RTSP/1.0', 1))
                assert peer.read()[0] == 'RTSP/1.0 200 OK'
                a, h, _ = peer.read(); peer.send(message('RTSP/1.0 200 OK', h['CSeq']))
                peer.send(message('GET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0', 2,
                                  'wfd_video_formats\r\nwfd_audio_codecs\r\nwfd_uibc_capability\r\nwfd_client_rtp_ports\r\n'))
                _, _, b = peer.read()
                assert b'wfd_audio_codecs: AAC 00000001 00' in b, b
                assert b'wfd_uibc_capability: input_category_list=GENERIC, HIDC;generic_cap_list=Keyboard, Mouse, MultiTouch;hidc_cap_list=Keyboard/USB;port=none' in b, b
                hidc = 'Keyboard/USB' if hid else 'none'
                body = ('wfd_video_formats: 00 00 02 04 00000020 00000000 00000000 00 0000 0000 00 none none\r\n'
                        'wfd_audio_codecs: AAC 00000001 00\r\n'
                        f'wfd_uibc_capability: input_category_list=GENERIC, HIDC;generic_cap_list=Keyboard, Mouse, MultiTouch;hidc_cap_list={hidc};port={uport}\r\n'
                        'wfd_uibc_setting: enable\r\n'
                        'wfd_presentation_URL: rtsp://127.0.0.2/wfd1.0/streamid=0 none\r\n'
                        'wfd_client_rtp_ports: RTP/AVP/UDP;unicast 19000 0 mode=play\r\n')
                peer.send(message('SET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0', 3, body))
                assert peer.read()[0] == 'RTSP/1.0 200 OK'
                peer.send(message('SET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0', 4, 'wfd_trigger_method: SETUP\r\n'))
                assert peer.read()[0] == 'RTSP/1.0 200 OK'
                a, h, _ = peer.read(); assert a.startswith('SETUP ')
                peer.send(message('RTSP/1.0 200 OK', h['CSeq'], headers='Session: s1;timeout=30\r\n'))
                a, h, _ = peer.read(); assert a.startswith('PLAY ')
                peer.send(message('RTSP/1.0 200 OK', h['CSeq']))
                u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.bind(('127.0.0.2', 0))
                u.sendto(pes_rtp(10), ('127.0.0.1', 19000))
                ui, _ = uibc.accept(); ui.settimeout(3)
                time.sleep(.1)
                dock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); dock.connect(path)
                # Move to the centre of 1920x1080 -> 640,360 in negotiated 1280x720.
                dock.send(mouse(0, 960, 540))
                assert recv_exact(ui, 13) == bytes.fromhex('0000000d020006010002800168')
                dock.send(mouse(2, 960, 540))   # left down
                assert recv_exact(ui, 13) == bytes.fromhex('0000000d000006010002800168')
                dock.send(mouse(1, 960, 540))   # left up
                assert recv_exact(ui, 13) == bytes.fromhex('0000000d010006010002800168')
                # Right click: Samsung's two coincident contacts, id 1 then id 0.
                dock.send(mouse(4, 0, 0))
                assert recv_exact(ui, 18) == bytes.fromhex('00000012' '00' '000b' '02' '01' '00000000' '00' '00000000')
                dock.send(mouse(3, 0, 0))
                assert recv_exact(ui, 18) == bytes.fromhex('00000012' '01' '000b' '02' '01' '00000000' '00' '00000000')
                # Wheel up (7) / down (8): HP generic vertical scroll layout, padded to 10.
                dock.send(mouse(7, 960, 540))
                assert recv_exact(ui, 10) == bytes.fromhex('0000000a060002600100')
                dock.send(mouse(8, 960, 540))
                assert recv_exact(ui, 10) == bytes.fromhex('0000000a060002400100')
                if hid:
                    dock.send(key(42, 1)); dock.send(key(30, 1)); dock.send(key(30, 0)); dock.send(key(42, 0))
                    exp = [bytes.fromhex('0011001201000000080200000000000000' + '00'),
                           bytes.fromhex('0011001201000000080200040000000000' + '00'),
                           bytes.fromhex('0011001201000000080200000000000000' + '00'),
                           bytes.fromhex('0011001201000000080000000000000000' + '00')]
                    for e in exp:
                        r = recv_exact(ui, 18); assert r == e, (r.hex(), e.hex())
                    dock.send(key(103, 1))  # Up arrow reaches the phone via HID usage 0x52
                    assert recv_exact(ui, 18)[11] == 0x52
                    dock.send(key(103, 0)); recv_exact(ui, 18)
                else:
                    dock.send(key(30, 1)); dock.send(key(30, 0))
                    assert recv_exact(ui, 12) == bytes.fromhex('0000000c0300050000610000')
                    assert recv_exact(ui, 12) == bytes.fromhex('0000000c0400050000610000')
                if kind == 'reconnect':
                    ui.close()
                    ui, _ = uibc.accept(); ui.settimeout(3)
                    time.sleep(.1)
                    dock.send(mouse(0, 0, 0))
                    assert recv_exact(ui, 13) == bytes.fromhex('0000000d020006010000000000')
                # RTP loss -> IDR request.
                u.sendto(rtp(11), ('127.0.0.1', 19000)); u.sendto(rtp(15), ('127.0.0.1', 19000))
                a, h, b = peer.read()
                assert a == 'SET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0' and b == b'wfd_idr_request\r\n' and h['Session'] == 's1', (a, h, b)
                peer.send(message('RTSP/1.0 200 OK', h['CSeq']))
                peer.send(message('GET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0', 5))
                assert peer.read()[0] == 'RTSP/1.0 200 OK'
                if kind == 'unlimited_stop':
                    dock.send(mouse(2, 10, 10)); recv_exact(ui, 13)  # leave left held
                    p.send_signal(signal.SIGTERM)
                    assert recv_exact(ui, 13)[4] == 1  # release sent before close
                    a, h, _ = peer.read(); assert a.startswith('TEARDOWN ')
                else:
                    peer.send(message('SET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0', 6, 'wfd_trigger_method: TEARDOWN\r\n'))
                    assert peer.read()[0] == 'RTSP/1.0 200 OK'
                    a, h, _ = peer.read(); assert a.startswith('TEARDOWN ')
                    peer.send(message('RTSP/1.0 200 OK', h['CSeq']))
                out = p.communicate(timeout=5)[0].decode()
                assert p.returncode == 0, out
                assert 'UIBC_CONNECTED port=%d' % uport in out and 'NEGOTIATED_SIZE 1280x720' in out, out
                assert 'idr_requests=1' in out and 'sequence_discontinuities=1' in out, out
                assert not os.path.exists(path), 'input socket left behind'
                edge = open(os.path.join(tmp, 'video-edge.txt')).read().split()
                assert edge[0] == '1.000000' and float(edge[1]) > 0, edge
                if kind == 'reconnect': assert 'UIBC_CLOSED reason=peer_closed' in out, out
                dock.close(); ui.close(); u.close()
            print('PASS ' + kind)
        finally:
            if p.poll() is None: p.kill(); p.wait()
            sink.close(); uibc.close()

if __name__ == '__main__':
    for name in ['hid_keyboard', 'generic_keyboard', 'reconnect', 'unlimited_stop']: session(name)
    print('All UIBC session tests passed.')

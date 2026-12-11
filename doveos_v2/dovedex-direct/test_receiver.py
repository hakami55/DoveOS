"""Socket-level protocol tests: fragmented messages, RTP, errors and teardown."""
import socket, struct, subprocess, sys, time
CMD = sys.argv[1:]

def message(first, seq, body='', headers=''):
    b=body.encode()
    return (f'{first}\r\nCSeq: {seq}\r\n{headers}Content-Length: {len(b)}\r\n\r\n').encode()+b

class Peer:
    def __init__(self, sock): self.sock=sock; self.buf=b''
    def read(self):
        while b'\r\n\r\n' not in self.buf: self.more()
        h, tail=self.buf.split(b'\r\n\r\n',1)
        lines=h.decode().split('\r\n');fields=dict(x.split(': ',1) for x in lines[1:])
        n=int(fields.get('Content-Length','0'))
        while len(tail)<n:
            self.more();h,tail=self.buf.split(b'\r\n\r\n',1)
        self.buf=tail[n:]
        return lines[0],fields,tail[:n]
    def more(self):
        b=self.sock.recv(32768)
        if not b: raise EOFError('receiver disconnected')
        self.buf+=b
    def send(self,data,fragment=False):
        if fragment:
            for offset in range(0,len(data),7): self.sock.sendall(data[offset:offset+7])
        else:self.sock.sendall(data)

def trial(kind):
    forward=kind in ('forward','forward_closed')
    sink=socket.socket(socket.AF_INET,socket.SOCK_DGRAM) if forward else None
    if sink:sink.bind(('127.0.0.1',0));sink.settimeout(2)
    with socket.socket() as server:
        server.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        server.bind(('127.0.0.2',0));port=server.getsockname()[1];server.listen();server.settimeout(6)
        args=['127.0.0.1','127.0.0.2','8',str(port)]
        if sink:args.append(str(sink.getsockname()[1]))
        if kind=='forward_closed':sink.close()
        p=subprocess.Popen(CMD+args,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
        try:
            conn,_=server.accept();conn.settimeout(3)
            with conn:
                peer=Peer(conn)
                if kind=='bad_length':
                    peer.send(b'OPTIONS * RTSP/1.0\r\nCSeq: 1\r\nContent-Length: -1\r\n\r\n')
                elif kind=='duplicate_length':
                    peer.send(b'OPTIONS * RTSP/1.0\r\nCSeq: 1\r\nContent-Length: 0\r\nContent-Length: 1\r\n\r\nx')
                else:
                    peer.send(message('OPTIONS * RTSP/1.0',1),True)
                    assert peer.read()[0]=='RTSP/1.0 200 OK'
                    a,h,_=peer.read();assert a=='OPTIONS * RTSP/1.0'
                    peer.send(message('RTSP/1.0 200 OK',h['CSeq']))
                    peer.send(message('GET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0',2,'wfd_video_formats\r\nwfd_sec_dex_support\r\nwfd_sec_dex_mouse_support\r\n'),True)
                    a,h,b=peer.read();assert b'wfd_sec_dex_support: 1' in b and b'wfd_uibc_capability: none' in b
                    if forward:assert b'28 00 02 04 00000020' in b,b
                    ip='127.0.0.3' if kind=='wrong_url' else '127.0.0.2'
                    body=f'wfd_presentation_URL: rtsp://{ip}/wfd1.0/streamid=0 none\r\nwfd_video_formats: 02 00 02 04 00000040 00000000 00000000 00 0000 0000 00 none none\r\nwfd_audio_codecs: LPCM 00000002 00\r\nwfd_content_protection: none\r\n'
                    peer.send(message('SET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0',3,body))
                    if kind!='wrong_url':
                        assert peer.read()[0]=='RTSP/1.0 200 OK'
                        if kind=='close_after_selection':
                            conn.shutdown(socket.SHUT_WR)
                            out=p.communicate(timeout=4)[0].decode()
                            assert p.returncode==4 and 'INCOMPLETE_SESSION phase=negotiation peer_closed=1' in out,out
                            assert 'SELECTED_AUDIO LPCM 00000002 00' in out and 'SELECTED_PROTECTION none' in out,out
                            assert 'RTSP_REPLY cseq=3 status=200 sent=1 elapsed_ms=' in out,out
                            assert 'failed=1' in out and 'rtp_packets=0' in out,out
                            print('PASS '+kind)
                            return
                        peer.send(message('SET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0',4,'wfd_trigger_method: SETUP\r\n'))
                        assert peer.read()[0]=='RTSP/1.0 200 OK'
                        a,h,_=peer.read();assert a.startswith('SETUP rtsp://127.0.0.2/')
                        status=500 if kind=='setup_failure' else 200
                        peer.send(message(f'RTSP/1.0 {status} Reply',h['CSeq'],headers='Session: abc123;timeout=30\r\n'))
                        if kind!='setup_failure':
                            a,h,_=peer.read();assert a.startswith('PLAY ') and h['Session']=='abc123'
                            peer.send(message('RTSP/1.0 200 OK',h['CSeq']))
                            with socket.socket(socket.AF_INET,socket.SOCK_DGRAM) as u:
                                u.bind(('127.0.0.2',0))
                                ts=b'\x47\x1f\xff\x10'+b'\xff'*184
                                for seq in [65535,0,1]:
                                    u.sendto(struct.pack('!BBHII',0x80,33,seq,100,99)+ts,('127.0.0.1',19000))
                                u.sendto(b'bad',('127.0.0.1',19000))
                            time.sleep(.15)
                            if kind=='forward':
                                assert [sink.recv(4096) for _ in range(3)]==[ts]*3
                                sink.settimeout(.1)
                                try:sink.recv(4096);assert False,'malformed packet forwarded'
                                except socket.timeout:pass
                            if kind!='forward_closed':
                                peer.send(message('GET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0',5))
                                assert peer.read()[0]=='RTSP/1.0 200 OK'
                                peer.send(message('TEARDOWN rtsp://localhost/wfd1.0 RTSP/1.0',6))
                                assert peer.read()[0]=='RTSP/1.0 200 OK'
            out=p.communicate(timeout=4)[0].decode()
            if kind in ('success','forward'):
                assert p.returncode==0 and 'rtp_packets=3 ts_packets=3' in out and 'sequence_discontinuities=0' in out and 'malformed=1' in out,out
            else: assert p.returncode==4,out
            if kind=='forward':assert 'FORWARD_RESULT packets=3' in out,out
            if kind=='forward_closed':assert 'MEDIA_FORWARD_FAILED' in out,out
            print('PASS '+kind)
        finally:
            if p.poll() is None:p.kill();p.wait()
            if sink:sink.close()

if __name__=='__main__':
 for name in ['success','bad_length','duplicate_length','wrong_url','setup_failure','forward','forward_closed','close_after_selection']:trial(name)
 print('All independent receiver protocol tests passed.')

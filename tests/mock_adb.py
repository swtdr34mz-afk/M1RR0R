# A pretend adb server with pretend phones, speaking the real protocols (adb host/sync, scrcpy v5.2).
# State comes from a JSON file that the test changes while it runs.
import json, os, re, socket, struct, subprocess, sys, threading, time

def clip(w, h, left, right, tag, secs=2):
    vf = f"color={left}:s={w//2}x{h}:r=30:d={secs}[a];color={right}:s={w-w//2}x{h}:r=30:d={secs}[b];[a][b]hstack"
    m = {'709': 'bt709', '601': 'smpte170m', '': 'smpte170m'}[tag]
    vf += f",scale=out_color_matrix={'bt709' if tag=='709' else 'bt601'}:out_range=tv,format=yuv420p"
    x = ['-colorspace', m, '-color_range', 'tv'] if tag else []
    raw = subprocess.run(['ffmpeg', '-v', 'error', '-f', 'lavfi', '-i', vf, '-c:v', 'libx264', '-profile:v', 'baseline', '-preset', 'veryfast',
                          '-g', '30', '-x264-params', 'aud=1', *x, '-f', 'h264', '-'], capture_output=True, check=True).stdout
    aus = re.split(b'(?=\x00\x00\x00\x01\x09)', raw)
    return [a for a in aus if a]

class Mock:
    def __init__(self, port, statefile):
        self.statefile = statefile; self.log = []; self.live = {}; self.files = {}; self.lock = threading.Lock()
        self.clips = {'portrait': (1080, 2400, clip(1080, 2400, 'red', 'blue', '')), 'landscape': (2400, 1080, clip(2400, 1080, 'lime', 'white', '709'))}
        self.s = socket.socket(); self.s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.s.bind(('127.0.0.1', port)); self.s.listen(50)
        threading.Thread(target=self.loop, daemon=True).start()
    def state(self):
        for _ in range(20):
            try: return json.load(open(self.statefile))
            except ValueError: time.sleep(.01)
    def loop(self):
        while True:
            c, _ = self.s.accept(); threading.Thread(target=self.guard, args=(c,), daemon=True).start()
    def guard(self, c):
        try: self.serve(c)
        except (OSError, EOFError): pass
        finally: c.close()
    def rx(self, c, n):
        b = b''
        while len(b) < n:
            r = c.recv(n - len(b))
            if not r: raise EOFError
            b += r
        return b
    def fail(self, c, m): c.sendall(b'FAIL%04x' % len(m) + m.encode())
    def serve(self, c):
        serial = None
        while True:
            q = self.rx(c, int(self.rx(c, 4), 16)).decode()
            st = self.state(); phones = st['phones']
            if q == 'host:devices-l':
                t = ''.join(f"{s:22} {p['state']} product:x model:{p.get('model','X')} device:x transport_id:1\n" for s, p in phones.items())
                c.sendall(b'OKAY%04x' % len(t) + t.encode()); return
            if q.startswith('host:transport:'):
                serial = q[15:]
                if serial not in phones: return self.fail(c, f"device '{serial}' not found")
                if phones[serial]['state'] != 'device': return self.fail(c, 'device ' + phones[serial]['state'])
                c.sendall(b'OKAY'); continue
            self.log.append((serial, q))
            if q == 'sync:': c.sendall(b'OKAY'); return self.sync(c)
            if q.startswith('shell:pkill'):
                c.sendall(b'OKAY'); pat = re.compile(re.search("'(.*)'", q)[1])
                for k, v in list(self.live.items()):
                    if pat.search(v['cmd']): v['dead'] = True
                return
            if q.startswith('shell:CLASSPATH='): c.sendall(b'OKAY'); return self.server(c, q, phones[serial])
            if q.startswith('localabstract:scrcpy_'): return self.stream(c, serial, q[21:])
            return self.fail(c, 'unknown service')
    def sync(self, c):
        h = self.rx(c, 8); assert h[:4] == b'SEND'
        path = self.rx(c, struct.unpack('<I', h[4:])[0]).decode().split(',')[0]; data = b''
        while True:
            h = self.rx(c, 8); n = struct.unpack('<I', h[4:])[0]
            if h[:4] == b'DONE': break
            data += self.rx(c, n)
        self.files[path] = data; c.sendall(b'OKAY' + bytes(4))
    def server(self, c, q, phone):
        args = dict(a.split('=', 1) for a in q.split() if '=' in a)
        jar = args['shell:CLASSPATH']
        if jar not in self.files: c.sendall(b'Error: class not found\n'); return
        del self.files[jar]                                     # the real one removes itself as well
        c.sendall(b'[server] INFO: Device: [Google] google Pixel 8 (Android 16)\r\n')
        if phone.get('broken'): c.sendall(b'[server] ERROR: Could not open the encoder\r\n'); return
        time.sleep(.5)
        me = {'cmd': q, 'args': args, 'dead': False, 'n': 0}; self.live[args['scid']] = me
        c.settimeout(.1)
        while not me['dead']:
            try:
                if not c.recv(1): break
            except socket.timeout: pass
        self.live.pop(args['scid'], None)
    def stream(self, c, serial, scid):
        me = self.live.get(scid)
        if not me: return self.fail(c, 'closed')
        c.sendall(b'OKAY'); me['n'] += 1
        if me['n'] == 2: return self.audio(c, me, serial)
        c.sendall(b'\0' + b'Pixel 8'.ljust(64, b'\0') + struct.pack('>I', 0x68323634))
        last = None; t0 = time.time()
        while not me['dead']:
            p = self.state()['phones'].get(serial)
            if not p or p['state'] != 'device' or p.get('cut'): return
            if p.get('still') and last == p['view']: time.sleep(.05); continue   # nothing moves: nothing is sent
            w, h, aus = self.clips[p['view']]
            if last != p['view']:
                c.sendall(struct.pack('>III', 1 << 31, w, h)); last = p['view']; i = 0
                sps = aus[0][6:aus[0].index(b'\0\0\1\x65') if b'\0\0\1\x65' in aus[0] else 60]
            a = aus[i % len(aus)]
            if i % 30 == 0:                                     # config on its own, then the key frame without it
                cut = [m.start() for m in re.finditer(b'\0\0\1', a)]; idr = next(x for x in cut if a[x+3] & 31 in (5, 6))
                conf, a = a[:idr], a[idr:]
                c.sendall(struct.pack('>QI', 1 << 62, len(conf)) + conf)
            pts = int((time.time() - t0) * 1e6) | ((1 << 61) if i % 30 == 0 else 0)
            b = struct.pack('>QI', pts, len(a)) + a
            c.sendall(b[:7]); c.sendall(b[7:])                  # torn on purpose
            i += 1; time.sleep(1/30)
    def audio(self, c, me, serial):
        c.sendall(struct.pack('>I', 0x00726177)); import math
        k = 0
        while not me['dead']:
            if serial not in self.state()['phones']: return
            pcm = b''.join(struct.pack('<hh', *(int(12000*math.sin((k+j)*.0576)),)*2) for j in range(480)); k += 480
            c.sendall(struct.pack('>QI', int(k/48*1000), len(pcm)) + pcm); time.sleep(.01)

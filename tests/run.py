# Plays the whole life of a cable through the real plugin in the real libobs.
# usage: run.py <command of the host ...>
import json, os, subprocess, sys, threading, time, queue
sys.path.insert(0, os.path.dirname(__file__))
from mock_adb import Mock
PORT, STATE = 5099, '/tmp/m1rr0r_state.json'
phones = {}
def put(): open(STATE + '.n', 'w').write(json.dumps({'phones': phones})); os.replace(STATE + '.n', STATE)
put(); mock = Mock(PORT, STATE)
p = subprocess.Popen(sys.argv[1:], stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=open('/tmp/host.log', 'w'), text=True, encoding='utf-8', errors='replace',
                     env={**os.environ, 'ANDROID_ADB_SERVER_PORT': str(PORT)})
q = queue.Queue(); threading.Thread(target=lambda: [q.put(l.strip()) for l in p.stdout] and None or q.put(None), daemon=True).start()
def read(prefix, t=90):
    end = time.time() + t
    while time.time() < end:
        try: l = q.get(timeout=end - time.time())
        except queue.Empty: break
        if l is None: raise SystemExit('host died, see /tmp/host.log')
        if l.startswith(prefix): return l
    raise SystemExit(f'no answer "{prefix}"')
def ask(c, prefix): p.stdin.write(c + '\n'); p.stdin.flush(); return read(prefix)
def shot(f=''):
    a = ask('shot ' + f, 'shot').split()
    return a[1], [tuple(map(int, x.split(','))) for x in a[2:]]
bad = 0
def check(name, fn, t=8):
    global bad
    t0 = time.time(); v = None
    while time.time() - t0 < t:
        v = fn()
        if v is True: break
        time.sleep(.1)
    bad += v is not True
    print(f"{'ok  ' if v is True else 'FAIL'} {name} ({time.time()-t0:.1f} s)" + ('' if v is True else f' -> {v}'), flush=True)
near = lambda a, b: all(abs(x - y) <= 6 for x, y in zip(a, b))
def pic(size, l, r):
    def f():
        s = shot(); return True if s[0] == size and near(s[1][0], l) and near(s[1][1], r) else s
    return f
def status(*words):
    def f():
        s = ask('status', 'status'); return True if all(w in s for w in words) else s
    return f
RED, BLUE, LIME, WHITE = (255, 0, 0), (0, 0, 255), (0, 255, 0), (255, 255, 255)
card = lambda: True if (s := shot())[0] == '1080x2400' and sum(s[1][0]) < 700 and not near(s[1][0], RED) else s
portrait = pic('1080x2400', RED, BLUE)
assert 'init 1' in read('module'); print(read('source'))

check('no phone: hint card', card); check('no phone: status', status('Kein Handy'))
ask('shot /tmp/card.ppm', 'shot')
phones['emulator-5562'] = {'state': 'offline'}; put(); time.sleep(1.5)
check('old emulator is ignored', status('Kein Handy'))
phones['3A01'] = {'state': 'unauthorized', 'model': 'Pixel_8'}; put(); check('USB debugging not allowed yet', status('erlaube USB-Debugging'))
phones['3A01'].update(state='device', view='portrait'); put()
check('picture, BT.601 colours', portrait); check('status live, emulator not listed', status('Verbunden: Pixel 8, 1080 x 2400', 'Pixel 8 (3A01)'))
assert 'emulator' not in ask('status', 'status')
args = list(mock.live.values())[0]['args']; print('   ', args)
bad += not (args['audio'] == 'false' and args['stay_awake'] == 'true' and args['max_fps'] == '60')
phones['3A01']['view'] = 'landscape'; put(); check('phone turned, BT.709 colours', pic('2400x1080', LIME, WHITE))
phones['3A01']['view'] = 'portrait'; put(); check('turned back', portrait)
phones['3A01']['still'] = True; put(); time.sleep(6); check('nothing moves for 6 s: picture stays', portrait, 1)
phones['3A01'].update(still=False, cut=True); put(); time.sleep(.3); phones['3A01']['cut'] = False; put()
time.sleep(.2); check('loose cable: last picture stays', portrait, .3); check('connected again', status('Verbunden'))
old = dict(phones); del phones['3A01']; put(); time.sleep(2); check('unplugged 2 s: last picture stays', portrait, .3)
check('unplugged longer: hint card', card); phones.update(old); put(); check('plugged in again', portrait)
ask('set awake false', 'ok'); check('other setting: reconnects', lambda: True if any('stay_awake' not in v['cmd'] for v in mock.live.values()) else 'old'); check('picture', portrait)
check('only one server runs on the phone', lambda: True if len(mock.live) == 1 else list(mock.live))
a = ask('audio', 'audio'); print('   ', a); bad += 'active=0' not in a
ask('set audio true', 'ok'); check('sound on', lambda: True if (a := ask('audio', 'audio')) and 'active=1' in a and 'peak=0.3' in a else a); check('picture with sound', portrait)
ask('set audio false', 'ok'); check('sound off again', lambda: True if 'active=0 calls=0' in (a := ask('audio', 'audio')) else a)
phones['77F'] = {'state': 'device', 'model': 'Galaxy_S24', 'view': 'landscape'}; put()
ask('set phone 77F', 'ok'); check('second phone chosen', pic('2400x1080', LIME, WHITE))
del phones['77F']; put(); check('chosen phone gone: does not take the other one', status('gewählte Handy', '77F - nicht verbunden'))
ask('set phone', 'ok'); phones['3A01']['broken'] = True; put(); time.sleep(.5)
check('phone side fails: reason shown', status('kein Bild geschickt', 'Could not open the encoder'), 15)
phones['3A01']['broken'] = False; put(); check('recovers by itself', portrait, 12)
del phones['3A01']; put(); ask('set hints false', 'ok'); check('hints off: no picture', lambda: True if (s := shot())[0] == '0x0' else s, 10)
phones.update(old); put(); check('and back', portrait)
p.stdin.write('quit\n'); p.stdin.flush(); print('   ', c := read('closed')); bad += int(c.split()[2]) > 3000
print('   ', l := read('leaks')); p.wait(20)
bad += bool(mock.live); print('servers left on the phone:', len(mock.live)); print('files left on the phone:', len(mock.files)); bad += bool(mock.files)
print('FAILED' if bad else 'ALL OK'); sys.exit(bool(bad))

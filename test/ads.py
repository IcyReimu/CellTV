#!/usr/bin/env python3
"""Live channels with advertisements put in between, the way free channels send them, on port 8097.
Usage: test/ads.py [--make]. Every address is http://127.0.0.1:8097/HOW/live.m3u8, where HOW is one of:
  plain    the show is encrypted, the advertisements are not; sizes, sound, clocks and track numbers differ
  bare     the same without marks where one part ends and the next begins
  hold     the list stands still for 11 seconds now and then
  restart  the list begins anew at number 0 now and then
  fail     the list often cannot be loaded
  end      the list sometimes claims to be complete
  apart    picture and sound as streams of their own, in pieces of MP4
  gone     a list works once, after that it leads to an error page; the address of the channel gives a new one
  frozen   the same, but the list just never changes again; with the time of day in it
  strange  like gone, and in every list the pieces have other addresses
  pluto    like over, with picture and sound as lists of their own
  over     the same, but the list claims to be complete
  film     not live: one long list, for jumping around"""
import http.server, os, subprocess, sys, time
D = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'media', 'ads') + '/'
KEY = bytes(range(16))
#       name     seconds picture                                   rate  sound                                  tracks: sound first?, first number, clock
PARTS = [('show', 40, 'testsrc2=s=1280x720:r=25',                  50, 'sine=frequency=440:sample_rate=48000', 2, False, 0x100, 94950),
         ('one', 12.6, 'smptehdbars=s=1216x684:r=30000/1001',      60, 'sine=frequency=880:sample_rate=44100', 2, True, 0x100, 0),
         ('two', 9.4, 'mandelbrot=s=640x360:r=24',                 48, 'sine=frequency=220:sample_rate=48000', 1, False, 0x200, 5000)]

def make():
    os.makedirs(D, exist_ok=True)
    for n, sec, pic, gop, snd, ch, first, pid, at in PARTS:
        base = ['ffmpeg', '-hide_banner', '-loglevel', 'error', '-y']
        subprocess.run(base + ['-f', 'lavfi', '-i', pic, '-f', 'lavfi', '-i', snd, '-t', str(sec)] + (['-map', '1:a', '-map', '0:v'] if first else ['-map', '0:v', '-map', '1:a'])
            + ['-c:v', 'libx264', '-preset', 'veryfast', '-b:v', '1500k', '-g', str(gop), '-keyint_min', str(gop), '-sc_threshold', '0', '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-ac', str(ch), '-output_ts_offset', str(at),
               '-f', 'segment', '-segment_time', '4', '-segment_format', 'mpegts', '-segment_format_options', 'mpegts_start_pid=%d' % pid, '-segment_list', D + n + '.csv', '-segment_list_type', 'csv', D + n + '%d.ts'], check=True)
        for t, c in (('v', []), ('a', [])):
            subprocess.run(base + ['-f', 'lavfi', '-i', pic if t == 'v' else snd, '-t', str(sec)] + (['-c:v', 'libx264', '-preset', 'veryfast', '-b:v', '1500k', '-g', str(gop), '-keyint_min', str(gop), '-sc_threshold', '0', '-pix_fmt', 'yuv420p'] if t == 'v' else ['-c:a', 'aac', '-ac', str(ch)])
                + ['-output_ts_offset', str(at), '-f', 'hls', '-hls_time', '4', '-hls_list_size', '0', '-hls_segment_type', 'fmp4', '-hls_fmp4_init_filename', n + '-%s.mp4' % t, '-hls_segment_filename', D + n + '-' + t + '%d.m4s', D + n + '-%s.m3u8' % t], check=True)

def lengths(n): return [(float(b) - float(a)) % 1000 % 10 for a, b in (l.split(',')[1:3] for l in open(D + n + '.csv').read().split())]
def round_():
    """One round of the channel: part, number of the piece, length."""
    show, one, two = (list(enumerate(lengths(n))) for n in ('show', 'one', 'two')); o = []
    for name, some in (('show', show[:4]), ('one', one), ('two', two), ('show', show[4:7]), ('two', two), ('one', one), ('show', show[7:])):
        o += [(name, i, s, k == 0) for k, (i, s) in enumerate(some)]
    return o
T0 = time.time() - 1000

class Handler(http.server.BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'; asked = {}; first = {}; pieces = {}
    def log_message(self, *a): pass
    def send(self, b, code=200, kind='application/vnd.apple.mpegurl'):
        self.send_response(code); self.send_header('Content-Type', kind); self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def list(self, how, track):
        R = round_(); whole = sum(p[2] for p in R); now = time.time() - T0; seq = 0; n = self.asked[how + track] = self.asked.get(how + track, 0) + 1
        if how == 'hold': now -= now % 20 % 11 if now % 20 < 11 else 0
        if how == 'fail' and n > 4 and n % 3: return self.send(b'<html>busy</html>') if n % 3 == 1 else self.send(b'', 503)
        t = 0 if how == 'film' else now // whole * whole - whole; k = 0; L = []
        base = round(t / whole) * len(R)
        while (how == 'film' and k < len(R)) or how != 'film':
            p = R[k % len(R)]
            if how != 'film' and t + p[2] > now: break
            L.append((base + k, p)); t += p[2]; k += 1
        if how != 'film': L = L[-6:]
        at = t - sum(p[2] for q, p in L)
        shift = 0
        if how == 'restart': shift = int(now // 35) * 7 % 1000 * (1 if int(now // 35) % 2 else -1)
        o = '#EXTM3U\n#EXT-X-VERSION:6\n#EXT-X-TARGETDURATION:5\n#EXT-X-MEDIA-SEQUENCE:%d\n#EXT-X-DISCONTINUITY-SEQUENCE:3\n' % (0 if how == 'film' else max(0, L[0][0] + shift))
        last = None
        for j, (q, (name, i, s, first)) in enumerate(L):
            if how == 'frozen' and not j: o += '#EXT-X-PROGRAM-DATE-TIME:%s\n' % time.strftime('%Y-%m-%dT%H:%M:%S.000Z', time.gmtime(T0 + at))
            if first and how != 'bare' and q: o += '#EXT-X-DISCONTINUITY\n'
            if how in ('apart', 'pluto'):
                if name != last: o += '#EXT-X-MAP:URI="/m/%s-%s.mp4"\n' % (name, track)
                last = name; o += '#EXTINF:%.3f,\n/m/%s-%s%d.m4s?at=%d\n' % (s, name, track, i, q); continue
            o += '#EXT-X-KEY:METHOD=AES-128,URI="/key",IV=0x%032x\n' % 7 if name == 'show' else '#EXT-X-KEY:METHOD=NONE\n'
            o += '#EXTINF:%.3f,\n/m/%s%s%d.ts?at=%d\n' % (s, '%d/' % time.time() if how == 'strange' else '', name, i, q)
        if how == 'film' or (how == 'end' and n % 4 == 2): o += '#EXT-X-ENDLIST\n'
        if how in ('gone', 'strange', 'frozen', 'over', 'pluto'): self.first[self.path] = o.encode()
        self.send(o.encode())
    def do_GET(self):
        p = self.path.split('?')[0].strip('/').split('/')
        if '--log' in sys.argv: print('%.2f %s' % (time.time(), self.path), flush=True)
        if p[0] == 'movie': p = p[1:]
        try:
            if p[0] == 'ads.m3u': return self.send(''.join(['#EXTM3U\n'] + ['#EXTINF:-1,%s\nhttp://127.0.0.1:8097/%s/live.m3u8\n' % (h, 'movie/film' if h == 'film' else h) for h in 'plain bare hold restart fail end apart film gone frozen over strange pluto'.split()]).encode())
            if p[-1] == 'key': return self.send(KEY)
            if p[-1] == 'live.m3u8' and p[0] in ('apart', 'pluto'):
                n = self.asked['sid'] = self.asked.get('sid', 0) + 1
                return self.send(b'#EXTM3U\n#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="a",NAME="a",DEFAULT=YES,URI="a.m3u8?sid=%d"\n#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",AUDIO="a"\nv.m3u8?sid=%d\n' % (n, n))
            if p[-1] == 'live.m3u8':
                n = self.asked['sid'] = self.asked.get('sid', 0) + 1
                return self.send(b'#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\nv.m3u8?sid=%d\n' % n)
            if p[-1] in ('v.m3u8', 'a.m3u8') and self.path in self.first:
                b = self.first[self.path]
                return self.send(b'<html>gone</html>') if p[0] in ('gone', 'strange') else self.send(b + b'#EXT-X-ENDLIST\n' if p[0] in ('over', 'pluto') else b)
            if p[-1] in ('v.m3u8', 'a.m3u8'): return self.list(p[0], p[-1][0])
            f = D + p[-1]
            if not os.path.isfile(f): return self.send(b'', 404)
            b = open(f, 'rb').read()
            if p[-1].startswith('show') and p[-1].endswith('.ts'):
                b = subprocess.run(['openssl', 'enc', '-aes-128-cbc', '-K', KEY.hex(), '-iv', '%032x' % 7], input=b, capture_output=True, check=True).stdout
            self.send(b, 200, 'video/mp2t')
        except (BrokenPipeError, ConnectionResetError): pass

if '--make' in sys.argv or not os.path.isdir(D): make()
if '--make' not in sys.argv: http.server.ThreadingHTTPServer(('127.0.0.1', 8097), Handler).serve_forever()

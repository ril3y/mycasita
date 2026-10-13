#!/usr/bin/env python3
"""MyCasita mock device: serves the real dashboard and a fake API.

Extracts INDEX_HTML from src/web_ui.h and OPENAPI_JSON from src/openapi.h and
implements every endpoint the firmware has (status, history, log with
since/until, config, events CRUD), with the same validation rules and error
codes, so the UI can be developed in a desktop browser without hardware.
Dependency-free: Python 3.8+ standard library only.

Seed it with a real /api/log dump (v1 rows [ts,temp,hum] or v2 rows):

    curl http://mycasita.local/api/log > log.json
    python3 tools/mock_server.py --log log.json
    # e.g. --log ../mycasita-backups/2026-10-13/log.json
    open http://localhost:8080

Timestamps are shifted so the newest sample is a minute old (--no-shift to
keep them). Synthetic outdoor values are added to every row (a Florida-ish
daily cycle) unless --no-outdoor-history; the live location defaults to
Tampa unless --no-location; with a location, GET /api/events also returns
generated sunrise/sunset events. State is in memory and lost on exit.
"""
import argparse
import json
import math
import os
import re
import sys
import threading
import time
import socketserver
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import parse_qs, urlparse

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TIME_VALID_AFTER = 1600000000
EVENTS_MAX = 500
EVENT_TEXT_MAX = 100
HISTORY_LEN = 180
MAGNUS_A, MAGNUS_B = 17.62, 243.12


def extract(header, name, delim):
    src = open(os.path.join(ROOT, "src", header), encoding="utf-8").read()
    m = re.search(name + r'\[\] PROGMEM = R"' + delim + r"\((.*)\)" + delim + '";', src, re.S)
    if not m:
        sys.exit("could not find %s in src/%s" % (name, header))
    return m.group(1)


# ---- same math as src/psychro.h / src/logfmt.h

def lround(x):
    return int(math.floor(abs(x) + 0.5)) * (1 if x >= 0 else -1)


def dew10(t10, h10):
    if t10 is None or h10 is None:
        return None
    t, rh = t10 / 10.0, h10 / 10.0
    if rh <= 0 or rh > 100.5:
        return None
    rh = min(rh, 100.0)
    g = math.log(rh / 100.0) + MAGNUS_A * t / (MAGNUS_B + t)
    return lround(MAGNUS_B * g / (MAGNUS_A - g) * 10)


def tenths(v):
    return None if v is None else round(v / 10.0, 1)


def row_json(r):
    ts, t, h, ot, oh = r
    return [ts, tenths(t), tenths(h), tenths(dew10(t, h)), tenths(ot), tenths(oh), tenths(dew10(ot, oh))]


def synthetic_outdoor(ts):
    """Florida-ish: 27 +- 5 degC, RH 75 -+ 18 %, warmest mid-afternoon."""
    hour = (ts % 86400) / 3600.0 - 5  # EST-ish local hour
    s = math.sin(2 * math.pi * (hour - 9) / 24)
    wobble = math.sin(ts / 9000.0) * 0.8
    return lround((27 + 5 * s + wobble) * 10), lround(max(35, min(98, 75 - 18 * s)) * 10)


# ---- same algorithm as src/sun.h (NOAA, -0.833 deg zenith correction)

def sun_event(day, lat, lon, rise):
    minutes = 720.0 - 4.0 * lon
    for _ in range(3):
        t = ((day * 86400.0 + minutes * 60.0) / 86400.0 + 2440587.5 - 2451545.0) / 36525.0
        L0 = math.fmod(280.46646 + t * (36000.76983 + 0.0003032 * t), 360.0)
        M = math.radians(357.52911 + t * (35999.05029 - 0.0001537 * t))
        e = 0.016708634 - t * (0.000042037 + 0.0000001267 * t)
        C = (math.sin(M) * (1.914602 - t * (0.004817 + 0.000014 * t)) +
             math.sin(2 * M) * (0.019993 - 0.000101 * t) + math.sin(3 * M) * 0.000289)
        om = math.radians(125.04 - 1934.136 * t)
        lam = math.radians(L0 + C - 0.00569 - 0.00478 * math.sin(om))
        eps0 = 23 + (26 + (21.448 - t * (46.815 + t * (0.00059 - t * 0.001813))) / 60) / 60
        eps = math.radians(eps0 + 0.00256 * math.cos(om))
        decl = math.asin(math.sin(eps) * math.sin(lam))
        y = math.tan(eps / 2) ** 2
        l0 = math.radians(L0)
        E = (y * math.sin(2 * l0) - 2 * e * math.sin(M) + 4 * e * y * math.sin(M) * math.cos(2 * l0)
             - 0.5 * y * y * math.sin(4 * l0) - 1.25 * e * e * math.sin(2 * M))
        eqt = 4 * math.degrees(E)
        phi = math.radians(lat)
        cos_ha = (math.cos(math.radians(90.833)) / (math.cos(phi) * math.cos(decl))
                  - math.tan(phi) * math.tan(decl))
        if not -1 <= cos_ha <= 1:
            return None
        ha = math.degrees(math.acos(cos_ha))
        minutes = 720 - 4 * (lon + (ha if rise else -ha)) - eqt
    return day * 86400 + int(round(minutes * 60))


def sun_events(lat, lon, since, until):
    out = []
    for day in range(since // 86400 - 1, until // 86400 + 2):
        for rise in (True, False):
            ts = sun_event(day, lat, lon, rise)
            if ts is not None and since <= ts <= until:
                out.append({"id": None, "ts": ts, "kind": "sunrise" if rise else "sunset",
                            "text": "Sunrise" if rise else "Sunset"})
    return sorted(out, key=lambda e: e["ts"])


def parse_ts(s):
    """Strict like parseTs(): 1-10 decimal digits, <= UINT32_MAX."""
    if not re.fullmatch(r"[0-9]{1,10}", s or ""):
        return None
    v = int(s)
    return v if v <= 0xFFFFFFFF else None


def normalize_text(s):
    """Same rules as evNormalizeText(); returns (text, error)."""
    if not isinstance(s, str):
        return None, "text is required"
    try:
        b = s.encode("utf-8")
    except UnicodeEncodeError:
        return None, "text is not valid UTF-8"
    a, e = 0, len(b)
    while a < e and (b[a] <= 0x20 or b[a] == 0x7F):
        a += 1
    while e > a and (b[e - 1] <= 0x20 or b[e - 1] == 0x7F):
        e -= 1
    if a == e:
        return None, "text must not be empty"
    if e - a > EVENT_TEXT_MAX:
        return None, "text longer than 100 bytes"
    out = bytes(0x20 if (c < 0x20 or c == 0x7F) else c for c in b[a:e])
    return out.decode("utf-8"), None


class Device:
    def __init__(self, args):
        self.lock = threading.Lock()
        self.boot = time.time()
        self.sensor = args.sensor
        self.rows = []  # [ts, t10, h10, ot10, oh10]
        self.cfg = {"name": "mycasita", "enabled": False, "host": "", "port": 1883, "user": "",
                    "pass": "", "topic": "mycasita", "interval": 60,
                    "lat": None, "lon": None, "place": ""}
        if not args.no_location:
            self.cfg.update(lat=27.9506, lon=-82.4572, place="Tampa, Florida")
        self.events = []  # dicts {id, ts, text}, kept sorted by ts
        self.next_id = 1
        if args.log:
            self.load_log(args.log, not args.no_shift, not args.no_outdoor_history)
        self.last_append = time.time()

    def load_log(self, path, shift, outdoor):
        data = json.load(open(path, encoding="utf-8"))
        delta = int(time.time() - 60 - data[-1][0]) if shift and data else 0
        for r in data:
            ts = int(r[0]) + delta
            t10 = None if r[1] is None else lround(r[1] * 10)
            h10 = None if r[2] is None else lround(r[2] * 10)
            if len(r) >= 6 and r[4] is not None:
                ot, oh = lround(r[4] * 10), lround(r[5] * 10)
            elif outdoor:
                ot, oh = synthetic_outdoor(ts)
            else:
                ot = oh = None
            self.rows.append([ts, t10, h10, ot, oh])
        print("loaded %d log rows from %s (shifted %+d s)" % (len(self.rows), path, delta))

    # simulated live reading: last logged value with a little drift
    def reading(self):
        now = time.time()
        if self.rows and self.rows[-1][1] is not None:
            t = self.rows[-1][1] / 10.0 + 0.3 * math.sin(now / 200)
            h = self.rows[-1][2] / 10.0 + 1.0 * math.cos(now / 300)
        else:
            t, h = 26 + math.sin(now / 900), 55 + 5 * math.cos(now / 700)
        if self.sensor == "DHT11":
            h = float(round(h))
        return round(t, 1), round(h, 1)

    def outdoor_live(self):
        if self.cfg["lat"] is None or self.cfg["lon"] is None:
            return None
        ot, oh = synthetic_outdoor(int(time.time()))
        return ot, oh

    def tick(self):
        """Append a 5-min sample like logSample() does."""
        now = time.time()
        if now - self.last_append < 300:
            return
        self.last_append = now
        t, h = self.reading()
        o = self.outdoor_live()
        self.rows.append([int(now), lround(t * 10), lround(h * 10),
                          o[0] if o else None, o[1] if o else None])


class Handler(BaseHTTPRequestHandler):
    server_version = "MyCasitaMock/2.0"
    dev = None
    index_html = b""
    openapi = b""

    def log_message(self, fmt, *a):
        sys.stderr.write("%s %s\n" % (self.command, fmt % a))

    def send(self, code, body, ctype="application/json"):
        if not isinstance(body, (bytes, bytearray)):
            body = json.dumps(body, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)

    def err(self, code, msg):
        self.send(code, {"error": msg})

    def body_json(self):
        n = int(self.headers.get("Content-Length") or 0)
        raw = self.rfile.read(n) if n else b""
        try:
            return json.loads(raw.decode("utf-8"))
        except (ValueError, UnicodeDecodeError):
            return None

    def range_args(self, q):
        since = until = 0
        for k in ("since", "until"):
            if k in q:
                v = parse_ts(q[k][0])
                if v is None:
                    self.err(400, "since/until must be unix timestamps")
                    return None
                if k == "since":
                    since = v
                else:
                    until = v
        return since, until

    def route(self):
        u = urlparse(self.path)
        q = parse_qs(u.query, keep_blank_values=True)
        p = u.path
        d = self.dev
        with d.lock:
            d.tick()
            m = re.fullmatch(r"/api/events/([^/]+)", p)
            if p == "/" and self.command == "GET":
                return self.send(200, self.index_html, "text/html")
            if p == "/openapi.json" and self.command == "GET":
                return self.send(200, self.openapi)
            if p == "/api/status" and self.command == "GET":
                return self.status()
            if p == "/api/history" and self.command == "GET":
                return self.history()
            if p == "/api/log" and self.command == "GET":
                r = self.range_args(q)
                if r is None:
                    return
                since, until = r
                return self.send(200, [row_json(x) for x in d.rows
                                       if x[0] >= since and (until == 0 or x[0] <= until)])
            if p == "/api/config":
                if self.command == "GET":
                    c = dict(d.cfg)
                    c["hasPass"] = bool(c.pop("pass"))
                    return self.send(200, c)
                if self.command == "POST":
                    return self.config_post()
            if p == "/api/events":
                if self.command == "GET":
                    r = self.range_args(q)
                    if r is None:
                        return
                    since, until = r
                    return self.send(200, self.events_with_sun(q, since, until))
                if self.command == "POST":
                    return self.event_post()
            if m and self.command in ("GET", "PUT", "DELETE"):
                return self.event_one(m.group(1))
        self.send(404, b"not found", "text/plain")

    do_GET = do_POST = do_PUT = do_DELETE = do_HEAD = lambda self: self.route()

    def status(self):
        d = self.dev
        t, h = d.reading()
        dw = dew10(lround(t * 10), lround(h * 10))
        o = d.outdoor_live()
        out = None
        if o:
            age = int(time.time()) % 900
            out = {"temp": tenths(o[0]), "hum": tenths(o[1]), "dew": tenths(dew10(*o)),
                   "age_s": age, "place": d.cfg["place"]}
        used = 8192 * 6 + len(d.rows) * 12 + len(d.events) * 109
        self.send(200, {"ok": True, "temp": t, "hum": h, "dew": tenths(dw), "sensor": d.sensor,
                        "rssi": -61, "uptime": int(time.time() - d.boot), "time": int(time.time()),
                        "heap": 39800, "name": d.cfg["name"], "host": d.cfg["name"] + ".local",
                        "version": "2.0.0-mock",
                        "mqtt": {"enabled": d.cfg["enabled"], "connected": d.cfg["enabled"]},
                        "outdoor": out, "fs": {"total": 1024000, "used": used}})

    def history(self):
        # 180 one-minute slots, step-filled from 5-min log rows like seedHistoryFromLog()
        d = self.dev
        now = int(time.time())
        temp, hum = [None] * HISTORY_LEN, [None] * HISTORY_LEN
        for r in d.rows:
            age = (now - r[0]) // 60
            if age < 0 or age >= HISTORY_LEN:
                continue
            for k in range(5):
                mm = age - k
                if mm < 0:
                    break
                temp[HISTORY_LEN - 1 - mm], hum[HISTORY_LEN - 1 - mm] = r[1], r[2]
        t, h = d.reading()
        temp[-1], hum[-1] = lround(t * 10), lround(h * 10)
        self.send(200, {"interval": 60, "temp": [tenths(v) for v in temp],
                        "hum": [tenths(v) for v in hum],
                        "dew": [tenths(dew10(a, b)) for a, b in zip(temp, hum)]})

    def config_post(self):
        d = self.dev
        b = self.body_json()
        if not isinstance(b, dict):
            return self.err(400, "bad json")
        new = {}
        for k, lim in (("lat", 90), ("lon", 180)):
            if k in b:
                v = b[k]
                if v is None:
                    new[k] = None
                elif isinstance(v, (int, float)) and not isinstance(v, bool) and -lim <= v <= lim:
                    new[k] = round(float(v), 5)
                else:
                    return self.err(400, "lat must be -90..90 and lon -180..180, or null")
        rename = False
        if isinstance(b.get("name"), str):
            n = re.sub(r"[^a-z0-9-]", "", b["name"].lower().replace(" ", "-").replace("_", "-"))[:31]
            n = n or "mycasita"
            rename = n != d.cfg["name"]
            d.cfg["name"] = n
        for k in ("enabled", "host", "port", "user", "topic", "interval", "place"):
            if b.get(k) is not None:
                d.cfg[k] = b[k]
        d.cfg["interval"] = max(5, min(3600, int(d.cfg["interval"] or 60)))
        d.cfg["place"] = str(d.cfg["place"]).encode("utf-8")[:48].decode("utf-8", "ignore")
        if b.get("pass"):
            d.cfg["pass"] = b["pass"]
        d.cfg.update(new)
        self.send(200, {"ok": True, "reboot": True} if rename else {"ok": True})

    def ts_arg(self, b):
        """(present, ts, ok)"""
        if "ts" not in b:
            return False, None, True
        v = b["ts"]
        ok = isinstance(v, int) and not isinstance(v, bool) and TIME_VALID_AFTER <= v <= 0xFFFFFFFF
        return True, v, ok

    def events_with_sun(self, q, since, until):
        """User events + generated sunrise/sunset, like handleEventsGet()."""
        d = self.dev
        evs = [dict(e, kind="user") for e in d.events
               if e["ts"] >= since and (until == 0 or e["ts"] <= until)]
        if d.cfg["lat"] is None or d.cfg["lon"] is None or q.get("auto", [""])[0] == "0":
            return evs
        a0 = since or (d.rows[0][0] if d.rows else 0)
        a1 = until or int(time.time())
        a0 = max(a0, a1 - 400 * 86400)
        if not a0 or a0 > a1:
            return evs
        sun = sun_events(d.cfg["lat"], d.cfg["lon"], a0, a1)
        return sorted(sun + evs, key=lambda e: (e["ts"], e["kind"] == "user"))

    def event_post(self):
        d = self.dev
        b = self.body_json()
        if not isinstance(b, dict):
            return self.err(400, "bad json")
        if not isinstance(b.get("text"), str):
            return self.err(400, "text is required")
        has, ts, ok = self.ts_arg(b)
        if not ok:
            return self.err(400, "ts must be a unix timestamp")
        if not has:
            ts = int(time.time())
        text, e = normalize_text(b["text"])
        if e:
            return self.err(400, e)
        if len(d.events) >= EVENTS_MAX:
            return self.err(409, "event limit reached (500), delete some first")
        ev = {"id": d.next_id, "ts": ts, "text": text}
        d.next_id += 1
        self.insert(ev)
        self.send(201, {"ok": True, "id": ev["id"], "ts": ts})

    def insert(self, ev):
        evs = self.dev.events
        i = 0
        while i < len(evs) and evs[i]["ts"] <= ev["ts"]:
            i += 1
        evs.insert(i, ev)

    def event_one(self, sid):
        d = self.dev
        eid = parse_ts(sid)
        if not eid:
            return self.err(400, "bad event id")
        ev = next((e for e in d.events if e["id"] == eid), None)
        if self.command == "GET":
            return self.send(200, dict(ev, kind="user")) if ev else self.err(404, "no such event")
        if self.command == "DELETE":
            if not ev:
                return self.err(404, "no such event")
            d.events.remove(ev)
            return self.send(200, {"ok": True})
        b = self.body_json()
        if not isinstance(b, dict):
            return self.err(400, "bad json")
        has, ts, ok = self.ts_arg(b)
        if not ok:
            return self.err(400, "ts must be a unix timestamp")
        has_text = "text" in b
        if has_text and not isinstance(b["text"], str):
            return self.err(400, "text must be a string")
        if not has and not has_text:
            return self.err(400, "nothing to update: send text and/or ts")
        text = None
        if has_text:
            text, e = normalize_text(b["text"])
            if e:
                return self.err(400, e)
        if not ev:
            return self.err(404, "no such event")
        d.events.remove(ev)
        if has:
            ev["ts"] = ts
        if text is not None:
            ev["text"] = text
        self.insert(ev)
        self.send(200, {"ok": True})


class Server(ThreadingHTTPServer):
    daemon_threads = True

    def server_bind(self):
        # HTTPServer.server_bind does a reverse-DNS getfqdn() that can hang
        # for a long time on some networks; the name is never used here.
        socketserver.TCPServer.server_bind(self)
        self.server_name, self.server_port = self.server_address[:2]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--log", help="JSON log dump (/api/log output) to seed the history")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("--bind", default="127.0.0.1")
    ap.add_argument("--sensor", default="DHT11", choices=["DHT11", "DHT22", "SHT30"])
    ap.add_argument("--no-shift", action="store_true", help="keep the log's original timestamps")
    ap.add_argument("--no-outdoor-history", action="store_true",
                    help="no synthetic outdoor values in the log (as right after migration)")
    ap.add_argument("--no-location", action="store_true", help="start with outdoor disabled")
    args = ap.parse_args()

    Handler.dev = Device(args)
    Handler.index_html = extract("web_ui.h", "INDEX_HTML", "HTML").encode("utf-8")
    spec = extract("openapi.h", "OPENAPI_JSON", "JSON")
    json.loads(spec)  # fail fast if the spec isn't valid JSON
    Handler.openapi = spec.encode("utf-8")
    srv = Server((args.bind, args.port), Handler)
    print("MyCasita mock on http://%s:%d/" % (args.bind, args.port), flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()

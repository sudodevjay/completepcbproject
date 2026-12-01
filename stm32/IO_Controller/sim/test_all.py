#!/usr/bin/env python3
"""End-to-end test of the firmware in the PC simulator (build/sim/io_sim.exe).

Every setting is changed the way the web page does it (POST /api/config), then
each protocol is driven by a real client / server written here:
  web login + API, TCP server, TCP client, UDP server (String + BACnet/IP),
  UDP client, MQTT (a small broker here), Modbus TCP, RS485 Modbus-RTU and
  String, HTTP URL API, input actions, settings check / persistence / factory.
The pins are checked on the simulated GPIO / TIM3 registers (port 19000).

    python sim/build_sim.py && python sim/test_all.py
"""
import base64
import http.client
import json
import os
import socket
import struct
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIMDIR = os.path.join(ROOT, "build", "sim")
EXE = os.path.join(SIMDIR, "io_sim.exe")
LO = "127.0.0.1"
USER, PASS = "admin", "Housys@123"

results = []


def check(name, ok, detail=""):
    results.append((name, bool(ok), detail))
    print(("  PASS  " if ok else "  FAIL  ") + name + ("" if ok else "   -> " + str(detail)))


def section(t):
    print("\n== " + t)


# ------------------------------------------------------------------ simulator

def kill_sim():
    subprocess.run(["taskkill", "/F", "/IM", "io_sim.exe"], capture_output=True)
    time.sleep(0.5)


def wait_up(timeout=15):
    end = time.time() + timeout
    while time.time() < end:
        try:
            st, _, _ = req("GET", "/api/info")
            if st == 200:
                return True
        except OSError:
            pass
        time.sleep(0.3)
    return False


def wait_restart():
    time.sleep(2.0)            # 1.5 s reboot delay in the firmware + exec
    ok = wait_up()
    ctl_reset()
    return ok


def start_sim(fresh=True):
    kill_sim()
    if fresh:
        try:
            os.remove(os.path.join(SIMDIR, "sim_eeprom.bin"))
        except FileNotFoundError:
            pass
    log = open(os.path.join(SIMDIR, "sim.log"), "a")
    subprocess.Popen([EXE], cwd=SIMDIR, stdout=log, stderr=log)
    return wait_up()


# ------------------------------------------------------------------ HTTP

def req(method, path, body=None, auth="login", timeout=5):
    c = http.client.HTTPConnection(LO, 8080, timeout=timeout)
    h = {}
    if auth == "login":
        auth = (USER, PASS)
    if auth:
        h["Authorization"] = "Basic " + base64.b64encode(("%s:%s" % auth).encode()).decode()
    if body is not None:
        h["Content-Type"] = "application/x-www-form-urlencoded"
    c.request(method, path, body=body, headers=h)
    r = c.getresponse()
    data = r.read()
    c.close()
    return r.status, dict(r.getheaders()), data


def api(path, body=None):
    st, _, data = req("POST" if body is not None else "GET", path, body)
    return json.loads(data) if st == 200 else {"_status": st}


def save(form):
    from urllib.parse import urlencode
    return api("/api/config", urlencode(form))


# ------------------------------------------------------------------ test pins

_ctl = None


def ctl_reset():
    global _ctl
    if _ctl:
        _ctl.close()
    _ctl = None


def ctl(cmd):
    global _ctl
    for _ in range(2):
        try:
            if _ctl is None:
                _ctl = socket.create_connection((LO, 19000), timeout=3)
                _ctl.settimeout(3)
            _ctl.sendall((cmd + "\n").encode())
            buf = b""
            while not buf.endswith(b"\n"):
                buf += _ctl.recv(256)
            return buf.decode().strip()
        except OSError:
            ctl_reset()
            time.sleep(0.5)
    return ""


def pins():
    r = ctl("PINS?")              # DO=1000 PWM=0,0,0,0 DE=0
    d = dict(p.split("=") for p in r.split())
    return d["DO"], [int(x) for x in d["PWM"].split(",")], d["DE"]


def settle(t=0.15):
    time.sleep(t)


# ------------------------------------------------------------------ line helpers

def recv_until(s, token, timeout=3.0):
    s.settimeout(0.2)
    buf = b""
    end = time.time() + timeout
    while time.time() < end:
        try:
            d = s.recv(1024)
            if not d:
                break
            buf += d
            if token.encode() in buf:
                break
        except socket.timeout:
            pass
    return buf.decode(errors="replace")


def drain(s, t=0.15):
    """drops what is waiting (event lines such as DO1=1 that follow a change)"""
    s.settimeout(t)
    try:
        while True:
            if isinstance(s, socket.socket) and s.type == socket.SOCK_DGRAM:
                s.recvfrom(1500)
            elif not s.recv(4096):
                break
    except (socket.timeout, OSError):
        pass


def tcp_cmd(s, line, token=None):
    drain(s)
    s.sendall((line + "\r\n").encode())
    got = recv_until(s, token or "\n").strip()
    if token is None and got:
        # the answer is the first line; an event line (e.g. DO1=0 after a
        # change) may come in the same packet right behind it
        got = got.splitlines()[0].strip()
    return got


# ------------------------------------------------------------------ peers the firmware connects to

class TcpPeer:
    """TCP server for the firmware's TCP client."""
    def __init__(self, port):
        self.ls = socket.socket()
        self.ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.ls.bind((LO, port))
        self.ls.listen(4)
        self.conn = None
        threading.Thread(target=self._acc, daemon=True).start()

    def _acc(self):
        while True:
            c, _ = self.ls.accept()
            self.conn = c


class MiniBroker:
    """Just enough MQTT 3.1.1 broker to test the firmware client."""
    def __init__(self, port):
        self.ls = socket.socket()
        self.ls.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.ls.bind((LO, port))
        self.ls.listen(4)
        self.conn = None
        self.connect = None
        self.subs = []
        self.pubs = []           # (topic, payload, retain)
        self.lock = threading.Lock()
        threading.Thread(target=self._acc, daemon=True).start()

    def _acc(self):
        while True:
            c, _ = self.ls.accept()
            self.conn = c
            threading.Thread(target=self._run, args=(c,), daemon=True).start()

    @staticmethod
    def _read(c, n):
        b = b""
        while len(b) < n:
            d = c.recv(n - len(b))
            if not d:
                raise OSError("closed")
            b += d
        return b

    def _run(self, c):
        try:
            while True:
                h = self._read(c, 1)[0]
                ln, mul = 0, 1
                while True:
                    b = self._read(c, 1)[0]
                    ln += (b & 0x7F) * mul
                    mul *= 128
                    if not b & 0x80:
                        break
                body = self._read(c, ln)
                t = h >> 4
                if t == 1:
                    self.connect = self._parse_connect(body)
                    c.sendall(b"\x20\x02\x00\x00")
                elif t == 8:
                    pid = body[:2]
                    tl = struct.unpack(">H", body[2:4])[0]
                    self.subs.append(body[4:4 + tl].decode())
                    c.sendall(b"\x90\x03" + pid + b"\x00")
                elif t == 3:
                    tl = struct.unpack(">H", body[:2])[0]
                    with self.lock:
                        self.pubs.append((body[2:2 + tl].decode(), body[2 + tl:].decode(), h & 1))
                elif t == 12:
                    c.sendall(b"\xd0\x00")
        except OSError:
            pass

    @staticmethod
    def _parse_connect(b):
        p = 0
        def s():
            nonlocal p
            n = struct.unpack(">H", b[p:p + 2])[0]
            v = b[p + 2:p + 2 + n].decode()
            p += 2 + n
            return v
        proto = s(); level = b[p]; flags = b[p + 1]; ka = struct.unpack(">H", b[p + 2:p + 4])[0]; p += 4
        cid = s(); user = s() if flags & 0x80 else None; pw = s() if flags & 0x40 else None
        return dict(proto=proto, level=level, flags=flags, keepalive=ka, client=cid, user=user, password=pw)

    def publish(self, topic, payload):
        t = topic.encode(); pl = payload.encode()
        body = struct.pack(">H", len(t)) + t + pl
        self.conn.sendall(bytes([0x30, len(body)]) + body)

    def wait_pub(self, cond, timeout=3.0):
        end = time.time() + timeout
        while time.time() < end:
            with self.lock:
                for p in self.pubs:
                    if cond(p):
                        return p
            time.sleep(0.05)
        return None


# ------------------------------------------------------------------ Modbus

def mb_tcp(s, tid, pdu, unit=1):
    s.sendall(struct.pack(">HHHB", tid, 0, len(pdu) + 1, unit) + pdu)
    h = b""
    while len(h) < 7:
        h += s.recv(7 - len(h))
    t, p, ln, u = struct.unpack(">HHHB", h)
    body = b""
    while len(body) < ln - 1:
        body += s.recv(ln - 1 - len(body))
    return t, body


def crc16(b):
    c = 0xFFFF
    for x in b:
        c ^= x
        for _ in range(8):
            c = (c >> 1) ^ 0xA001 if c & 1 else c >> 1
    return c


def rtu(s, frame, timeout=1.0):
    s.sendall(frame + struct.pack("<H", crc16(frame)))
    s.settimeout(timeout)
    buf = b""
    try:
        while True:
            buf += s.recv(256)
            if len(buf) >= 5 and crc16(buf) == 0:
                break
    except socket.timeout:
        pass
    return buf


# ------------------------------------------------------------------ BACnet

def oid(t, i):
    return struct.pack(">I", (t << 22) | i)


def bac_req(u, apdu, invoke):
    npdu = b"\x01\x04"
    pkt = npdu + apdu
    u.sendto(b"\x81\x0a" + struct.pack(">H", len(pkt) + 4) + pkt, (LO, 47808))
    end = time.time() + 2
    while time.time() < end:
        try:
            d, _ = u.recvfrom(1500)
        except socket.timeout:
            continue
        a = d[4 + 2:]                   # BVLC 4 + NPDU 2 (no routing in replies)
        if len(a) >= 2 and a[1] == invoke:
            return a
    return b""


def rp(u, inv, t, i, prop):
    return bac_req(u, bytes([0x00, 0x05, inv, 0x0C, 0x0C]) + oid(t, i) + bytes([0x19, prop]), inv)


def wp(u, inv, t, i, prop, value, prio=None):
    a = bytes([0x00, 0x05, inv, 0x0F, 0x0C]) + oid(t, i) + bytes([0x19, prop, 0x3E]) + value + b"\x3F"
    if prio:
        a += bytes([0x49, prio])
    return bac_req(u, a, inv)


# ================================================================== tests

def main():
    global PASS
    if not os.path.exists(EXE):
        print("build first: python sim/build_sim.py")
        return 1
    peer = TcpPeer(17001)
    broker = MiniBroker(17883)
    udp_peer = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    udp_peer.bind((LO, 17002))
    udp_peer.settimeout(0.3)

    section("start (fresh EEPROM = factory defaults)")
    check("simulator starts, web server answers", start_sim(True))

    # ---------------------------------------------------------------- web
    section("web page + login")
    st, hd, _ = req("GET", "/", auth=None)
    check("no login -> 401 + browser login prompt", st == 401 and "Basic" in hd.get("WWW-Authenticate", ""), (st, hd))
    st, _, _ = req("GET", "/", auth=(USER, "wrong"))
    check("wrong password -> 401", st == 401, st)
    st, hd, body = req("GET", "/")
    check("right login -> web page (HTML)", st == 200 and b"<title>" in body and len(body) > 15000, (st, len(body)))
    info = api("/api/info")
    check("/api/info: model, IP, MAC", info.get("model") == "HS-NIO-8" and info.get("ip") == "192.168.1.200"
          and info.get("mac") == "00:08:DC:4E:49:01", info)
    cfg = api("/api/config")
    check("/api/config: settings by name, passwords not sent", cfg.get("tcps_port") == 4196 and "web_pass" not in cfg
          and "mqtt_pass" not in cfg and cfg.get("di1_name") == "DI-1", list(cfg)[:5])

    # ---------------------------------------------------------------- settings check
    section("settings are checked before saving")
    r = save({"ip": "300.1.1.1"})
    check("bad IP refused", r.get("ok") is False and "ip" in r.get("err", ""), r)
    r = save({"subnet": "255.0.255.0"})
    check("bad netmask refused", r.get("ok") is False, r)
    r = save({"tcps_port": "80"})
    check("TCP server on port 80 (web page) refused", r.get("ok") is False, r)
    r = save({"rs_addr": "250"})
    check("RS485 address 250 refused (1..247)", r.get("ok") is False, r)
    r = save({"mac": "01:00:00:00:00:01"})
    check("multicast MAC refused", r.get("ok") is False, r)

    # ---------------------------------------------------------------- configure everything
    section("Protocol page: enable everything (saved like the web page does)")
    r = save({
        "tcps_en": 1, "tcps_port": 4196,
        "tcpc_en": 1, "tcpc_ip": LO, "tcpc_port": 17001,
        "udps_en": 1, "udps_proto": 1, "udps_port": 47808, "bac_name": "Test-NIO", "bac_auto": 1,
        "udpc_en": 1, "udpc_ip": LO, "udpc_port": 17002,
        "mqtt_en": 1, "mqtt_ip": LO, "mqtt_port": 17883, "mqtt_user": "tester", "mqtt_pass": "secret1",
        "mqtt_client": "nio-test", "mqtt_state": "nio/state", "mqtt_cmd": "nio/set",
        "mbt_en": 1, "mbt_port": 502,
        "rs_en": 1, "rs_proto": 1, "rs_addr": 5, "rs_baud": 9600, "rs_stop": 1, "rs_parity": 0,
        "http_en": 1, "http_secret": "abc",
    })
    check("save -> ok, controller restarts", r.get("ok") is True and r.get("reboot") is True, r)
    check("controller back after restart", wait_restart())
    cfg = api("/api/config")
    check("settings kept over the restart (EEPROM)", cfg.get("tcpc_port") == 17001 and cfg.get("mqtt_cmd") == "nio/set"
          and cfg.get("rs_addr") == 5 and cfg.get("bac_name") == "Test-NIO", cfg)

    # ---------------------------------------------------------------- TCP server
    section("TCP server (String) on 4196")
    s = socket.create_connection((LO, 4196), timeout=3)
    check("PING -> PONG", tcp_cmd(s, "PING") == "PONG")
    check("DO1=1 -> DO1=1", tcp_cmd(s, "DO1=1") == "DO1=1")
    settle()
    check("relay R1 pin (PA12) is on", pins()[0] == "1000", pins())
    t = tcp_cmd(s, "do1=t")
    check("do1=t (lower case) toggles -> DO1=0", t == "DO1=0", t)
    a = tcp_cmd(s, "AO2=750")
    settle()
    check("AO2=750 -> PWM CCR2 = 750", a == "AO2=750" and pins()[1][1] == 750, (a, pins()))
    check("STATUS? lists DI/DO/AI/AO", tcp_cmd(s, "STATUS?").startswith("DI=00000000;DO=0000;AI="))
    check("unknown command -> ERR", tcp_cmd(s, "HELLO") == "ERR")
    check("DO9=1 (no such output) -> ERR", tcp_cmd(s, "DO9=1") == "ERR")
    p = tcp_cmd(s, "DO3=P400")
    settle(0.1)
    on = pins()[0][2]
    time.sleep(0.6)
    check("DO3=P400 pulse: on, then off by itself", p == "DO3=1" and on == "1" and pins()[0][2] == "0", (p, on, pins()))
    recv_until(s, "\n", 0.3)    # drop the pulse-end event

    # ---------------------------------------------------------------- TCP client
    section("TCP client -> 127.0.0.1:17001")
    for _ in range(40):
        if peer.conn:
            break
        time.sleep(0.2)
    check("controller connected to our TCP server", peer.conn is not None)
    if peer.conn:
        check("command from the server side: DO2=1", tcp_cmd(peer.conn, "DO2=1") == "DO2=1")
        settle()
        check("relay R2 pin (PA11) is on", pins()[0][1] == "1", pins())

    # ---------------------------------------------------------------- UDP client
    section("UDP client -> 127.0.0.1:17002")
    drain(udp_peer)
    udp_peer.sendto(b"DO2=0", (LO, 40002))
    try:
        d, _ = udp_peer.recvfrom(256)
        d = d.decode().strip()
    except socket.timeout:
        d = ""
    # the DO2 change event and the answer both arrive; either order
    got = [d]
    try:
        got.append(udp_peer.recvfrom(256)[0].decode().strip())
    except socket.timeout:
        pass
    check("command to UDP client port -> answer at 17002", "DO2=0" in got, got)

    # ---------------------------------------------------------------- MQTT
    section("MQTT -> mini broker 127.0.0.1:17883")
    for _ in range(40):
        if broker.subs:
            break
        time.sleep(0.2)
    c = broker.connect or {}
    check("CONNECT: MQTT 3.1.1, client id, user, password", c.get("proto") == "MQTT" and c.get("level") == 4 and
          c.get("client") == "nio-test" and c.get("user") == "tester" and c.get("password") == "secret1", c)
    check("SUBSCRIBE to the command topic", broker.subs == ["nio/set"], broker.subs)
    p = broker.wait_pub(lambda x: x[0] == "nio/state")
    check("state published (retained JSON)", p is not None and p[2] == 1 and json.loads(p[1]).get("do") is not None, p)
    n0 = len(broker.pubs)
    broker.publish("nio/set", "DO4=1")
    p = broker.wait_pub(lambda x: x[0] == "nio/state" and json.loads(x[1])["do"][3] == 1)
    settle()
    check("command DO4=1 on nio/set -> relay on + new state", p is not None and pins()[0][3] == "1", (p, pins()))

    # ---------------------------------------------------------------- input event everywhere
    section("input change -> event on every channel")
    for k in (s, peer.conn, udp_peer):
        if k:
            drain(k, 0.3)
    udp_peer.settimeout(1.0)
    broker.pubs.clear()
    ctl("DI 3 1")
    ev_s = recv_until(s, "DI3=1")
    ev_c = recv_until(peer.conn, "DI3=1") if peer.conn else ""
    try:
        ev_u = udp_peer.recvfrom(256)[0].decode()
    except socket.timeout:
        ev_u = ""
    p = broker.wait_pub(lambda x: x[0] == "nio/state" and json.loads(x[1])["di"][2] == 1)
    check("TCP server client got DI3=1", "DI3=1" in ev_s, ev_s)
    check("TCP client connection got DI3=1", "DI3=1" in ev_c, ev_c)
    check("UDP client peer got DI3=1", "DI3=1" in ev_u, ev_u)
    check("MQTT state shows DI3 = 1", p is not None, broker.pubs)
    check("DI? reads it back", tcp_cmd(s, "DI3?") == "DI3=1")

    # ---------------------------------------------------------------- Modbus TCP
    section("Modbus TCP (port 502 -> 1502 on the PC)")
    m = socket.create_connection((LO, 1502), timeout=3)
    t, b = mb_tcp(m, 1, struct.pack(">BHH", 6, 0, 500))
    settle()
    check("FC06 HR0=500 -> AO1 PWM 500", b == struct.pack(">BHH", 6, 0, 500) and pins()[1][0] == 500, (b, pins()))
    t, b = mb_tcp(m, 2, struct.pack(">BHH", 3, 0, 4))
    check("FC03 read HR0..3 = 500,750,0,0", b == bytes([3, 8]) + struct.pack(">4H", 500, 750, 0, 0), b.hex())
    t, b = mb_tcp(m, 3, struct.pack(">BHH", 5, 0, 0xFF00))
    settle()
    check("FC05 coil0 ON -> DO1 pin on", t == 3 and pins()[0][0] == "1", pins())
    t, b = mb_tcp(m, 4, struct.pack(">BHH", 1, 0, 4))
    check("FC01 read coils = DO1+DO4 (0b1001)", b == bytes([1, 1, 0b1001]), b.hex())
    t, b = mb_tcp(m, 5, struct.pack(">BHH", 2, 0, 8))
    check("FC02 read DI = DI3 (0b100)", b == bytes([2, 1, 0b100]), b.hex())
    ctl("AI 2 2048")
    time.sleep(1.2)             # the filter settles in ~1 s (4 channels, 1/4 per sample)
    t, b = mb_tcp(m, 6, struct.pack(">BHH", 4, 0, 8))
    vals = struct.unpack(">8H", b[2:]) if len(b) == 18 else ()
    check("FC04 AI2 raw = 2048 and mV = 1650", len(vals) == 8 and vals[1] == 2048 and vals[5] == 1650, vals)
    t, b = mb_tcp(m, 7, struct.pack(">BHHB", 15, 0, 4, 1) + bytes([0b0110]))
    settle()
    check("FC15 write coils 0..3 = 0110", b == struct.pack(">BHH", 15, 0, 4) and pins()[0] == "0110", (b.hex(), pins()))
    t, b = mb_tcp(m, 8, struct.pack(">BHHB", 16, 2, 2, 4) + struct.pack(">HH", 100, 1000))
    settle()
    check("FC16 HR2..3 = 100,1000 -> PWM", pins()[1][2:] == [100, 1000], pins())
    t, b = mb_tcp(m, 9, struct.pack(">BHH", 1, 10, 1))
    check("bad address -> exception 02", b == bytes([0x81, 0x02]), b.hex())
    t, b = mb_tcp(m, 10, struct.pack(">BHH", 6, 0, 2000))
    check("value out of range -> exception 03", b == bytes([0x86, 0x03]), b.hex())
    t, b = mb_tcp(m, 11, struct.pack(">BHH", 0x2B, 0, 0))
    check("unknown function -> exception 01", b == bytes([0xAB, 0x01]), b.hex())
    m.close()

    # ---------------------------------------------------------------- RS485 Modbus RTU
    section("RS485 Modbus-RTU (slave address 5, 9600 8N1)")
    r4 = socket.create_connection((LO, 15485), timeout=3)
    time.sleep(0.2)
    a = rtu(r4, struct.pack(">BBHH", 5, 3, 0, 2))
    check("FC03 addr 5 -> answer with good CRC", len(a) == 9 and crc16(a) == 0 and a[:3] == bytes([5, 3, 4]), a.hex())
    a = rtu(r4, struct.pack(">BBHH", 6, 3, 0, 2), 0.5)
    check("other address (6) -> no answer", a == b"", a.hex())
    off_before = pins()[0][0]
    a = rtu(r4, struct.pack(">BBHH", 5, 5, 0, 0xFF00))
    settle()
    check("FC05 coil0 on over RS485 -> DO1 pin", off_before == "0" and crc16(a) == 0 and pins()[0][0] == "1",
          (off_before, a.hex(), pins()))
    bad = struct.pack(">BBHH", 5, 3, 0, 2) + b"\x00\x00"
    r4.sendall(bad)
    r4.settimeout(0.5)
    try:
        a = r4.recv(64)
    except socket.timeout:
        a = b""
    check("bad CRC -> ignored", a == b"", a.hex())
    check("DE pin back to receive (low) after answering", pins()[2] == "0", pins())

    # ---------------------------------------------------------------- HTTP URL API
    section("HTTP Server (URL API)")
    st, _, d = req("GET", "/cmd?s=abc&c=DO1%3D1", auth=None)
    settle()
    check("/cmd?s=abc&c=DO1=1 without login -> DO1=1", st == 200 and d == b"DO1=1" and pins()[0][0] == "1", (st, d))
    st, _, d = req("GET", "/cmd?s=nope&c=DO1%3D0", auth=None)
    check("wrong secret -> 403", st == 403, st)
    r = api("/api/do", "n=1&v=0")
    check("web Output page: /api/do DO1 off", r.get("do", [1])[0] == 0)
    r = api("/api/ao", "n=4&v=333")
    settle()
    check("web Analog page: /api/ao AO4=33.3 % -> PWM 333", pins()[1][3] == 333, pins())
    r = api("/api/io")
    check("/api/io live values", r.get("di", [0] * 8)[2] == 1 and len(r.get("aimv", [])) == 4, r)

    # ---------------------------------------------------------------- input actions (live, no restart)
    section("Input page: actions (saved live, no restart)")
    ctl("DI 1 0")
    api("/api/do", "n=0&v=0")
    r = save({"di1_action": 2, "di1_target": 1, "di2_action": 1, "di2_target": 2,
              "di4_action": 3, "di4_target": 3, "di4_pulse": 300, "di1_name": "Door"})
    check("save -> ok, no restart", r.get("ok") is True and r.get("reboot") is False, r)
    ctl("DI 1 1"); time.sleep(0.15); a1 = pins()[0][0]
    ctl("DI 1 0"); time.sleep(0.15); a2 = pins()[0][0]
    ctl("DI 1 1"); time.sleep(0.15); a3 = pins()[0][0]
    check("DI1 Toggle -> DO1: on, stays on, off", (a1, a2, a3) == ("1", "1", "0"), (a1, a2, a3))
    ctl("DI 2 1"); time.sleep(0.15); b1 = pins()[0][1]
    ctl("DI 2 0"); time.sleep(0.15); b2 = pins()[0][1]
    check("DI2 Follow -> DO2 follows", (b1, b2) == ("1", "0"), (b1, b2))
    ctl("DI 4 1"); time.sleep(0.12); c1 = pins()[0][2]; time.sleep(0.4); c2 = pins()[0][2]
    check("DI4 Pulse 300 ms -> DO3 on then off", (c1, c2) == ("1", "0"), (c1, c2))
    ctl("DI 1 0"); ctl("DI 4 0")
    r = save({"di5_invert": 1})
    time.sleep(0.15)
    check("DI5 invert: idle input reads active", api("/api/io")["di"][4] == 1)
    save({"di5_invert": 0})

    # ---------------------------------------------------------------- BACnet/IP
    section("BACnet/IP (UDP server protocol BACnet/IP, port 47808)")
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.bind((LO, 47809))         # 47808 belongs to the controller on this PC
    u.settimeout(0.3)
    u.sendto(bytes.fromhex("810a000801001008"), (LO, 47808))   # Who-Is
    iam = b""
    end = time.time() + 2
    while time.time() < end and not iam:
        try:
            d, _ = u.recvfrom(1500)
            if d[6:8] == b"\x10\x00":
                iam = d
        except socket.timeout:
            pass
    inst = info.get("bac_instance")
    check("Who-Is -> I-Am with the device instance", iam[8:13] == b"\xc4" + oid(8, inst), iam.hex())
    a = rp(u, 1, 8, inst, 77)
    check("ReadProperty Device Object_Name = Test-NIO", a[:2] == b"\x30\x01" and b"Test-NIO" in a, a.hex())
    a = rp(u, 2, 8, inst, 76)
    check("ReadProperty Object_List (21 objects)", a[:2] == b"\x30\x02" and a.count(b"\xc4") == 21, a.hex())
    a = rp(u, 3, 3, 3, 85)
    check("BI3 Present_Value = active (DI3 is on)", a.endswith(b"\x3e\x91\x01\x3f"), a.hex())
    a = rp(u, 4, 3, 1, 77)
    check("BI1 Object_Name = Door (name from the Input page)", b"Door" in a, a.hex())
    a = wp(u, 5, 4, 2, 85, b"\x91\x01", 8)
    settle()
    check("WriteProperty BO2 active @ priority 8 -> R2 on", a == b"\x20\x05\x0f" and pins()[0][1] == "1", (a.hex(), pins()))
    a = rp(u, 6, 4, 2, 87)
    check("BO2 Priority_Array slot 8 = active", a.count(b"\x00") >= 15 and b"\x91\x01" in a, a.hex())
    a = wp(u, 7, 4, 2, 85, b"\x00", 8)
    settle()
    check("relinquish (Null) -> R2 off (Relinquish_Default)", a == b"\x20\x07\x0f" and pins()[0][1] == "0", pins())
    a = wp(u, 8, 1, 1, 85, b"\x44" + struct.pack(">f", 25.0), 10)
    settle()
    check("WriteProperty AO1 = 25.0 % -> PWM 250", a == b"\x20\x08\x0f" and pins()[1][0] == 250, (a.hex(), pins()))
    a = wp(u, 9, 1, 1, 85, b"\x44" + struct.pack(">f", 150.0), 10)
    check("AO1 = 150 % -> Error value-out-of-range", a[:1] == b"\x50" and a.endswith(b"\x91\x02\x91\x25"), a.hex())
    a = wp(u, 10, 3, 1, 85, b"\x91\x01")
    check("write to an input -> Error write-access-denied", a[:1] == b"\x50" and a.endswith(b"\x91\x28"), a.hex())
    a = bac_req(u, bytes([0x00, 0x05, 11, 0x0E, 0x0C]) + oid(4, 1) + b"\x1e\x09\x08\x1f", 11)
    check("ReadPropertyMultiple BO1 ALL", a[:3] == b"\x30\x0b\x0e" and b"\x29\x55" in a and b"\x29\x57" in a, a.hex())
    a = rp(u, 12, 0, 9, 85)
    check("unknown object AI9 -> Error unknown-object", a[:1] == b"\x50" and a.endswith(b"\x91\x01\x91\x1f"), a.hex())
    st = api("/api/info")["proto"]
    check("Index page: protocol states", st.get("TCP Client") == "connected" and st.get("MQTT") == "connected"
          and st.get("UDP Server (BACnet/IP)") == "open" and st.get("RS485") == "Modbus-RTU", st)

    # ---------------------------------------------------------------- String on UDP server + RS485
    section("UDP server + RS485 switched to String")
    r = save({"udps_proto": 0, "udps_port": 4197, "rs_proto": 0})
    check("save -> restart", r.get("reboot") is True, r)
    check("controller back", wait_restart())
    u.sendto(b"PING\r\n", (LO, 4197))
    try:
        d = u.recvfrom(256)[0].decode().strip()
    except socket.timeout:
        d = ""
    check("UDP server String: PING -> PONG (to the sender)", d == "PONG", d)
    u.sendto(b"DO?", (LO, 4197))
    try:
        d = u.recvfrom(256)[0].decode().strip()
    except socket.timeout:
        d = ""
    check("UDP server String: DO? answers", d.startswith("DO="), d)
    try:
        r4.close()
    except OSError:
        pass
    r4 = socket.create_connection((LO, 15485), timeout=3)
    time.sleep(0.2)
    r4.sendall(b"PING\r\n")
    check("RS485 String: PING -> PONG", recv_until(r4, "PONG").strip() == "PONG")
    ctl("DI 6 1")
    check("RS485 String: event DI6=1", "DI6=1" in recv_until(r4, "DI6=1"))
    ctl("DI 6 0")

    # ---------------------------------------------------------------- system
    section("System page: password, factory reset")
    r = save({"web_pass": "NewPass9"})
    check("password changed (live)", r.get("ok") is True and r.get("reboot") is False, r)
    st, _, _ = req("GET", "/api/info", auth=(USER, "Housys@123"))
    st2, _, _ = req("GET", "/api/info", auth=(USER, "NewPass9"))
    check("old password refused, new one works", st == 401 and st2 == 200, (st, st2))
    PASS = "NewPass9"     # req() reads PASS at call time
    r = save({"web_pass": "ab"})
    check("too-short password refused", r.get("ok") is False, r)
    r = api("/api/factory", "x=1")
    check("factory reset -> restart", r.get("ok") is True, r)
    PASS = "Housys@123"
    check("back with factory settings (old password)", wait_restart())
    cfg = api("/api/config")
    check("factory defaults again", cfg.get("tcpc_en") == 0 and cfg.get("di1_name") == "DI-1", cfg)

    kill_sim()
    n_ok = sum(1 for r in results if r[1])
    print("\n%d / %d passed" % (n_ok, len(results)))
    for name, ok, det in results:
        if not ok:
            print("FAILED:", name, det)
    return 0 if n_ok == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())

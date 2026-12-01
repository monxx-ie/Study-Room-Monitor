"""A very small MQTT broker for PC tests only (QoS 0, exact topic match,
retained messages, last will, optional user/password)."""
import socket
import struct
import threading


def _enc_len(n):
    out = bytearray()
    while True:
        d = n % 128
        n //= 128
        if n:
            d |= 0x80
        out.append(d)
        if not n:
            return bytes(out)


def _read_str(buf, pos):
    n = struct.unpack(">H", buf[pos:pos + 2])[0]
    return buf[pos + 2:pos + 2 + n].decode(), pos + 2 + n


class Client:
    def __init__(self, sock):
        self.sock = sock
        self.subs = set()
        self.will = None
        self.clean_exit = False
        self.lock = threading.Lock()

    def send(self, b0, body):
        with self.lock:
            try:
                self.sock.sendall(bytes([b0]) + _enc_len(len(body)) + body)
            except OSError:
                pass


class MiniBroker:
    def __init__(self, port, user=None, password=None):
        self.user, self.password = user, password
        self.clients = []
        self.retained = {}
        self.lock = threading.Lock()
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(("127.0.0.1", port))
        self.srv.listen(8)
        self.running = True
        threading.Thread(target=self._accept, daemon=True).start()

    def stop(self):
        self.running = False
        try:
            self.srv.close()
        except OSError:
            pass

    def _accept(self):
        while self.running:
            try:
                s, _ = self.srv.accept()
            except OSError:
                return
            threading.Thread(target=self._serve, args=(s,), daemon=True).start()

    def _route(self, topic, payload, retain):
        if retain:
            with self.lock:
                if payload:
                    self.retained[topic] = payload
                else:
                    self.retained.pop(topic, None)
        body = struct.pack(">H", len(topic.encode())) + topic.encode() + payload
        with self.lock:
            targets = [c for c in self.clients if topic in c.subs]
        for c in targets:
            c.send(0x30, body)

    def _serve(self, sock):
        c = Client(sock)
        try:
            while True:
                first = sock.recv(1)
                if not first:
                    break
                mul, rl = 1, 0
                while True:
                    d = sock.recv(1)[0]
                    rl += (d & 0x7F) * mul
                    mul *= 128
                    if not d & 0x80:
                        break
                body = b""
                while len(body) < rl:
                    chunk = sock.recv(rl - len(body))
                    if not chunk:
                        raise OSError
                    body += chunk
                t = first[0] >> 4
                if t == 1:                                    # CONNECT
                    _, pos = _read_str(body, 0)
                    pos += 1
                    flags = body[pos]
                    pos += 1 + 2
                    _, pos = _read_str(body, pos)             # client id
                    if flags & 0x04:
                        wt, pos = _read_str(body, pos)
                        n = struct.unpack(">H", body[pos:pos + 2])[0]
                        wm = body[pos + 2:pos + 2 + n]
                        pos += 2 + n
                        c.will = (wt, wm, bool(flags & 0x20))
                    u = p = None
                    if flags & 0x80:
                        u, pos = _read_str(body, pos)
                    if flags & 0x40:
                        p, pos = _read_str(body, pos)
                    if self.user is not None and (u != self.user or p != self.password):
                        c.send(0x20, bytes([0, 4]))           # bad user name or password
                        break
                    with self.lock:
                        self.clients.append(c)
                    c.send(0x20, bytes([0, 0]))
                elif t == 8:                                  # SUBSCRIBE
                    pid = body[:2]
                    topic, pos = _read_str(body, 2)
                    c.subs.add(topic)
                    c.send(0x90, pid + b"\x00")
                    with self.lock:
                        ret = self.retained.get(topic)
                    if ret is not None:
                        c.send(0x31, struct.pack(">H", len(topic.encode())) + topic.encode() + ret)
                elif t == 3:                                  # PUBLISH
                    topic, pos = _read_str(body, 0)
                    self._route(topic, body[pos:], bool(first[0] & 1))
                elif t == 12:                                 # PINGREQ
                    c.send(0xD0, b"")
                elif t == 14:                                 # DISCONNECT
                    c.clean_exit = True
                    break
        except (OSError, IndexError):
            pass
        finally:
            with self.lock:
                if c in self.clients:
                    self.clients.remove(c)
            if c.will and not c.clean_exit:
                self._route(c.will[0], c.will[1], c.will[2])
            try:
                sock.close()
            except OSError:
                pass

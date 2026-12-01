"""Tiny MQTT 3.1.1 client (QoS 0) using only the Python standard library.

Used by tools/cmd_trials.py and the PC tests, so nothing has to be installed.
For everyday work you can use any MQTT app (MQTTX, MQTT Explorer) instead.
"""
import socket
import struct
import time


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


def _s(text):
    b = text.encode()
    return struct.pack(">H", len(b)) + b


class MqttError(Exception):
    pass


class MqttLite:
    def __init__(self, host, port=1883, client_id="tool", user=None, password=None, keepalive=30, timeout=5):
        self.sock = socket.create_connection((host, port), timeout=timeout)
        flags = 0x02
        body = _s("MQTT") + bytes([4])
        payload = _s(client_id)
        if user:
            flags |= 0x80
            payload += _s(user)
            if password:
                flags |= 0x40
                payload += _s(password)
        body += bytes([flags]) + struct.pack(">H", keepalive) + payload
        self._send(0x10, body)
        pkt = self._read_packet(timeout)
        if pkt is None or pkt[0] != 0x20 or len(pkt[1]) < 2:
            raise MqttError("no CONNACK")
        if pkt[1][1] != 0:
            raise MqttError("broker refused the connection (code %d)" % pkt[1][1])
        self._pid = 0

    def _send(self, b0, body):
        self.sock.sendall(bytes([b0]) + _enc_len(len(body)) + body)

    def _recv_exact(self, n):
        buf = b""
        while len(buf) < n:
            chunk = self.sock.recv(n - len(buf))
            if not chunk:
                raise MqttError("connection closed")
            buf += chunk
        return buf

    def _read_packet(self, timeout):
        """Returns (first byte, body) or None when nothing arrived in time."""
        self.sock.settimeout(timeout)
        try:
            first = self.sock.recv(1)
        except socket.timeout:
            return None
        if not first:
            raise MqttError("connection closed")
        self.sock.settimeout(5)
        mul, rl = 1, 0
        while True:
            d = self._recv_exact(1)[0]
            rl += (d & 0x7F) * mul
            mul *= 128
            if not d & 0x80:
                break
        return first[0], self._recv_exact(rl)

    def subscribe(self, topic):
        self._pid += 1
        self._send(0x82, struct.pack(">H", self._pid) + _s(topic) + b"\x00")

    def publish(self, topic, payload, retain=False):
        if isinstance(payload, str):
            payload = payload.encode()
        self._send(0x30 | (1 if retain else 0), _s(topic) + payload)

    def wait_message(self, timeout=1.0):
        """Returns (topic, payload text) of the next PUBLISH, or None on timeout."""
        end = time.monotonic() + timeout
        while True:
            left = end - time.monotonic()
            if left <= 0:
                return None
            pkt = self._read_packet(left)
            if pkt is None:
                return None
            b0, body = pkt
            if b0 >> 4 == 3:
                tl = struct.unpack(">H", body[:2])[0]
                topic = body[2:2 + tl].decode()
                pos = 2 + tl + (2 if (b0 >> 1) & 3 else 0)
                return topic, body[pos:].decode(errors="replace")

    def close(self):
        try:
            self._send(0xE0, b"")
        except OSError:
            pass
        self.sock.close()

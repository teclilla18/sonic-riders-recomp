"""Experimental PROTO 8 input coordinator for test_online_room --coordinator.

Loopback only. Each socket belongs to one human seat. The server decides one
immutable vector per tick, regardless of which simulations have caught up.
Retain history for the duration of this finite test so even a stalled reader
can fetch the exact original decisions. No matchmaking or live relay traffic.
"""
import random
import re
import select
import socket
import struct
import threading
import time

NEUTRAL = bytes.fromhex("0000808080800000")
DELAY = 8


class Coordinator:
    def __init__(self, stack, port, players):
        self.players = players
        self.slots = 4 if players <= 4 else 8
        self.sockets = {}
        for seat in range(players):
            sock = stack.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
            sock.bind(("127.0.0.1", port + seat))
            self.sockets[sock] = seat
        self.clients = {}
        self.hello = {}
        self.ack = [DELAY] * players
        self.played = [0] * players
        self.pending = [{} for _ in range(players)]
        self.history = [bytearray(NEUTRAL * (DELAY + 1)) for _ in range(players)]
        self.votes = [0] * players
        self.vote_end = self.result = 0
        self.frame = DELAY
        self.start = None
        # Frames 2902-3024 are the loading transition on the default 3P route.
        # Allow the last seat to recover before measuring P1 separately.
        last = players - 1
        self.cuts = {1040: (last, 39), 1320: (0, 39), 2904: (last, 51),
                     2970: (0, 51), 4730: (last, 96), 5030: (0, 96),
                     5400: (last, 480), 6000: (0, 480),
                     21500: (0, 96), 24600: (0, 96)}
        self.end = 0
        self.samples = []
        self.stop = threading.Event()
        self.error = None
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()
        stack.callback(self.close)

    def close(self):
        self.stop.set()
        self.thread.join()
        if self.error:
            raise self.error

    def drop(self, seat):
        if self.frame >= self.end or seat != self.victim:
            return False
        self.sequence += 1
        return self.length < 480 or self.sequence % 3 != 0

    def receive(self, sock):
        seat = self.sockets[sock]
        try:
            packet, addr = sock.recvfrom(1500)
        except ConnectionResetError:
            return
        if addr[0] != "127.0.0.1" or packet[:2] != b"SR" or len(packet) < 4:
            return
        if packet[2:4] == b"\x01\x08" and len(packet) == 76 and packet[72:] == struct.pack("<I", 37):
            if self.clients.setdefault(sock, addr) != addr:
                return
            self.hello[sock] = packet
            if len(self.hello) == self.players:
                for peer, index in self.sockets.items():
                    welcome = struct.pack("<2s6BfI", b"SR", 2, index, DELAY, self.players, 0, 0, 1., 37)
                    peer.sendto(welcome + self.hello[peer][8:72], self.clients[peer])
            return
        if self.clients.get(sock) != addr or packet[3] != seat or self.drop(seat):
            return
        if packet[2] == 8 and len(packet) == 5 and 1 <= packet[4] <= 16 and not self.result:
            self.votes[seat] = packet[4]
            self.vote_end = self.vote_end or self.frame + 900
            if all(self.votes):
                self.vote_end = min(self.vote_end, self.frame + 60)
            return
        header = 8 + self.slots * 4
        pos = header + 6
        if packet[2] != 4 or len(packet) < pos or packet[4] != 1 or packet[header] != seat:
            return
        first, count = struct.unpack_from("<IB", packet, header + 1)
        if len(packet) != pos + 8 * (count + packet[5]):
            return
        received = min(struct.unpack_from("<" + "I" * self.players, packet, 8))
        self.ack[seat] = max(self.ack[seat], min(self.frame, received))
        for j in range(count):
            if self.frame < first + j <= self.frame + 120:
                self.pending[seat].setdefault(first + j, packet[pos:pos + 8])
            pos += 8
        if packet[5]:
            # The newest checksum describes the simulation, not the receive cursor.
            latest = struct.unpack_from("<I", packet, len(packet) - 8)[0]
            self.played[seat] = max(self.played[seat], latest)
        if self.start is None and len(self.hello) == self.players:
            self.start = time.monotonic()

    def tick(self):
        self.frame += 1
        if self.frame == self.end:
            progress = [a - b for a, b in zip(self.played, self.before)]
            received = [a - b for a, b in zip(self.ack, self.old)]
            first = self.frame - self.length
            self.samples.append((first, self.length, self.victim, progress))
            print(f"Cut P{self.victim + 1} at {first} for {self.length} ticks, "
                  f"received {received}, simulated {progress}", flush=True)
        if self.frame in self.cuts:
            self.victim, self.length = self.cuts[self.frame]
            self.end = self.frame + self.length
            self.old, self.before = self.ack.copy(), self.played.copy()
            self.sequence = 0
        if self.vote_end and self.frame >= self.vote_end and not self.result:
            self.result = random.choice([v for v in self.votes if v])
            print("Tickets", self.votes, "selected", self.result, flush=True)
        for seat, pending in enumerate(self.pending):
            self.history[seat].extend(pending.pop(self.frame, NEUTRAL))
        for sock, seat in self.sockets.items():
            if self.drop(seat):
                continue
            first = self.ack[seat] + 1
            count = min(16, self.frame - first + 1)
            packet = bytearray(struct.pack("<2s6B", b"SR", 4, 0, self.players, 0, 0, 0))
            packet += struct.pack("<I", self.frame) * self.players + bytes((self.slots - self.players) * 4)
            for i, history in enumerate(self.history):
                packet += struct.pack("<BIB", i, first, count) + history[first * 8:(first + count) * 8]
            sock.sendto(packet, self.clients[sock])
            if self.vote_end and self.frame % 10 == 0 and self.frame < self.vote_end + 240:
                left = max(0, (self.vote_end - self.frame + 59) // 60)
                msg = [83, 82, 9, 0, left, self.result, self.players, 0] + self.votes
                sock.sendto(bytes(msg + [0] * (8 - self.players)), self.clients[sock])

    def run(self):
        try:
            while not self.stop.is_set():
                for sock in select.select(list(self.sockets), [], [], .002)[0]:
                    self.receive(sock)
                if self.start is not None and time.monotonic() - self.start >= (self.frame - DELAY + 1) / 60:
                    self.tick()
        except Exception as error:
            self.error = error

    def verify(self, recording, logs, frames):
        reports = [path.read_bytes() for path in logs]
        for report in reports:
            racing = re.findall(rb"\[timing\] frame (\d+) .*race phase E\b", report)
            assert racing and int(racing[0]) < 4300, "Race not reached before scripted inputs"
            if self.players == 3:
                loading = re.findall(rb"\[menu\] frame (\d+) .*screen FF ", report)
                assert any(2700 < int(f) <= 2904 for f in loading), "Loading not reached before cut"
                assert int(racing[0]) >= 3021, "P1 cut extends past loading"
        expected = {f for f, (_, length) in self.cuts.items() if f + length <= frames}
        assert expected <= {sample[0] for sample in self.samples}, "Missing cut"
        width = 8 + 8 * self.players
        failures = []
        for seat in range(self.players):
            # Pad bytes 1, 2 and 3 contain A, X and Y. Count actual samples
            # after the game's input filtering, independent of packet ACKs.
            offset = 64 + 8 + seat * 8
            begin = offset + 4300 * width
            end = offset + 4900 * width
            steering = sum(x != 128 for x in recording[begin+2:end+2:width])
            buttons = sum(x & 1 for x in recording[begin+1:end+1:width])
            print(f"P{seat+1} steering {steering}/80, A {buttons}/40")
            if not steering or not buttons:
                failures.append(("controls missing", seat + 1))
        for first, length, victim, progress in self.samples:
            if first + length > frames:
                continue
            for seat, advanced in enumerate(progress):
                if seat != victim and advanced < length - 4:
                    failures.append((first, seat + 1, "simulated", advanced))
            if 4730 <= first <= 6000:
                start = 64 + (first - 1) * width + 11
                throttle = [recording[start + 8*i:start + length*width:width].count(228)
                            for i in range(self.players)]
                print(f"Frame {first}, throttle samples out of {length}", throttle)
                for seat, count in enumerate(throttle):
                    if seat != victim and count != length:
                        failures.append((first, seat + 1, "throttle", count))
        assert not failures, failures

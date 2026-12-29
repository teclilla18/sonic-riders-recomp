#!/usr/bin/env python3
"""A UDP proxy that adds network trouble between game copies and a server (for online tests).

    py -3 tools/netem_proxy.py --listen 127.0.0.1:17792 --target 127.0.0.1:17790 --delay-ms 250 --jitter-ms 20 --loss 0.02

Every client that sends to --listen gets its own socket towards --target, so the server sees each client as a
different address (as on the internet). Both directions get the same trouble: a one-way delay of --delay-ms plus
a random 0..--jitter-ms, a --loss chance of dropping a packet, a --dup chance of sending it twice, and packets
may be reordered by the jitter (as real networks do). --seed makes a run repeatable. Standard library only.

Used by tools/test_online_room.py --netem-delay-ms ... (architecture-roadmap.md F4). It only forwards bytes: it
never reads or keeps what is inside the packets.
"""
import argparse
import heapq
import random
import select
import socket
import threading
import time


def parse_addr(s):
    host, port = s.rsplit(":", 1)
    return host, int(port)


class Proxy:
    def __init__(self, listen, target, delay_ms=0.0, jitter_ms=0.0, loss=0.0, dup=0.0, seed=None):
        self.target = target
        self.delay = delay_ms / 1000.0
        self.jitter = jitter_ms / 1000.0
        self.loss, self.dup = loss, dup
        self.rng = random.Random(seed)
        self.front = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.front.bind(listen)
        self.front.setblocking(False)
        self.clients = {}   # client address -> upstream socket
        self.owner = {}     # upstream socket -> client address
        self.queue = []     # (send time, sequence, socket, data, address)
        self.seq = 0
        self.lock = threading.Lock()
        self.stats = {"in": 0, "dropped": 0, "duplicated": 0, "out": 0}
        self.running = True
        self.dark = None    # (every, long, from): the line is dead for `long` s every `every` s, from `from` s on
        self.born = time.monotonic()

    def schedule(self, sock, data, addr):
        self.stats["in"] += 1
        t = time.monotonic() - self.born
        if self.rng.random() < self.loss or (self.dark and t >= self.dark[2] and t % self.dark[0] < self.dark[1]):
            self.stats["dropped"] += 1
            return
        copies = 2 if self.rng.random() < self.dup else 1
        if copies == 2:
            self.stats["duplicated"] += 1
        now = time.monotonic()
        with self.lock:
            for _ in range(copies):
                at = now + self.delay + self.rng.random() * self.jitter
                self.seq += 1
                heapq.heappush(self.queue, (at, self.seq, sock, data, addr))

    def upstream_for(self, client):
        s = self.clients.get(client)
        if s is None:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.bind(("127.0.0.1", 0))
            s.setblocking(False)
            self.clients[client] = s
            self.owner[s] = client
        return s

    def sender(self):
        while self.running:
            now = time.monotonic()
            due = []
            with self.lock:
                while self.queue and self.queue[0][0] <= now:
                    due.append(heapq.heappop(self.queue))
                wait = self.queue[0][0] - now if self.queue else 0.005
            for _, _, sock, data, addr in due:
                try:
                    sock.sendto(data, addr)
                    self.stats["out"] += 1
                except OSError:
                    pass
            time.sleep(max(0.0005, min(wait, 0.005)))

    def run(self, seconds=None):
        threading.Thread(target=self.sender, daemon=True).start()
        end = time.monotonic() + seconds if seconds else None
        while self.running and (end is None or time.monotonic() < end):
            socks = [self.front] + list(self.owner)
            ready, _, _ = select.select(socks, [], [], 0.05)
            for s in ready:
                while True:
                    try:
                        data, addr = s.recvfrom(65535)
                    except (BlockingIOError, ConnectionResetError, OSError):
                        break
                    if s is self.front:
                        self.schedule(self.upstream_for(addr), data, self.target)
                    else:
                        self.schedule(self.front, data, self.owner[s])

    def stop(self):
        self.running = False


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--listen", required=True, type=parse_addr)
    ap.add_argument("--target", required=True, type=parse_addr)
    ap.add_argument("--delay-ms", type=float, default=0.0, help="one-way delay added in each direction")
    ap.add_argument("--jitter-ms", type=float, default=0.0)
    ap.add_argument("--loss", type=float, default=0.0, help="chance 0..1 of dropping a packet")
    ap.add_argument("--dup", type=float, default=0.0, help="chance 0..1 of duplicating a packet")
    ap.add_argument("--seed", type=int, default=None)
    ap.add_argument("--seconds", type=float, default=None, help="stop after this long (default: run until killed)")
    a = ap.parse_args()
    p = Proxy(a.listen, a.target, a.delay_ms, a.jitter_ms, a.loss, a.dup, a.seed)
    try:
        p.run(a.seconds)
    except KeyboardInterrupt:
        pass
    p.stop()
    print("netem_proxy: %(in)d in, %(out)d out, %(dropped)d dropped, %(duplicated)d duplicated" % p.stats, flush=True)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Drives the example server through out-of-order RTSP sessions.

Usage: test-server-sessions.py <path to the server binary>

Every case gets a fresh server, which must answer with the expected status
codes, close the sockets it opened, still serve a new client, and exit cleanly
on SIGINT (the example is built with AddressSanitizer, so a memory error or a
leak makes its exit code non-zero).
"""

import os
import re
import resource
import signal
import socket
import subprocess
import sys
import tempfile
import time

PORT = 554
TCP = "Transport: RTP/AVP/TCP;unicast;interleaved=0-1\r\n"
UDP = "Transport: RTP/AVP;unicast;client_port=40000-40001\r\n"


def setup(path="/audio", session=12345, transport=TCP):
    return ("SETUP", path, session, transport)


def play(session=12345):
    return ("PLAY", "/", session, "")


def teardown(session=12345):
    return ("TEARDOWN", "/", session, "")


def options():
    return ("OPTIONS", "/", 12345, "")


def frame(payload_len, sent=None):
    """Raw bytes of an interleaved frame on channel 0, cut to `sent` bytes of
    payload if given. A case step that is `bytes` is sent as is, and the next
    step waits until the server has read it."""
    payload = bytes(payload_len if sent is None else sent)
    return b"$\x00" + payload_len.to_bytes(2, "big") + payload


# A case step that expects no reply and no close on the connection for a
# while; it records "silent", "replied" or "closed".
SILENCE = "silence"


def pipeline(*requests):
    """A case step that sends several requests at once, before any reply."""
    return list(requests)


# (name, requests, expected status codes)
CASES = [
    ("regular session", [setup(), setup("/video"), play(), teardown()], [200] * 4),
    ("disconnect while playing", [setup(), play()], [200] * 2),
    ("TEARDOWN before PLAY", [setup(), teardown()], [200] * 2),
    ("TEARDOWN twice", [setup(), play(), teardown(), teardown()], [200] * 3 + [454]),
    ("TEARDOWN of session 0 without SETUP", [teardown(0)], [454]),
    ("PLAY of session 0 without SETUP", [play(0)], [454]),
    ("PLAY of session 0 next to a SETUP stream", [setup(), play(0)], [200, 454]),
    ("PLAY twice", [setup(), play(), play()], [200] * 3),
    ("PLAY after TEARDOWN", [setup(), play(), teardown(), play()], [200] * 3 + [454]),
    (
        "session restarted after TEARDOWN",
        [setup(), play(), teardown(), setup(), play()],
        [200] * 5,
    ),
    ("SETUP and PLAY twice", [setup(), play(), setup(), play()], [200] * 4),
    ("SETUP while playing", [setup(), play(), setup()], [200] * 3),
    # A frame that ends exactly at the end of the receive buffer used to leave
    # the dispatcher slicing an empty buffer (GHSA-w29m-gr5p-fpgm).
    ("empty interleaved frame, then OPTIONS", [frame(0), options()], [200]),
    ("1-byte interleaved frame, then OPTIONS", [frame(1), options()], [200]),
    ("32-byte interleaved frame, then OPTIONS", [frame(32), options()], [200]),
    ("incomplete interleaved frame", [frame(32, sent=12), SILENCE], ["silent"]),
    ("pipelined requests", [pipeline(*[options()] * 50), options()], [200] * 51),
    (
        "pipelined session",
        [pipeline(setup(), play(), options(), teardown(), play())],
        [200] * 4 + [454],
    ),
    ("SETUP repeated over UDP", [setup(transport=UDP)] * 20, [200] * 20),
    (
        "SETUP over UDP with a malformed session",
        [setup(session="x", transport=UDP)] * 20,
        [400] * 20,
    ),
    (
        "malformed session IDs",
        [setup()]
        + [play(s) for s in ("12345abc", "-1", "+12345", "0x1", "", ";timeout=60")]
        + [play(1 << 64), teardown("12345abc"), play((1 << 64) - 1)],
        [200] + [400] * 8 + [454],
    ),
    (
        "session ID with a parameter",
        [setup(session="12345;timeout=60"), play("12345 ; timeout=60"), teardown()],
        [200] * 3,
    ),
]


def connect():
    conn = socket.create_connection(("127.0.0.1", PORT), timeout=3)
    return conn


def encode(cseq, method, path, session, transport):
    return (
        f"{method} rtsp://127.0.0.1{path} RTSP/1.0\r\n"
        f"CSeq: {cseq}\r\n{transport}Session: {session}\r\n\r\n"
    ).encode()


def request(conn, cseq, *req):
    return send_requests(conn, cseq, [req])[0]


def send_requests(conn, first_cseq, requests):
    """Sends `requests` at once and returns the status code of each reply, or
    None for those that did not arrive."""
    cseqs = range(first_cseq, first_cseq + len(requests))
    conn.sendall(b"".join(encode(c, *r) for c, r in zip(cseqs, requests)))
    codes = {}
    # The response may be surrounded by interleaved RTP.
    pattern = re.compile(
        rb"RTSP/1\.0 (\d+) [^\r\n]*\r\n(?:[^\r\n]+\r\n)*?CSeq: (\d+)\r\n"
    )
    data = b""
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline and len(codes) < len(requests):
        try:
            chunk = conn.recv(65536)
        except socket.timeout:
            break
        if not chunk:
            break
        data += chunk
        codes = {int(m[2]): int(m[1]) for m in pattern.finditer(data)}
    return [codes.get(cseq) for cseq in cseqs]


def wait_read(conn):
    """Waits until the server has read everything sent on `conn`: its socket's
    receive queue in /proc/net/tcp is empty. libevent runs the read callback
    before it reads again, so the bytes sent so far get dispatched on their own.
    Without procfs, fall back to a pause."""
    local = "%04X" % PORT
    peer = "%04X" % conn.getsockname()[1]
    deadline = time.monotonic() + 3
    while time.monotonic() < deadline:
        try:
            with open("/proc/net/tcp") as f:
                rows = [line.split() for line in f.readlines()[1:]]
        except OSError:
            time.sleep(0.2)
            return
        for row in rows:
            if row[1].endswith(":" + local) and row[2].endswith(":" + peer):
                if int(row[4].split(":")[1], 16) == 0:
                    return
                break
        time.sleep(0.01)
    raise TimeoutError("the server did not read the bytes")


def silence(conn, seconds=0.5):
    conn.settimeout(seconds)
    try:
        return "replied" if conn.recv(65536) else "closed"
    except socket.timeout:
        return "silent"
    finally:
        conn.settimeout(3)


def converse(requests):
    codes = []
    conn = connect()
    try:
        cseq = 1
        for req in requests:
            if isinstance(req, bytes):
                conn.sendall(req)
                wait_read(conn)
                continue
            if req == SILENCE:
                codes.append(silence(conn))
                continue
            batch = req if isinstance(req, list) else [req]
            codes += send_requests(conn, cseq, batch)
            cseq += len(batch)
            if None in codes:
                break
        time.sleep(0.2)  # Let the media timers fire.
    except OSError as e:
        codes.append(repr(e))
    finally:
        conn.close()
    time.sleep(0.3)  # Let them fire after the disconnect, too.
    return codes


def run_case(server, requests, expected):
    proc = subprocess.Popen(
        [server], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True
    )
    problems = []
    try:
        for attempt in range(50):
            try:
                connect().close()
                break
            except OSError:
                if proc.poll() is not None or attempt == 49:
                    raise
                time.sleep(0.1)
        time.sleep(0.2)

        def count_fds():
            try:
                return len(os.listdir(f"/proc/{proc.pid}/fd"))
            except FileNotFoundError:
                return 0  # No procfs; skip the check.

        fds = count_fds()
        codes = converse(requests)
        if codes != expected:
            problems.append(f"expected {expected}, got {codes}")
        if proc.poll() is None:
            leaked = count_fds() - fds
            if leaked > 0:
                problems.append(f"{leaked} file descriptors leaked")
            if converse([setup(), play(), teardown()]) != [200] * 3:
                problems.append("the next client was not served")
    except OSError as e:
        problems.append(repr(e))
    finally:
        if proc.poll() is None:
            proc.send_signal(signal.SIGINT)
        try:
            _, err = proc.communicate(timeout=20)
        except subprocess.TimeoutExpired:
            proc.kill()
            _, err = proc.communicate()
            problems.append("the server did not exit on SIGINT")
    if proc.returncode != 0:
        problems.append(f"the server exited with {proc.returncode}\n{err}")
    return problems


def run_out_of_fds(server):
    """Opens more connections than the server has file descriptors for. It must
    keep serving the clients it has, accept new ones once descriptors are free,
    and not flood its log in the meantime (GHSA-6ph5-wmhf-xfmg)."""
    limit = 32
    problems = []
    # Read the log through a handle of its own: one shared with the server would
    # share its position, too.
    with tempfile.NamedTemporaryFile("w") as log, open(log.name) as log_reader:
        proc = subprocess.Popen(
            [server],
            stdout=subprocess.DEVNULL,
            stderr=log,
            preexec_fn=lambda: resource.setrlimit(
                resource.RLIMIT_NOFILE, (limit, limit)
            ),
        )
        conns = []
        try:
            for attempt in range(50):
                try:
                    conns.append(connect())
                    break
                except OSError:
                    if proc.poll() is not None or attempt == 49:
                        raise
                    time.sleep(0.1)
            conns += [connect() for _ in range(2 * limit)]
            time.sleep(1)
            if request(conns[0], 1, *options()) != 200:
                problems.append("a connected client was not served")
            lines = len(log_reader.read(1_000_000).splitlines())
            if not 1 <= lines <= 10:
                problems.append(f"{lines} lines logged")
            for conn in conns:
                conn.close()
            conn = connect()
            if request(conn, 1, *options()) != 200:
                problems.append("a new client was not served")
            conn.close()
            time.sleep(0.3)
        except OSError as e:
            problems.append(repr(e))
        finally:
            for conn in conns:
                conn.close()
            if proc.poll() is None:
                proc.send_signal(signal.SIGINT)
            try:
                proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
                problems.append("the server did not exit on SIGINT")
        if proc.returncode != 0:
            log_reader.seek(0)
            problems.append(
                f"the server exited with {proc.returncode}\n{log_reader.read(4000)}"
            )
    return problems


def main():
    failed = 0
    cases = [
        (name, lambda server, r=requests, e=expected: run_case(server, r, e))
        for name, requests, expected in CASES
    ]
    cases.append(("out of file descriptors", run_out_of_fds))
    for name, run in cases:
        problems = run(sys.argv[1])
        print(f"{'FAIL' if problems else 'ok'}: {name}", flush=True)
        for problem in problems:
            print(f"    {problem}", flush=True)
        failed += bool(problems)
    print(f"{len(cases) - failed}/{len(cases)} session cases passed.")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

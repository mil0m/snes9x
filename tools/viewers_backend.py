#!/usr/bin/env python3
"""A small backend for the Viewers page (#54): play the viewers yourself, without a stream.

    tools/viewers_backend.py [--port 9000] [--say "Ann: !1"]...

In the app: Corruption Workshop > Viewers, "Listen to another backend", ws://127.0.0.1:9000.
Then type here what a viewer says, a line each:

    !1                  someone presses button 1
    Ann: !chaos 80      Ann sets Chaos
    mod Bo: !normal     Bo is a moderator (also: subscriber, streamer)
    paid Cy: !2         Cy paid: no vote and no wait

--say sends a line as soon as the app connects (as often as you like). Python only, nothing to
install. The messages are described in docs/corruption/2026-12-28-viewers-plan.md; copy this to
start a backend of your own. It listens on this computer only.
"""
import argparse, base64, hashlib, json, re, socket, struct, sys, threading

ROLES = {"mod": "moderator", "moderator": "moderator", "subscriber": "subscriber", "streamer": "streamer"}


def message(line, number):
    """'mod Bo: !normal' as the app wants it."""
    who, colon, say = line.partition(":")
    if not colon:
        who, say = "Someone", line
    words = who.split()
    direct = bool(words) and words[0] == "paid"
    words = words[direct:]
    role = ROLES.get(words[0]) if len(words) > 1 else None
    name = " ".join(words[1:] if role else words) or "Someone"
    return {"id": str(number), "viewer": {"id": name.lower(), "name": name, "role": role or "viewer"},
            "say": say.strip(), "direct": direct}


def exactly(conn, n):
    data = b""
    while len(data) < n:
        got = conn.recv(n - len(data))
        if not got:
            raise ConnectionError
        data += got
    return data


def frame(opcode, data):
    size = len(data)
    head = bytes([0x80 | opcode])
    head += bytes([size]) if size < 126 else bytes([126]) + struct.pack(">H", size) if size < 65536 else bytes([127]) + struct.pack(">Q", size)
    return head + data


def read_frame(conn):
    a, b = exactly(conn, 2)
    size = b & 127
    if size == 126:
        size = struct.unpack(">H", exactly(conn, 2))[0]
    elif size == 127:
        size = struct.unpack(">Q", exactly(conn, 8))[0]
    if size > 1 << 20:
        raise ConnectionError
    mask = exactly(conn, 4) if b & 128 else bytes(4)
    return a & 15, bytes(c ^ mask[i % 4] for i, c in enumerate(exactly(conn, size)))


def shake_hands(conn):
    request = b""
    while b"\r\n\r\n" not in request and len(request) < 8192:
        got = conn.recv(1024)
        if not got:
            raise ConnectionError
        request += got
    key = re.search(rb"(?im)^sec-websocket-key:\s*(\S+)", request)
    if not key:
        raise ConnectionError
    accept = base64.b64encode(hashlib.sha1(key[1] + b"258EAFA5-E914-47DA-95CA-C5AB0DC85B11").digest())
    conn.sendall(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                 b"Sec-WebSocket-Accept: " + accept + b"\r\n\r\n")


def show(text):
    got = json.loads(text)
    if "status" in got:
        s = got["status"]
        buttons = ", ".join(f"{b['key']} {b['label']}" for b in s["buttons"]) or "none"
        print(f"  [{'running' if s['running'] else 'not running'}] {s['game']}  buttons: {buttons}  Chaos {round(s['chaos'] * 100)}%")
        for o in s.get("vote", {}).get("options", []):
            print(f"    {o['say']}  {o['text']}: {o['votes']}")
    elif "result" in got:
        print(f"  #{got['id']}: {got['result']}" + (f", {got['why']}" if "why" in got else ""))
    sys.stdout.flush()


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--port", type=int, default=9000)
    p.add_argument("--say", action="append", default=[])
    args = p.parse_args()
    state = {"conn": None, "number": 0}

    def say(line):
        if not line.strip():
            return
        if not state["conn"]:
            print("  the app isn't connected")
            return
        state["number"] += 1
        state["conn"].sendall(frame(1, json.dumps(message(line, state["number"])).encode()))

    def typed():
        for line in sys.stdin:
            try:
                say(line)
            except OSError:
                pass

    threading.Thread(target=typed, daemon=True).start()
    with socket.create_server(("127.0.0.1", args.port)) as server:
        print(f"Waiting for the app at ws://127.0.0.1:{server.getsockname()[1]}", flush=True)
        while True:
            conn, _ = server.accept()
            try:
                with conn:
                    shake_hands(conn)
                    state["conn"] = conn
                    print("The app is connected.", flush=True)
                    for line in args.say:
                        say(line)
                    while True:
                        opcode, data = read_frame(conn)
                        if opcode == 1:
                            show(data.decode("utf-8", "replace"))
                        elif opcode == 8:
                            break
                        elif opcode == 9:
                            conn.sendall(frame(10, data))
            except (ConnectionError, OSError, ValueError):
                pass
            state["conn"] = None
            print("The app is gone.", flush=True)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass

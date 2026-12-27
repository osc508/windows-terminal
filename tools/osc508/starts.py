#!/usr/bin/env python3
"""The ways a program can start, to hear if its drawn screen is read. Run it with console.py on Windows.

1 asks if there's support, draws while it waits for the answer, and then describes what it drew.
2 draws and describes it in one write. 3 asks, draws, and never describes anything. 4 only draws.
"""
import base64
import json
import os
import re
import select
import sys
import termios
import time
import tty

fd = sys.stdin.fileno()
saved = termios.tcgetattr(fd)
tty.setraw(fd)
keys = []


def out(text):
    os.write(1, text.encode())


def read(timeout):
    if not select.select([fd], [], [], timeout)[0]:
        return b""
    data = os.read(fd, 4096)
    keys.extend(re.sub(rb"\x1b\[[?\d;$]*[a-zA-Z]", b"", data).decode())
    return data


def wait_for(pattern, seconds=2):
    end, seen = time.monotonic() + seconds, b""
    while time.monotonic() < end and not re.search(pattern, seen):
        seen += read(end - time.monotonic())


def drawn(name):
    return f"\x1b[H\x1b[2JDrawn {name}\r\nDrawn {name}, the second line\r\n"


def tree(name):
    nodes = [{"id": 1, "role": "group", "label": f"Described {name}", "children": [2]},
             {"id": 2, "role": "button", "label": f"Button {name}", "actions": ["click"], "bounds": [0, 0, 20, 1]}]
    update = {"seq": 1, "full": True, "root": 1, "name": name, "focus": 2, "nodes": nodes}
    payload = base64.b64encode(json.dumps(update).encode()).decode().rstrip("=")
    return f"\x1b]508;t=update:f=1;{payload}\x1b\\"


out("Ready\r\n")
try:
    while True:
        while not keys:
            read(None)
        key = keys.pop(0)
        if key == "q":
            break
        out("\x1b[?2508l")
        time.sleep(0.5)  # after the last tree has gone
        if key == "1":
            out("\x1b[?2508$p")
            out(drawn("one"))
            wait_for(rb"\?2508;\d\$y")
            time.sleep(0.05)
            out("\x1b[?2508h")
            wait_for(rb"\x1b\[\?508;2(;\d+)*y")
            out(tree("one"))
        elif key == "2":
            out("\x1b[?2508h")
            time.sleep(1.2)  # past the wait for a first tree
            out(drawn("two") + tree("two"))
        elif key == "3":
            out("\x1b[?2508$p")
            out(drawn("three"))
        elif key == "4":
            out(drawn("four"))
finally:
    out("\x1b[?2508l")
    termios.tcsetattr(fd, termios.TCSADRAIN, saved)

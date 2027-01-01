#!/usr/bin/env python3
"""Spin buttons and a slider, for check_spin_button.py. Run it with console.py.

U and D change the number of the first five by a step. Hours can only be asked for a step, and Minutes for any number."""
import base64
import json
import os
import re
import select
import sys
import termios
import tty

fd = sys.stdin.fileno()
saved = termios.tcgetattr(fd)
tty.setraw(fd)
key, seq = "", 0
hours = {"id": 2, "role": "spinbutton", "label": "Hours", "num": 7, "min": 0, "max": 23, "actions": ["increment", "decrement"]}
minutes = {"id": 3, "role": "spinbutton", "label": "Minutes", "num": 30, "min": 0, "max": 59, "step": 5, "actions": ["set_value"]}
speed = {"id": 4, "role": "spinbutton", "label": "Speed", "num": 0.2, "step": 0.1}
day = {"id": 5, "role": "spinbutton", "label": "Day", "num": 1, "value": "Monday"}
volume = {"id": 6, "role": "slider", "label": "Volume", "num": 50, "min": 0, "max": 100, "step": 5, "actions": ["increment", "decrement"]}
# Two that go another way than is usual for their role, and one that says nothing about it.
treble = {"id": 7, "role": "slider", "label": "Treble", "num": 5, "min": 0, "max": 10, "orientation": "vertical"}
views = {"id": 8, "role": "tablist", "label": "Views", "orientation": "vertical"}
files = {"id": 9, "role": "tablist", "label": "Files"}
nodes = [hours, minutes, speed, day, volume, treble, views, files]
days = ["Sunday", "Monday", "Tuesday", "Wednesday"]


def out(text):
    os.write(1, text.encode())


def send():
    global seq
    seq += 1
    day["value"] = days[day["num"] % len(days)]
    tree = {"full": True, "seq": seq, "root": 1, "focus": 2, "name": "Spin buttons",
            "nodes": [{"id": 1, "role": "group", "children": [n["id"] for n in nodes]}, *nodes]}
    payload = base64.b64encode(json.dumps(tree).encode()).decode().rstrip("=")
    out(f"\x1b]508;t=update:f=1{key};{payload}\x1b\\")


out("\x1b[?1049h\x1b[?2508h\x1b[?2509h\x1b[?2510h")
try:
    while True:
        select.select([fd], [], [])
        data = os.read(fd, 4096)
        for message in re.findall(rb"\x1b\[\?508;([\d;]*)y", data):
            numbers = message.decode().split(";")
            if numbers[0] == "1" and len(numbers) >= 9:  # the capabilities, which end with the session's key
                key = ":k=" + ".".join(numbers[6:9])
            elif numbers[0] == "2":  # the terminal asks for the whole tree
                send()
            elif numbers in (["4", "0", "2", "5"], ["4", "0", "2", "6"]):  # increment and decrement for Hours
                hours["num"] += 1 if numbers[3] == "5" else -1
                send()
        for payload in re.findall(rb"\x1b\]508;t=action:node=3:do=set_value;([\w+/=]*)\x1b\\", data):
            minutes["num"] = json.loads(base64.b64decode(payload + b"=" * (-len(payload) % 4)))["num"]
            send()
        keys = re.sub(rb"\x1b\][^\x1b]*\x1b\\|\x1b\[[?\d;$]*[a-zA-Z]", b"", data)
        if b"q" in keys:
            break
        if b"u" in keys or b"d" in keys:
            for node in (hours, minutes, speed, day, volume):  # the others stay as they are
                node["num"] += node.get("step", 1) * (1 if b"u" in keys else -1)
            send()
finally:
    out("\x1b[?2510l\x1b[?2509l\x1b[?2508l\x1b[?1049l")
    termios.tcsetattr(fd, termios.TCSADRAIN, saved)

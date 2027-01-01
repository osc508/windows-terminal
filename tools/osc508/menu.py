#!/usr/bin/env python3
"""A menu whose items say what they did in a status, for check_menu.py. Run it with console.py.

M opens the menu. Enter chooses something, which closes it, moves the focus back and changes the status twice.
S changes the status without moving the focus, and N moves the focus between two buttons along with it."""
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
key, seq, focus, status = "", 0, 2, ""


def out(text):
    os.write(1, text.encode())


def send():
    global seq
    seq += 1
    nodes = [{"id": 2, "role": "button", "label": "New"}, {"id": 3, "role": "button", "label": "Help"}, {"id": 6, "role": "status", "value": status}]
    if focus == 5:
        nodes += [{"id": 4, "role": "menu", "label": "New", "children": [5]}, {"id": 5, "role": "menuitem", "label": "Folder"}]
    top = [2, 3] + ([4] if focus == 5 else []) + [6]
    tree = {"full": True, "seq": seq, "root": 1, "focus": focus, "name": "Menu", "nodes": [{"id": 1, "role": "group", "children": top}, *nodes]}
    payload = base64.b64encode(json.dumps(tree).encode()).decode().rstrip("=")
    out(f"\x1b]508;t=update:f=1{key};{payload}\x1b\\")


out("\x1b[?1049h\x1b[?2508h")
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
        keys = re.sub(rb"\x1b\[[?\d;$]*[a-zA-Z]", b"", data)
        if b"q" in keys:
            break
        if b"m" in keys:
            focus = 5
            send()
        elif b"\r" in keys and focus == 5:
            focus, status = 2, "Creating"
            send()
            status = "Folder created"
            send()
        elif b"s" in keys:
            status = "Saved"
            send()
        elif b"n" in keys:
            focus, status = 5 - focus, "Moved"
            send()
finally:
    out("\x1b[?2508l\x1b[?1049l")
    termios.tcsetattr(fd, termios.TCSADRAIN, saved)

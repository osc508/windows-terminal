#!/usr/bin/env python3
"""A tiny OSC 508 program with one text field of each kind, and buttons, switches and radio buttons. Run it with console.py on Windows. q ends it."""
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
key = ""
tty.setraw(fd)
caret = {"anchor": 0, "focus": 0}
fields = [
    {"id": 2, "role": "textbox", "label": "Summary", "value": "", "selection": caret},
    {"id": 3, "role": "textbox", "label": "Description", "value": "", "placeholder": "Optional", "multiline": True, "selection": caret},
    {"id": 4, "role": "textbox", "label": "Log", "value": "a\nb", "multiline": True, "readonly": True, "selection": caret},
    {"id": 5, "role": "textbox", "label": "Notes", "value": "c\nd", "multiline": True, "disabled": True},
    {"id": 6, "role": "button", "label": "Commit", "multiline": True},
    {"id": 7, "role": "switch", "label": "Line numbers", "checked": True},
    {"id": 8, "role": "switch", "label": "Word wrap", "checked": False},
    {"id": 9, "role": "button", "label": "Bold", "pressed": True},
    {"id": 10, "role": "radiogroup", "label": "Theme", "children": [11, 12]},
]
radios = [
    {"id": 11, "role": "radio", "label": "Light", "checked": False, "actions": ["click"]},
    {"id": 12, "role": "radio", "label": "Dark", "checked": True, "actions": ["click"]},
]
tree = {"full": True, "seq": 1, "root": 1, "focus": 2, "name": "Text fields",
        "nodes": [{"id": 1, "role": "group", "children": [f["id"] for f in fields]}, *fields, *radios]}


def out(text):
    os.write(1, text.encode())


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
                payload = base64.b64encode(json.dumps(tree).encode()).decode().rstrip("=")
                out(f"\x1b]508;t=update:f=1{key};{payload}\x1b\\")
        if b"q" in re.sub(rb"\x1b\[[?\d;$]*[a-zA-Z]", b"", data):
            break
finally:
    out("\x1b[?2508l\x1b[?1049l")
    termios.tcsetattr(fd, termios.TCSADRAIN, saved)

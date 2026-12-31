#!/usr/bin/env python3
"""A tiny OSC 508 program with one text field of each kind, and buttons, switches, radio buttons, paragraphs and lists. Run it with console.py on Windows. i finds an error in the first field, t changes the text in a list item, and q ends it."""
import base64
import itertools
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
messages = itertools.count(1)  # a message in chunks needs a number that no other one has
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
    {"id": 13, "role": "paragraph", "children": [20, 21, 22]},
    {"id": 14, "role": "paragraph", "value": "Only text."},
    {"id": 15, "role": "paragraph", "label": "Both versions stay.", "children": [23]},
    {"id": 16, "role": "list", "label": "Notes", "children": [30]},
    {"id": 17, "role": "table", "label": "Pages", "children": [40]},
    {"id": 18, "role": "paragraph", "live": "polite", "children": [50]},
    {"id": 19, "role": "list", "label": "Changes", "children": [60, 65, 67, 71]},
]
radios = [
    {"id": 11, "role": "radio", "label": "Light", "checked": False, "actions": ["click"]},
    {"id": 12, "role": "radio", "label": "Dark", "checked": True, "actions": ["click"]},
]
inside = [
    {"id": 20, "role": "text", "label": "You can "},
    {"id": 21, "role": "link", "label": "work offline", "actions": ["click"]},
    {"id": 22, "role": "text", "label": " in between."},
    {"id": 23, "role": "link", "label": "both versions", "actions": ["click"]},
    {"id": 30, "role": "listitem", "label": "First note", "children": [31]},
    {"id": 31, "role": "paragraph", "children": [32, 33]},
    {"id": 32, "role": "text", "label": "See "},
    {"id": 33, "role": "link", "label": "the second", "actions": ["click"]},
    {"id": 40, "role": "row", "children": [41]},
    {"id": 41, "role": "cell", "label": "Help", "children": [42]},
    {"id": 42, "role": "paragraph", "children": [43, 44]},
    {"id": 43, "role": "text", "label": "Read "},
    {"id": 44, "role": "link", "label": "the help", "actions": ["click"]},
    {"id": 50, "role": "text", "label": "Synced"},
    {"id": 60, "role": "listitem", "pos": 1, "size": 4, "children": [61, 62]},
    {"id": 61, "role": "text", "label": "Sync is faster"},
    {"id": 62, "role": "list", "children": [63]},
    {"id": 63, "role": "listitem", "pos": 1, "size": 1, "children": [64]},
    {"id": 64, "role": "text", "label": "Only changed notes are sent"},
    {"id": 65, "role": "listitem", "pos": 2, "size": 4, "children": [66]},
    {"id": 66, "role": "text", "label": "Dark mode"},
    {"id": 67, "role": "listitem", "pos": 3, "size": 4, "children": [68]},
    {"id": 68, "role": "paragraph", "children": [69, 70]},
    {"id": 69, "role": "text", "label": "See "},
    {"id": 70, "role": "link", "label": "the guide", "actions": ["click"]},
    {"id": 71, "role": "listitem", "label": "Search", "pos": 4, "size": 4, "children": [72]},
    {"id": 72, "role": "text", "label": "It looks inside attachments"},
]
tree = {"full": True, "seq": 1, "root": 1, "focus": 2, "name": "Text fields",
        "nodes": [{"id": 1, "role": "group", "children": [f["id"] for f in fields]}, *fields, *radios, *inside]}


def out(text):
    os.write(1, text.encode())


def send():
    payload = base64.b64encode(json.dumps(tree).encode()).decode().rstrip("=")
    parts = [payload[i:i + 4000] for i in range(0, len(payload), 4000)]  # a sequence can't be longer than 4096 bytes
    message = next(messages)
    for n, part in enumerate(parts):
        chunk = f":i={message}:n={n}{':m=1' if n < len(parts) - 1 else ''}" if len(parts) > 1 else ""
        out(f"\x1b]508;t=update:f=1{key}{chunk};{part}\x1b\\")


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
        keys = re.sub(rb"\x1b\][^\x1b]*\x1b\\|\x1b\[[?\d;$]*[a-zA-Z]", b"", data)
        if b"q" in keys:
            break
        if b"i" in keys:
            fields[0].update(invalid=True, description="Enter a summary")
            tree["seq"] += 1
            send()
        if b"t" in keys:
            next(n for n in tree["nodes"] if n["id"] == 61)["label"] = "Sync is instant"
            tree["seq"] += 1
            send()
finally:
    out("\x1b[?2508l\x1b[?1049l")
    termios.tcsetattr(fd, termios.TCSADRAIN, saved)

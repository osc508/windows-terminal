#!/usr/bin/env python3
"""A tiny OSC 508 program whose nodes are described by other nodes. Run it with console.py on Windows.

It starts on a "Clear history" button, and Tab goes between that and a text field with a hint. Enter
opens an alertdialog, and Escape closes it. c changes the hint or the dialog's message, sending only the
text node. d switches between `described_by`, the default, and `description`.
"""
import base64
import json
import os
import re
import select
import sys
import termios
import tty

HINTS = ["For example, a gate code.", "At most 40 letters."]
MESSAGES = ["You can't undo this.", "This also clears your other computers."]
fd = sys.stdin.fileno()
saved = termios.tcgetattr(fd)
tty.setraw(fd)
state = {"open": False, "focus": 2, "text": 0, "copied": False, "seq": 0}


def out(text):
    os.write(1, text.encode())


def words():
    return (MESSAGES if state["open"] else HINTS)[state["text"]]


def described(id):
    return {"description": words()} if state["copied"] else {"described_by": [id]}


def nodes():
    if state["open"]:
        return [
            {"id": 1, "role": "group", "children": [10]},
            {"id": 10, "role": "alertdialog", "label": "Clear history?", "children": [11, 12, 13],
             "bounds": [0, 0, 40, 4], **described(11)},
            {"id": 11, "role": "text", "value": words(), "bounds": [0, 1, 40, 1]},
            {"id": 12, "role": "button", "label": "Cancel", "actions": ["click"], "bounds": [0, 2, 10, 1]},
            {"id": 13, "role": "button", "label": "Clear", "actions": ["click"], "bounds": [12, 2, 10, 1]},
        ]
    return [
        {"id": 1, "role": "group", "children": [2, 3, 4]},
        {"id": 2, "role": "button", "label": "Clear history", "actions": ["click"], "bounds": [0, 0, 20, 1]},
        {"id": 3, "role": "textbox", "label": "Instructions", "value": "", "sel": {"anchor": 0, "focus": 0},
         "bounds": [0, 1, 40, 1], **described(4)},
        {"id": 4, "role": "text", "value": words(), "bounds": [0, 2, 40, 1]},
    ]


def send(full=False, only=None):
    out("\x1b[H\x1b[2J" + "\r\n".join(n.get("label") or n.get("value") or "" for n in nodes()))
    state["seq"] = 1 if full else state["seq"] + 1
    update = {"seq": state["seq"], "focus": state["focus"], "nodes": [n for n in nodes() if only is None or n["id"] in only]}
    if full:
        update.update(full=True, root=1, name="described")
    payload = base64.b64encode(json.dumps(update).encode()).decode().rstrip("=")
    out(f"\x1b]508;t=update{':f=1' if full else ''};{payload}\x1b\\")


out("\x1b[?1049h\x1b[?2508h")
try:
    while True:
        select.select([fd], [], [])
        data = os.read(fd, 4096)
        if re.search(rb"\x1b\[\?508;2(;\d+)*y", data):  # the terminal asks for the whole tree
            send(full=True)
        for key in re.sub(rb"\x1b\[[?\d;$]*[a-zA-Z]", b"", data).decode():
            if key == "q":
                raise SystemExit
            if key == "\t":
                state["focus"] = {2: 3, 3: 2, 12: 13, 13: 12}[state["focus"]]
                send()
            elif key == "\r" and not state["open"]:
                state.update(open=True, focus=12, text=0)
                send()
            elif key == "\x1b" and state["open"]:
                state.update(open=False, focus=2, text=0)
                send()
            elif key == "c":
                state["text"] = 1 - state["text"]
                send(only=None if state["copied"] else [11 if state["open"] else 4])
            elif key == "d":
                state["copied"] = not state["copied"]
                send()
finally:
    out("\x1b[?2508l\x1b[?1049l")
    termios.tcsetattr(fd, termios.TCSADRAIN, saved)

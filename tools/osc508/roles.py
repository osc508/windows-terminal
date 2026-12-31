#!/usr/bin/env python3
"""Elements with roles that UI Automation has no control type for, for check_roles.py. Run it with console.py on Windows.

It's also something to try with a screen reader. Tab goes to the next button. T lets a second pass on both timers and
adds a line to the logs, A changes the alert, U changes a status inside a live log, and q ends it."""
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
seq = 0
seconds = 60
tty.setraw(fd)
stop = {"id": 2, "role": "button", "label": "Stop", "actions": ["click"]}
alert = {"id": 7, "role": "alert", "value": "Disk almost full"}
log = {"id": 8, "role": "log", "label": "Output", "value": "one"}
time_left = {"id": 9, "role": "timer", "label": "Time left"}
clock = {"id": 10, "role": "timer"}
upload = {"id": 44, "role": "status", "label": "40%"}
plain_log = {"id": 22, "role": "log", "value": "one"}
nodes = [
    stop,
    {"id": 3, "role": "region", "label": "Builds", "children": [4]},
    {"id": 5, "role": "region", "children": [6]},
    alert, log, time_left, clock,
    {"id": 11, "role": "note", "label": "Tip", "children": [12]},
    {"id": 13, "role": "figure", "label": "Chart", "children": [14]},
    {"id": 15, "role": "figure", "children": [16]},
    {"id": 17, "role": "code", "value": "make test"},
    {"id": 18, "role": "code", "label": "Command", "value": "make"},
    {"id": 19, "role": "code", "value": "a\nb", "selection": {"anchor": 0, "focus": 0}},
    {"id": 20, "role": "region", "labelled_by": [21], "children": [21]},
    plain_log,
    {"id": 23, "role": "note", "value": "Saved copies stay"},
    {"id": 24, "role": "list", "label": "Steps", "children": [25, 28]},
    {"id": 40, "role": "button", "label": "Sort", "expanded": False, "has_popup": "menu", "actions": ["click"]},
    {"id": 41, "role": "button", "label": "Rename", "has_popup": "dialog", "actions": ["click"]},
    {"id": 42, "role": "log", "label": "Uploads", "live": "polite", "children": [43, 44]},
    {"id": 45, "role": "dialog", "label": "Help", "actions": ["dismiss"], "children": [46]},
    {"id": 47, "role": "tabpanel", "label": "Editor", "children": [48]},
]
inside = [
    {"id": 4, "role": "button", "label": "Retry", "actions": ["click"]},
    {"id": 6, "role": "button", "label": "Loose", "actions": ["click"]},
    {"id": 12, "role": "button", "label": "Hide tip", "actions": ["click"]},
    {"id": 14, "role": "button", "label": "Zoom", "actions": ["click"]},
    {"id": 16, "role": "button", "label": "Pan", "actions": ["click"]},
    {"id": 21, "role": "text", "label": "Queue"},
    {"id": 25, "role": "listitem", "children": [26, 27]},
    {"id": 26, "role": "text", "label": "Update"},
    {"id": 27, "role": "note", "value": "Back up first"},
    {"id": 28, "role": "listitem", "children": [29]},
    {"id": 29, "role": "log", "label": "Errors", "value": "none"},
    {"id": 43, "role": "text", "label": "Started"},
    upload,
    {"id": 46, "role": "document", "label": "Keys", "value": "j is down", "actions": ["scroll_down", "show_context_menu"],
     "custom_actions": [{"id": 7, "label": "Copy"}, {"id": 9, "label": "Print"}]},
    {"id": 48, "role": "button", "label": "Tab size", "actions": ["click"]},
]
buttons = [2, 4, 6, 12, 14, 16, 40, 41, 48]
focus = 0


def out(text):
    os.write(1, text.encode())


def send():
    global seq
    seq += 1
    time_left["value"] = clock["value"] = f"{seconds // 60}:{seconds % 60:02}"
    tree = {"full": True, "seq": seq, "root": 1, "focus": buttons[focus], "name": "Roles",
            "nodes": [{"id": 1, "role": "group", "children": [n["id"] for n in nodes]}, *nodes, *inside]}
    payload = base64.b64encode(json.dumps(tree).encode()).decode().rstrip("=")
    out(f"\x1b]508;t=update:f=1{key};{payload}\x1b\\")


out("\x1b[?1049h\x1b[?2508h\x1b[?2509h")
try:
    while True:
        select.select([fd], [], [])
        data = os.read(fd, 4096)
        for message in re.findall(rb"\x1b\[\?508;([\d;]*)y", data):
            numbers = message.decode().split(";")
            if numbers[0] == "1" and len(numbers) >= 9:  # the capabilities, which end with the session's key
                key = ":k=" + ".".join(numbers[6:9])
            elif numbers[0] == "4":  # an action, which the title says
                out(f"\x1b]2;asked {' '.join(numbers[2:])}\x07")
            elif numbers[0] == "2":  # the terminal asks for the whole tree
                send()
        keys = re.sub(rb"\x1b\][^\x1b]*\x1b\\|\x1b\[[?\d;$]*[a-zA-Z]", b"", data)
        if b"q" in keys:
            break
        if b"t" in keys:
            seconds -= 1
            log["value"] += "\nmore"
            plain_log["value"] += "\nmore"
        if b"a" in keys:
            alert["value"] = "Disk full"
        if b"u" in keys:
            upload["label"] = "50%"
        if b"\t" in keys:
            focus = (focus + 1) % len(buttons)
        if keys:
            send()
finally:
    out("\x1b[?2509l\x1b[?2508l\x1b[?1049l")
    termios.tcsetattr(fd, termios.TCSADRAIN, saved)

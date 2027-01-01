#!/usr/bin/env python3
"""A tiny OSC 508 program with tables. Run it with console.py on Windows.

The first is a grid of customers with column and row headers, where the arrow keys go from cell to cell.
The second has no headers and doesn't say where its cells are. The third is a grid that one goes through
by row, with a name for each row, and one of its cells doesn't say where on the screen it is. q quits.
"""
import base64
import json
import os
import re
import select
import sys
import termios
import tty

COLUMNS = ["Name", "Email", "City"]
CUSTOMERS = [["Ada Berg", "ada@example.com", "Oslo"], ["Kim Lee", "kim@example.com", "Seoul"]]
fd = sys.stdin.fileno()
saved = termios.tcgetattr(fd)
tty.setraw(fd)
state = {"row": 0, "col": 2, "seq": 0, "key": ""}


def out(text):
    os.write(1, text.encode())


def focus():
    return 21 + 10 * state["row"] + state["col"]


def nodes():
    ns = [
        {"id": 1, "role": "group", "label": "Tables", "children": [2, 3, 4]},
        {"id": 2, "role": "grid", "label": "Customers", "rows": 3, "cols": 3, "children": [10, 20, 30]},
        {"id": 10, "role": "row", "row": 0, "children": [11, 12, 13]},
        *({"id": 11 + c, "role": "columnheader", "label": name, "row": 0, "col": c, "bounds": [c * 16, 0, 16, 1]}
          for c, name in enumerate(COLUMNS)),
        {"id": 3, "role": "table", "label": "Sizes", "children": [40, 50]},
        {"id": 40, "role": "row", "children": [41, 42]},
        {"id": 41, "role": "cell", "label": "small", "bounds": [0, 4, 16, 1]},
        {"id": 42, "role": "cell", "label": "1 KB", "bounds": [16, 4, 16, 1]},
        {"id": 50, "role": "row", "children": [51, 52]},
        {"id": 51, "role": "cell", "label": "large", "bounds": [0, 5, 16, 1]},
        {"id": 52, "role": "cell", "label": "9 GB", "bounds": [16, 5, 16, 1]},
        {"id": 4, "role": "grid", "label": "Processes", "rows": 8, "cols": 2, "children": [60]},
        {"id": 60, "role": "row", "label": "postgres", "description": "PID 917", "pos": 2, "size": 8,
         "selected": True, "children": [61, 62], "bounds": [0, 7, 32, 1]},
        {"id": 61, "role": "rowheader", "label": "postgres", "bounds": [0, 7, 16, 1]},
        {"id": 62, "role": "gridcell", "label": "917"},  # only its row says where it is
    ]
    for r, customer in enumerate(CUSTOMERS):
        first = 21 + 10 * r
        ns.append({"id": first - 1, "role": "row", "row": r + 1, "children": [first, first + 1, first + 2]})
        for c, text in enumerate(customer):
            ns.append({"id": first + c, "role": "gridcell" if c else "rowheader", "label": text, "row": r + 1, "col": c,
                       "selected": first + c == focus(), "actions": ["click"], "bounds": [c * 16, r + 1, 16, 1]})
    return ns


def send(full=False):
    rows = [COLUMNS, *CUSTOMERS, [], ["small", "1 KB"], ["large", "9 GB"], [], ["postgres", "PID 917"]]
    out("\x1b[H\x1b[2J" + "\r\n".join("".join(f"{text:<16}" for text in row) for row in rows))
    state["seq"] = 1 if full else state["seq"] + 1
    update = {"seq": state["seq"], "focus": focus(), "nodes": nodes()}
    if full:
        update.update(full=True, root=1, name="tables")
    data = base64.b64encode(json.dumps(update, separators=(",", ":")).encode()).decode().rstrip("=")
    parts = [data[i:i + 4000] for i in range(0, len(data), 4000)]
    for n, part in enumerate(parts):
        chunk = f":i={state['seq']}:n={n}{':m=1' if n < len(parts) - 1 else ''}" if len(parts) > 1 else ""
        out(f"\x1b]508;t=update{':f=1' if full else ''}{state['key']}{chunk};{part}\x1b\\")


out("\x1b[?1049h\x1b[?2508h")
try:
    while True:
        select.select([fd], [], [])
        data = os.read(fd, 4096)
        for message in re.findall(rb"\x1b\[\?508;([\d;]*)y", data):
            numbers = message.decode().split(";")
            if numbers[0] == "1" and len(numbers) >= 9:  # the capabilities, which end with the session's key
                state["key"] = ":k=" + ".".join(numbers[6:9])
            elif numbers[0] == "2":  # the terminal asks for the whole tree
                send(full=True)
        for key in re.findall(rb"\x1b\[([ABCD])", data):
            row, col = {b"A": (-1, 0), b"B": (1, 0), b"C": (0, 1), b"D": (0, -1)}[key]
            state["row"] = min(max(state["row"] + row, 0), len(CUSTOMERS) - 1)
            state["col"] = min(max(state["col"] + col, 0), len(COLUMNS) - 1)
            send()
        if b"q" in re.sub(rb"\x1b\[[?\d;$]*[a-zA-Z]", b"", data):
            break
finally:
    out("\x1b[?2508l\x1b[?1049l")
    termios.tcsetattr(fd, termios.TCSADRAIN, saved)

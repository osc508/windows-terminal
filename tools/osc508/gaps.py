#!/usr/bin/env python3
"""The parts of the OSC 508 spec that Windows terminals did last, one per key, to hear or to check.

    python gaps.py

It needs only Python 3, and runs by itself on Windows, macOS and Linux. The screen says which key does what and what a
screen reader should say. In between, 0 goes back to the first button. check_gaps.py presses the same keys.
"""
import base64
import json
import os
import re
import sys
import time

STEPS = """\
0  back to the first button       "Start, button"
1  counts quickly to Done         some numbers, and "Done" last
2  changes three statuses at once "Red 1, Green 1, Blue 1", in that order
3  the list is loading            Narrator and JAWS may say "busy"
4  a field with French in it      a French voice, if there is one
5  a search field with results    "Search", nothing about suggestions
6  its results change             "Two results", nothing else
7  draws a frame in two parts     "Right, button", never "Wrong"
8  leaves and comes back          "Gap check, Main", and "Start"
q  quits
"""
key, seq, pending = "", 0, ""
state = {}


def reset():
    state.update(focus=2, count=0, busy=False, results="", half=False, note="one", query="")


def nodes():
    n = f" {state['count']}" if state["count"] else ""
    results = ["apple", "apricot"] if state["results"] else ["apple"]
    return [
        # The ids of the statuses aren't in the order that they have on the screen.
        {"id": 1, "role": "group", "label": "Main", "children": [2, 3, 4, 5, 6, 7, 33, 31, 32, 8, 9]},
        {"id": 2, "role": "button", "label": "Start", "actions": ["click"]},
        {"id": 3, "role": "list", "label": "Downloads", "busy": state["busy"], "children": [10], "actions": ["focus"]},
        {"id": 10, "role": "listitem", "label": "Report"},
        {"id": 4, "role": "group", "label": "Exemple", "lang": "fr", "children": [11]},
        {"id": 11, "role": "textbox", "label": "Message", "value": "Bonjour, comment allez-vous ?", "sel": {"anchor": 0, "focus": 0},
         "actions": ["focus"]},
        {"id": 5, "role": "combobox", "label": "Search", "value": state["query"], "expanded": True, "controls": [6],
         "sel": {"anchor": len(state["query"]), "focus": len(state["query"])}, "actions": ["set_value"]},
        {"id": 6, "role": "listbox", "label": "Fruit", "children": [20 + i for i in range(len(results))]},
        *({"id": 20 + i, "role": "option", "label": word, "selected": False} for i, word in enumerate(results)),
        {"id": 7, "role": "button", "label": "Wrong" if state["half"] else "Right", "actions": ["click"]},
        {"id": 33, "role": "status", "label": f"Red{n}" if n else ""},
        {"id": 31, "role": "status", "label": f"Green{n}" if n else ""},
        {"id": 32, "role": "status", "label": f"Blue{n}" if n else ""},
        {"id": 8, "role": "status", "label": state["results"]},
        {"id": 9, "role": "textbox", "label": "Note", "value": state["note"], "multiline": True,
         "sel": {"anchor": 0, "focus": 0}, "actions": ["set_value"]},
    ]


def write(text):
    data = text.encode()
    while data:
        data = data[os.write(1, data):]


def message(kind, what, options=""):
    if key:
        encoded = base64.b64encode(json.dumps(what).encode()).decode().rstrip("=")
        parts = [encoded[i:i + 3900] for i in range(0, len(encoded), 3900)]
        for i, part in enumerate(parts):
            more = f":i={seq}:n={i}:m={int(i < len(parts) - 1)}" if len(parts) > 1 else ""
            write(f"\x1b]508;t={kind}{options}{more}:k={key};{part}\x1b\\")


def draw():
    # Plain cells, so that this can be followed on the screen too.
    global seq
    seq += 1
    at = next(n["label"] for n in nodes() if n["id"] == state["focus"])
    write("\x1b[H\x1b[J" + STEPS.replace("\n", "\r\n") + f"\r\nNow: {at}\r\n")
    message("update", {"full": True, "seq": seq, "root": 1, "focus": state["focus"], "name": "Gap check", "nodes": nodes()}, ":f=1")


def enter():
    write("\x1b[?2508h\x1b[?2509h\x1b[?2510h")


def leave():
    global key
    write("\x1b[?2510l\x1b[?2509l\x1b[?2508l")
    key = ""


def press(c):
    if c == "0":
        reset()
    elif c == "1":
        for word in [*"123456789", "Done"]:
            message("announce", {"text": word})
            time.sleep(0.03)
        return
    elif c == "2":
        state["count"] += 1
    elif c == "3":
        state.update(focus=3, busy=not state["busy"])
    elif c == "4":
        state["focus"] = 11
    elif c == "5":
        state["focus"] = 5
    elif c == "6":
        state.update(focus=5, results="" if state["results"] else "Two results")
    elif c == "7":
        write("\x1b[?2026h")
        state.update(focus=7, half=True)
        draw()
        time.sleep(0.04)  # a terminal shows what there is of a frame after about 100 ms
        state["half"] = False
        draw()
        write("\x1b[?2026l")
        return
    elif c == "8":
        leave()
        draw()
        time.sleep(1)
        reset()
        enter()
        return
    else:
        return
    draw()


def raw_mode():
    if sys.platform != "win32":
        import termios
        import tty
        before = termios.tcgetattr(0)
        tty.setraw(0)
        return lambda: termios.tcsetattr(0, termios.TCSADRAIN, before)
    import ctypes
    k = ctypes.windll.kernel32
    k.GetStdHandle.restype = ctypes.c_void_p
    before = []
    for stream, mode in ((-10, 0x200), (-11, 0xD)):  # escape sequences both ways, and no newlines of its own
        handle, old = ctypes.c_void_p(k.GetStdHandle(stream)), ctypes.c_ulong()
        k.GetConsoleMode(handle, ctypes.byref(old))
        k.SetConsoleMode(handle, mode)
        before.append((handle, old))
    return lambda: [k.SetConsoleMode(*c) for c in before]


def main():
    global key, pending
    reset()
    restore = raw_mode()
    write("\x1b[?1049h\x1b[?25l")
    enter()
    draw()
    try:
        while True:
            data = sys.stdin.buffer.raw.read(4096)
            if not data:
                return
            pending += data.decode("latin1")
            # Messages from the terminal, and then what's left is keys. The end of a message can still be on its way.
            for found in re.finditer(r"\x1b\[\?508;([\d;]*)y|\x1b\]508;t=action:([^;]*);([^\x1b\x07]*)(?:\x1b\\|\x07)", pending):
                if found[1] is None:
                    options = dict(o.split("=", 1) for o in found[2].split(":"))
                    value = json.loads(base64.b64decode(found[3] + "=" * (-len(found[3]) % 4)))
                    if options.get("do") == "set_value":
                        state[{"5": "query", "9": "note"}[options["node"]]] = value["value"]
                        draw()
                    continue
                numbers = found[1].split(";")
                if numbers[0] == "1":
                    key = ".".join(numbers[6:9])
                    draw()
                elif numbers[0] == "2":
                    draw()
                elif numbers[0] == "4" and len(numbers) > 3 and numbers[3] in "12":
                    node = int(numbers[1]) * 65536 + int(numbers[2])
                    if node in (2, 3, 5, 7, 9, 11):
                        state["focus"] = node
                        draw()
            rest = re.sub(r"\x1b\][^\x1b\x07]*(?:\x1b\\|\x07)|\x1b\[[?\d;$]*[a-zA-Z~]", "", pending)
            cut = re.search(r"\x1b(?:\][^\x07]*|\[[?\d;$]*)?$", rest)
            pending = cut[0] if cut else ""
            for c in rest[:cut.start()] if cut else rest:
                if c in "q\x03":
                    return
                press(c)
    finally:
        leave()
        write("\x1b[?25h\x1b[?1049l")
        restore()


main()

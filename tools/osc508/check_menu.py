#!/usr/bin/env python3
"""Checks when a status is announced: after a wait if the focus moved at the same time, a longer one if it left a menu,
and otherwise at once.

    pip install comtypes
    python check_menu.py path/to/WindowsTerminal.exe

It starts Windows Terminal with menu.py. It needs a desktop, and takes the keyboard focus.
"""
import ctypes
import pathlib
import re
import subprocess
import sys
import time

sys.coinit_flags = 0  # events arrive on other threads, without a message loop here
import comtypes  # noqa: E402
import comtypes.client  # noqa: E402

comtypes.client.GetModule("UIAutomationCore.dll")
from comtypes.gen import UIAutomationClient as U  # noqa: E402

uia = comtypes.client.CreateObject(U.CUIAutomation8, interface=U.IUIAutomation5)
here = pathlib.Path(__file__).resolve().parent
units = (here.parent.parent / "src/terminal/osc508/TextUnits.hpp").read_text(encoding="utf-8")
GAP, MENU_GAP = (int(re.search(rf"{name} = (\d+);", units.split("struct FocusGap")[1])[1]) for name in ("k_gap", "k_gap_after_menu"))
failures = 0
events = []  # when, what kind, and the text


def check(what, ok):
    global failures
    failures += not ok
    print(("ok    " if ok else "FAIL  ") + what, flush=True)


def until(get, seconds=10):
    end = time.monotonic() + seconds
    while True:
        try:
            result = get()
        except comtypes.COMError:
            result = None
        if result or time.monotonic() > end:
            return result
        time.sleep(0.02)


def find(prop, value, root):
    return root.FindFirst(U.TreeScope_Descendants, uia.CreatePropertyCondition(prop, value)) or None


class Events(comtypes.COMObject):
    _com_interfaces_ = [U.IUIAutomationFocusChangedEventHandler, U.IUIAutomationNotificationEventHandler]

    def HandleFocusChangedEvent(self, sender):
        now = time.monotonic()
        events.append((now, "focus", sender.CurrentName))

    def HandleNotificationEvent(self, sender, kind, processing, text, activity):
        events.append((time.monotonic(), "said", text))


def press(vk):
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


def after(vk, wait=1.5):
    """What's announced after a key, and how many milliseconds after the focus moved, or after the key if it didn't."""
    events.clear()
    start = time.monotonic()
    press(vk)
    time.sleep(wait)
    moved = next((when for when, kind, _ in events if kind == "focus"), None)
    said = [(text, round((when - (moved or start)) * 1000)) for when, kind, text in events if kind == "said"]
    print("     ", said, "after the focus moved" if moved else "after the key")
    return moved is not None, [text for text, _ in said], said[0][1] if said else None


SLACK = 60  # events take a while to arrive, and not all equally long
proc = subprocess.Popen([sys.argv[1], sys.executable, str(here / "console.py"), str(here / "menu.py")])
try:
    ours = uia.CreateAndCondition(uia.CreatePropertyCondition(U.UIA_ProcessIdPropertyId, proc.pid),
                                  uia.CreatePropertyCondition(U.UIA_ClassNamePropertyId, "CASCADIA_HOSTING_WINDOW_CLASS"))
    window = until(lambda: uia.GetRootElement().FindFirst(U.TreeScope_Children, ours) or None, 60)
    if not window:
        raise SystemExit("Windows Terminal didn't open")
    press(0xFF)  # Windows only lets a program that had the last input change the foreground window
    ctypes.windll.user32.SetForegroundWindow(window.CurrentNativeWindowHandle)
    until(lambda: find(U.UIA_ClassNamePropertyId, "TermControl", window), 30).SetFocus()
    handler = Events()
    uia.AddFocusChangedEventHandler(None, handler)
    uia.AddNotificationEventHandler(window, U.TreeScope_Subtree, None, handler)
    if not until(lambda: uia.GetFocusedElement().CurrentName == "New", 20):
        raise SystemExit("the program's tree didn't arrive")
    time.sleep(1)

    after(ord("M"))
    check("the menu opens", uia.GetFocusedElement().CurrentName == "Folder")
    moved, said, wait = after(0x0D)
    check("choosing something moves the focus back", moved)
    check("and only the latest status is announced, once", said == ["Folder created"])
    check("after the longer wait", wait is not None and MENU_GAP - SLACK <= wait <= MENU_GAP + 400)
    moved, said, wait = after(ord("S"))
    check("without a move it's announced at once", not moved and said == ["Saved"] and wait < GAP + 100)
    moved, said, wait = after(ord("N"))
    check("after another move it waits a little", moved and said == ["Moved"] and GAP - SLACK <= wait < MENU_GAP - SLACK)
finally:
    uia.RemoveAllEventHandlers()
    proc.kill()
print(f"{failures} failed")
sys.exit(1 if failures else 0)

#!/usr/bin/env python3
"""Checks that spin buttons have their number as a value in text too, because JAWS says nothing without it, and that sliders don't.

    pip install comtypes
    python check_spin_button.py path/to/WindowsTerminal.exe

It starts Windows Terminal with spin_button.py. It needs a desktop, and takes the keyboard focus.
"""
import ctypes
import pathlib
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
KINDS = {U.UIA_ValueValuePropertyId: "text", U.UIA_RangeValueValuePropertyId: "number"}
failures = 0
events = []  # the element's name, which value changed, and what it is now


def check(what, got, wanted):
    global failures
    failures += got != wanted
    print(f"ok    {what}" if got == wanted else f"FAIL  {what}: {got!r}, not {wanted!r}", flush=True)


def until(get, seconds=10):
    end = time.monotonic() + seconds
    while True:
        try:
            result = get()
        except comtypes.COMError:
            result = None
        if result or time.monotonic() > end:
            return result
        time.sleep(0.05)


def find(prop, value, root):
    return root.FindFirst(U.TreeScope_Descendants, uia.CreatePropertyCondition(prop, value)) or None


def pattern(id, which, interface):
    found = find(U.UIA_AutomationIdPropertyId, f"osc508-{id}", window).GetCurrentPattern(which)
    return found.QueryInterface(interface) if found else None


def text(id):
    return pattern(id, U.UIA_ValuePatternId, U.IUIAutomationValuePattern)


def number(id):
    return pattern(id, U.UIA_RangeValuePatternId, U.IUIAutomationRangeValuePattern)


def values(id):
    """The value in text and whether it's read-only, then the same for the number."""
    return (text(id).CurrentValue, bool(text(id).CurrentIsReadOnly), round(number(id).CurrentValue, 9), bool(number(id).CurrentIsReadOnly))


def refuses(id, value):
    try:
        text(id).SetValue(value)
    except (comtypes.COMError, OSError):
        return True
    return False


class Events(comtypes.COMObject):
    _com_interfaces_ = [U.IUIAutomationPropertyChangedEventHandler]

    def HandlePropertyChangedEvent(self, sender, prop, new):
        value = getattr(new, "value", new)
        if value is not None:  # every change also comes with one empty event for each property here, for the slider too
            events.append((sender.CurrentName, KINDS[prop], round(value, 9) if isinstance(value, float) else value))


def press(vk):
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


proc = subprocess.Popen([sys.argv[1], sys.executable, str(here / "console.py"), str(here / "spin_button.py")])
try:
    ours = uia.CreateAndCondition(uia.CreatePropertyCondition(U.UIA_ProcessIdPropertyId, proc.pid),
                                  uia.CreatePropertyCondition(U.UIA_ClassNamePropertyId, "CASCADIA_HOSTING_WINDOW_CLASS"))
    window = until(lambda: uia.GetRootElement().FindFirst(U.TreeScope_Children, ours) or None, 60)
    if not window:
        raise SystemExit("Windows Terminal didn't open")
    press(0xFF)  # Windows only lets a program that had the last input change the foreground window
    ctypes.windll.user32.SetForegroundWindow(window.CurrentNativeWindowHandle)
    until(lambda: find(U.UIA_ClassNamePropertyId, "TermControl", window), 30).SetFocus()
    if not until(lambda: uia.GetFocusedElement().CurrentName == "Hours", 20):
        raise SystemExit("the program's tree didn't arrive")

    check("a spin button has its number as text too", values(2), ("7", False, 7, False))
    check("also when it takes any number", values(3), ("30", False, 30, False))
    check("one that takes none is read-only both ways", values(4), ("0.2", True, 0.2, True))
    check("the program's words for it win", values(5), ("Monday", True, 1, True))
    check("a slider only has the number", (text(6), number(6).CurrentValue), (None, 50))
    check("a vertical slider and tab list say so, and others go the usual way", [find(U.UIA_AutomationIdPropertyId, f"osc508-{id}", window).CurrentOrientation for id in (7, 8, 6, 9, 2)],
          [U.OrientationType_Vertical] * 2 + [U.OrientationType_Horizontal] * 2 + [U.OrientationType_None])

    handler = Events()
    ids = (ctypes.c_int * 2)(*KINDS)
    uia.AddPropertyChangedEventHandlerNativeArray(window, U.TreeScope_Subtree, None, handler, ids, 2)
    time.sleep(1)
    press(ord("U"))
    time.sleep(1.5)
    check("the number says that it changed, once, and so do words", sorted(events, key=str), sorted([
        ("Hours", "number", 8), ("Minutes", "number", 35), ("Speed", "number", 0.3), ("Day", "text", "Tuesday"), ("Day", "number", 2), ("Volume", "number", 55)], key=str))

    text(3).SetValue("45")
    check("a number in text can be set", until(lambda: text(3).CurrentValue == "45"), True)
    text(2).SetValue("20")
    check("or is a step in that direction", until(lambda: text(2).CurrentValue == "9"), True)
    check("anything else is refused", (refuses(3, "noon"), text(3).CurrentValue), (True, "45"))
    check("and so is a number where it's read-only", (refuses(4, "2"), text(4).CurrentValue), (True, "0.3"))
finally:
    uia.RemoveAllEventHandlers()
    proc.kill()
print(f"{failures} failed")
sys.exit(1 if failures else 0)

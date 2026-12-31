#!/usr/bin/env python3
"""Checks what UI Automation says about the name of the program, what's busy, languages and what a field controls, and
that announcements, live regions and frames come whole and in order.

    pip install comtypes
    python check_gaps.py path/to/WindowsTerminal.exe

It starts Windows Terminal with gaps.py. It needs a desktop, and takes the keyboard focus.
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
FRENCH = 1036
failures = 0
events = []  # what kind, and the text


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


def node(id):
    return find(U.UIA_AutomationIdPropertyId, f"osc508-{id}", window)


class Events(comtypes.COMObject):
    _com_interfaces_ = [U.IUIAutomationFocusChangedEventHandler, U.IUIAutomationNotificationEventHandler,
                        U.IUIAutomationPropertyChangedEventHandler]

    def HandleFocusChangedEvent(self, sender):
        events.append(("focus", sender.CurrentName))

    def HandleNotificationEvent(self, sender, kind, processing, text, activity):
        events.append(("said", text))

    def HandlePropertyChangedEvent(self, sender, prop, new):
        value = getattr(new, "value", new)
        if value is not None:  # some changes also come with an empty event
            events.append(("name" if prop == U.UIA_NamePropertyId else "status", value))


def press(vk):
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


def after(key, wait=1.5):
    """What came after a key, by kind."""
    events.clear()
    press(ord(key))
    time.sleep(wait)
    print("     ", key, events)
    return {kind: [text for which, text in events if which == kind] for kind in ("focus", "said", "name", "status")}


def controls(id):
    found = node(id).CurrentControllerFor
    return [found.GetElement(i).CurrentAutomationId for i in range(found.Length)] if found else []


def culture(id):
    """The language's number, or the error, so that the checks after it still run."""
    try:
        return node(id).CurrentCulture
    except comtypes.COMError as error:
        return f"error {error.hresult & 0xFFFFFFFF:#x}"


proc = subprocess.Popen([sys.argv[1], sys.executable, str(here / "gaps.py")])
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
    kinds = (U.UIA_NamePropertyId, U.UIA_ItemStatusPropertyId)
    uia.AddPropertyChangedEventHandlerNativeArray(window, U.TreeScope_Subtree, None, handler, (ctypes.c_int * 2)(*kinds), 2)
    if not until(lambda: uia.GetFocusedElement().CurrentName == "Start", 20):
        raise SystemExit("the program's tree didn't arrive")
    time.sleep(1)

    check("the root has the name of the program and its own", node(1).CurrentName, "Gap check, Main")

    said = after("1", 3)["said"]
    check("the last of many announcements is said", " ".join(said).split()[-1:], ["Done"])
    check("and those that come quickly are joined", len(said) < 10, True)
    for time_ in (1, 2):
        said = " ".join(after("2", 2)["said"])
        check("statuses that change together are said in order", re.findall(r"[A-Z]\w+ \d", said), [f"{c} {time_}" for c in ("Red", "Green", "Blue")])

    check("nothing is busy at first", node(3).CurrentItemStatus, "")
    check("then something says that it is", set(after("3")["status"]), {"busy"})
    check("and it still is", node(3).CurrentItemStatus, "busy")
    after("3")
    check("until it isn't", node(3).CurrentItemStatus, "")

    check("a group is in its language", culture(4), FRENCH)
    check("and so is what's in it", culture(11), FRENCH)
    check("but nothing else is in any", culture(3), 0)
    text = node(11).GetCurrentPattern(U.UIA_TextPatternId).QueryInterface(U.IUIAutomationTextPattern)
    check("its text is too", text.DocumentRange.GetAttributeValue(U.UIA_CultureAttributeId), FRENCH)

    check("a search field controls its results", controls(5), ["osc508-6"])
    check("and a button controls nothing", controls(2), [])
    after("5")
    check("only the number of results is said when they change", after("6")["said"], ["Two results"])

    got = after("7")
    check("of a frame, only the end of it is seen", ("Wrong" in got["focus"] + got["name"], uia.GetFocusedElement().CurrentName), (False, "Right"))

    note = node(9).GetCurrentPattern(U.UIA_ValuePatternId).QueryInterface(U.IUIAutomationValuePattern)
    note.SetValue("one\r\ntwo\x1b[A\nthree")
    until(lambda: note.CurrentValue != "one")
    check("a client can put several lines in a field, but no escape sequences", note.CurrentValue, "one\ntwo[A\nthree")

    after("8", 3)
    check("the program's name is there again when it comes back", node(1).CurrentName, "Gap check, Main")
    check("and so is the focus", uia.GetFocusedElement().CurrentName, "Start")
finally:
    uia.RemoveAllEventHandlers()
    proc.kill()
print(f"{failures} failed")
sys.exit(1 if failures else 0)

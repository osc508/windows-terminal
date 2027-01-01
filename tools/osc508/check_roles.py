#!/usr/bin/env python3
"""Checks the roles that UI Automation has no control type for: regions, alerts, logs, timers, notes, figures and code. Only a
word of their own says what they are. It also checks that their text is an element inside them, the words for buttons that open
something, that a timer and a log stay quiet when they change, that an alert doesn't, that what changes inside two live regions
is said once, and that a program can be asked to close, scroll, open a context menu and do its own actions.

    pip install comtypes
    python check_roles.py path/to/WindowsTerminal.exe

It starts Windows Terminal with roles.py. It needs a desktop, and takes the keyboard focus.
"""
import ctypes
import pathlib
import subprocess
import sys
import time

sys.coinit_flags = 0
import comtypes  # noqa: E402
import comtypes.client  # noqa: E402

comtypes.client.GetModule("UIAutomationCore.dll")
from comtypes.gen import UIAutomationClient as U  # noqa: E402

uia = comtypes.client.CreateObject(U.CUIAutomation8, interface=U.IUIAutomation5)
here = pathlib.Path(__file__).resolve().parent
LANDMARK, LANDMARK_WORD, LIVE = 30157, 30158, 30135  # the ids of the properties
CUSTOM = 80000  # the kind of landmark that has a word of its own
OFF, POLITE, ASSERTIVE = range(3)
failures = 0
said = []  # what the terminal announced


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
        time.sleep(0.1)


def find(prop, value, root):
    return root.FindFirst(U.TreeScope_Descendants, uia.CreatePropertyCondition(prop, value)) or None


def node(id):
    return find(U.UIA_AutomationIdPropertyId, f"osc508-{id}", window)


def about(id):
    """Name, control type, the word for it, and how live it is."""
    e = node(id)
    kind = {U.UIA_GroupControlTypeId: "group", U.UIA_TextControlTypeId: "text"}.get(e.CurrentControlType, e.CurrentControlType)
    return (e.CurrentName, kind, e.CurrentLocalizedControlType, e.GetCurrentPropertyValue(LIVE))


def landmark(e):
    return (e.GetCurrentPropertyValue(LANDMARK) or 0, e.GetCurrentPropertyValue(LANDMARK_WORD) or "")


def value(id):
    """Its value, or None if it has none to give."""
    pattern = node(id).GetCurrentPattern(U.UIA_ValuePatternId)
    return pattern.QueryInterface(U.IUIAutomationValuePattern).CurrentValue if pattern else None


def text_in(id):
    """The text that the terminal put into an element: its name and control type, and whether the element has it as a value as well."""
    e = node(id ^ 0x80000000)
    parent = e and uia.RawViewWalker.GetParentElement(e).CurrentAutomationId
    return e and (e.CurrentName, e.CurrentControlType == U.UIA_TextControlTypeId, parent == f"osc508-{id}", value(id))


def inside(id, view="Control"):
    """The ids of what a screen reader finds directly inside it, going from one to the next."""
    walker = getattr(uia, f"{view}ViewWalker")
    ids = []
    child = walker.GetFirstChildElement(node(id))
    while child:
        ids.append(int(child.CurrentAutomationId.removeprefix("osc508-")))
        child = walker.GetNextSiblingElement(child)
    return ids


def pattern(element, name):
    found = element.GetCurrentPattern(getattr(U, f"UIA_{name}PatternId"))
    return found.QueryInterface(getattr(U, f"IUIAutomation{name}Pattern")) if found else None


def asked(*numbers):
    """Whether the program was asked to do this, which it says in the title."""
    wanted = "asked " + " ".join(map(str, numbers))
    return bool(until(lambda: wanted in window.CurrentName, 5)) or window.CurrentName


class Events(comtypes.COMObject):
    _com_interfaces_ = [U.IUIAutomationNotificationEventHandler]

    def HandleNotificationEvent(self, sender, kind, processing, text, activity):
        said.append(text)


def after(vk):
    """What's announced after a key, without repeats, because UI Automation can give a client the same event twice."""
    said.clear()
    press(vk)
    time.sleep(1.5)
    return sorted(set(said))


def press(vk):
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


def opened():
    """Windows Terminal with the program in it, once the program's tree is there. Kill it afterwards."""
    global window
    proc = subprocess.Popen([str(exe), sys.executable, str(here / "console.py"), str(here / "roles.py")])
    try:
        ours = uia.CreateAndCondition(uia.CreatePropertyCondition(U.UIA_ProcessIdPropertyId, proc.pid),
                                      uia.CreatePropertyCondition(U.UIA_ClassNamePropertyId, "CASCADIA_HOSTING_WINDOW_CLASS"))
        window = until(lambda: uia.GetRootElement().FindFirst(U.TreeScope_Children, ours) or None, 60)
        if not window:
            raise SystemExit("Windows Terminal didn't open")
        press(0xFF)  # Windows only lets a program that had the last input change the foreground window
        ctypes.windll.user32.SetForegroundWindow(window.CurrentNativeWindowHandle)
        until(lambda: find(U.UIA_ClassNamePropertyId, "TermControl", window), 30).SetFocus()
        if not until(lambda: node(17), 20):
            raise SystemExit("the program's tree didn't arrive")
        return proc
    except BaseException:
        proc.kill()
        raise


exe = pathlib.Path(sys.argv[1]).resolve()
proc = opened()
try:
    check("a region with a name says that it's one", about(3), ("Builds", "group", "region", OFF))
    check("and is a landmark", landmark(node(3)), (CUSTOM, "region"))
    check("also when another element names it", (about(20), landmark(node(20))), (("Queue", "group", "region", OFF), (CUSTOM, "region")))
    # node() looks in the control view, which is the one that screen readers use.
    check("a region without a name is left out", node(5), None)
    check("and what's in it is in its place, like what's in a figure without a name", inside(1),
          [2, 3, 6, 7, 8, 9, 10, 11, 13, 16, 17, 18, 19, 20, 22, 23, 24, 40, 41, 42, 45, 47])
    region = uia.RawViewWalker.GetParentElement(node(6))
    check("it's only a group, and no landmark", (region.CurrentAutomationId, region.CurrentLocalizedControlType, landmark(region)), ("osc508-5", "group", (0, "")))
    check("an alert says so, and that it's urgent", about(7), ("", "group", "alert", ASSERTIVE))
    check("and its text is in it", (text_in(7), inside(7)), (("Disk almost full", True, True, None), [7 ^ 0x80000000]))
    check("a log says so, and that it isn't urgent", (about(8), text_in(8)), (("Output", "group", "log", POLITE), ("one", True, True, None)))
    check("one without a name can still be read", (about(22), text_in(22)), (("", "group", "log", POLITE), ("one", True, True, None)))
    check("a timer says so", (about(9), text_in(9)), (("Time left", "group", "timer", OFF), ("1:00", True, True, None)))
    check("one without a name still has its time", (about(10), text_in(10)), (("", "group", "timer", OFF), ("1:00", True, True, None)))
    check("a note without a text of its own only has what the program put into it", inside(11), [12])
    check("a note says so", about(11), ("Tip", "group", "note", OFF))
    check("one without a name can still be read", (about(23), text_in(23)), (("", "group", "note", OFF), ("Saved copies stay", True, True, None)))
    check("a figure says so", about(13), ("Chart", "group", "figure", OFF))
    check("code says so, and what it is", (about(17), value(17)), (("make test", "text", "code", OFF), None))
    check("code with a name has both", (about(18), value(18)), (("Command", "text", "code", OFF), "make"))
    check("code to move through isn't also its own name", (about(19), bool(node(19).GetCurrentPattern(U.UIA_TextPatternId))), (("", "text", "code", OFF), True))
    check("a list item without a name has the words of a note in it once", node(25).CurrentName, "Update Back up first")
    check("so they're left out of the note, which is still there", (inside(25), inside(27)), ([27], []))
    check("a log with a name in an item only gives it that name", node(28).CurrentName, "Errors")
    check("so its text is still in it", (inside(28), text_in(29)), ([29], ("none", True, True, None)))
    check("only regions are landmarks", {landmark(node(id)) for id in (1, 2, 7, 8, 9, 11, 13, 17) if node(id)}, {(0, "")})

    check("a button that opens a menu says so", node(40).CurrentLocalizedControlType, "menu button")
    check("and one that opens a dialog", node(41).CurrentLocalizedControlType, "button, opens dialog")

    handler = Events()
    uia.AddNotificationEventHandler(window, U.TreeScope_Subtree, None, handler)
    time.sleep(1)
    check("nothing is announced when a second passes and a log gets longer", [after(ord("T")) for _ in range(3)], [[], [], []])
    check("though both changed", (text_in(9)[0], text_in(8)[0]), ("0:57", "one\nmore\nmore\nmore"))
    check("an alert is announced when it changes", after(ord("A")), ["Disk full"])
    check("a status inside a live log is announced once", after(ord("U")), ["50%"])

    page = node(46)
    check("a tab panel is a group with a name, which NVDA says, unlike a pane's", (about(47), inside(47)), (("Editor", "group", "group", OFF), [48]))
    check("only what the program would do is offered", (pattern(page, "Window"), pattern(node(45), "Scroll")), (None, None))
    pattern(node(45), "Window").Close()
    check("closing a dialog dismisses it", asked(45, 11), True)
    scroll = pattern(page, "Scroll")
    check("what can only go down is at the top", (scroll.CurrentVerticallyScrollable, scroll.CurrentVerticalScrollPercent), (1, 0))
    scroll.Scroll(U.ScrollAmount_NoAmount, U.ScrollAmount_LargeIncrement)
    check("scrolling asks for a page", asked(46, 9), True)
    page.QueryInterface(U.IUIAutomationElement3).ShowContextMenu()
    check("a context menu can be opened", asked(46, 10), True)
    copy = uia.ControlViewWalker.GetFirstChildElement(page)
    printing = uia.ControlViewWalker.GetNextSiblingElement(copy)
    check("the program's own actions are buttons", [(e.CurrentName, e.CurrentControlType, e.CurrentIsKeyboardFocusable) for e in (copy, printing)],
          [("Copy", U.UIA_ButtonControlTypeId, 0), ("Print", U.UIA_ButtonControlTypeId, 0)])
    pattern(printing, "Invoke").Invoke()
    check("that do the action", asked(46, 12, 9), True)
finally:
    uia.RemoveAllEventHandlers()
    proc.kill()
    proc.wait()

# In a language without a translation, they keep the words that XAML has. See check_text_field.py about the settings.
if (exe.parent / ".portable").exists():
    settings = exe.parent / "settings" / "settings.json"
    before = settings.read_bytes() if settings.exists() else None
    settings.parent.mkdir(exist_ok=True)
    settings.write_text('{ "language": "de-DE" }', encoding="utf-8")
    try:
        proc = opened()
        try:
            check("the terminal is in German", find(U.UIA_ClassNamePropertyId, "TermControl", window).CurrentLocalizedControlType, "Terminal")
            usual = uia.RawViewWalker.GetParentElement(node(6)).CurrentLocalizedControlType
            check("where all of the groups have the usual word", {node(id).CurrentLocalizedControlType for id in (3, 7, 8, 9, 11, 13)}, {usual})
            check("which isn't an English one", usual in ("region", "alert", "log", "timer", "note", "figure"), False)
            check("and code has the one for text", node(17).CurrentLocalizedControlType, node(21).CurrentLocalizedControlType)
            check("but a region is still a landmark with a word", landmark(node(3)), (CUSTOM, "region"))
        finally:
            proc.kill()
            proc.wait()
    finally:
        settings.unlink(missing_ok=True) if before is None else settings.write_bytes(before)
else:
    print("skip  other languages, because this isn't a portable copy")
print(f"{failures} failed")
sys.exit(1 if failures else 0)

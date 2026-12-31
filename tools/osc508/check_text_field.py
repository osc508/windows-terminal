#!/usr/bin/env python3
"""Checks what UI Automation says about text fields, such as whether one takes several lines, and about switches, radio
buttons, paragraphs and lists.

    pip install comtypes
    python check_text_field.py path/to/WindowsTerminal.exe

It starts Windows Terminal with text_field.py. It needs a desktop, and takes the keyboard focus.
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
KINDS = {U.UIA_IsDataValidForFormPropertyId: "valid", U.UIA_IsEnabledPropertyId: "enabled", U.UIA_NamePropertyId: "name"}
failures = 0
events = []  # the element's name, which property changed, and what it is now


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


def field(id):
    """Name, whether it's an edit control, the words for its type, help text, enabled, read-only, value."""
    e = node(id)
    value = e.GetCurrentPattern(U.UIA_ValuePatternId).QueryInterface(U.IUIAutomationValuePattern)
    return (e.CurrentName, e.CurrentControlType == U.UIA_EditControlTypeId, e.CurrentLocalizedControlType, e.CurrentHelpText,
            bool(e.CurrentIsEnabled), bool(value.CurrentIsReadOnly), value.CurrentValue)


def toggle(id):
    """Name, whether it's a button, the words for its type, whether it's on."""
    e = node(id)
    state = e.GetCurrentPattern(U.UIA_TogglePatternId).QueryInterface(U.IUIAutomationTogglePattern)
    return (e.CurrentName, e.CurrentControlType == U.UIA_ButtonControlTypeId, e.CurrentLocalizedControlType,
            state.CurrentToggleState == U.ToggleState_On)


def radio(id):
    """Name, whether it's a radio button, whether it's selected, what it belongs to, and which wrong patterns it has."""
    e = node(id)
    item = e.GetCurrentPattern(U.UIA_SelectionItemPatternId).QueryInterface(U.IUIAutomationSelectionItemPattern)
    wrong = [name for name, pattern in (("toggle", U.UIA_TogglePatternId), ("invoke", U.UIA_InvokePatternId)) if e.GetCurrentPattern(pattern)]
    return (e.CurrentName, e.CurrentControlType == U.UIA_RadioButtonControlTypeId, bool(item.CurrentIsSelected),
            item.CurrentSelectionContainer.CurrentName, wrong)


def selected(id):
    """The names of what's selected in it."""
    pattern = node(id).GetCurrentPattern(U.UIA_SelectionPatternId).QueryInterface(U.IUIAutomationSelectionPattern)
    items = pattern.GetCurrentSelection()
    return [items.GetElement(i).CurrentName for i in range(items.Length)]


def inside(id, view="Control"):
    """The ids of what a screen reader finds directly inside it, going from one to the next."""
    walker = getattr(uia, f"{view}ViewWalker")
    ids = []
    child = walker.GetFirstChildElement(node(id))
    while child:
        ids.append(int(child.CurrentAutomationId.removeprefix("osc508-")))
        child = walker.GetNextSiblingElement(child)
    return ids


def text(id):
    """Name, and whether it's text."""
    e = node(id)
    return (e.CurrentName, e.CurrentControlType == U.UIA_TextControlTypeId)


def item(id):
    """Name, whether it's a list item, its position, and how many there are."""
    e = node(id).QueryInterface(U.IUIAutomationElement4)
    return (e.CurrentName, e.CurrentControlType == U.UIA_ListItemControlTypeId, e.CurrentPositionInSet, e.CurrentSizeOfSet)


def valid(id):
    """Whether what's in it is valid, and its help text."""
    e = node(id)
    return (bool(e.CurrentIsDataValidForForm), e.CurrentHelpText)


class Events(comtypes.COMObject):
    _com_interfaces_ = [U.IUIAutomationPropertyChangedEventHandler]

    def HandlePropertyChangedEvent(self, sender, prop, new):
        value = getattr(new, "value", new)
        if value is not None:  # some changes also come with an empty event
            events.append((sender.CurrentName, KINDS[prop], value if isinstance(value, str) else bool(value)))


def changes(kind):
    """What changed, without repeats. UI Automation can give a client the same event twice when it was only sent once:
    a small window without XAML, which sent each of its events once, had all of them arrive twice too."""
    return sorted({(name, value) for name, which, value in events if which == kind})


def press(vk):
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


def opened():
    """Windows Terminal with the program in it, once the program's tree is there. Kill it afterwards."""
    global window
    proc = subprocess.Popen([str(exe), sys.executable, str(here / "console.py"), str(here / "text_field.py")])
    try:
        ours = uia.CreateAndCondition(uia.CreatePropertyCondition(U.UIA_ProcessIdPropertyId, proc.pid),
                                      uia.CreatePropertyCondition(U.UIA_ClassNamePropertyId, "CASCADIA_HOSTING_WINDOW_CLASS"))
        window = until(lambda: uia.GetRootElement().FindFirst(U.TreeScope_Children, ours) or None, 60)
        if not window:
            raise SystemExit("Windows Terminal didn't open")
        press(0xFF)  # Windows only lets a program that had the last input change the foreground window
        ctypes.windll.user32.SetForegroundWindow(window.CurrentNativeWindowHandle)
        until(lambda: find(U.UIA_ClassNamePropertyId, "TermControl", window), 30).SetFocus()
        if not until(lambda: node(6), 20):
            raise SystemExit("the program's tree didn't arrive")
        return proc
    except BaseException:
        proc.kill()
        raise


exe = pathlib.Path(sys.argv[1]).resolve()
proc = opened()
try:
    check("a field with one line is as before", field(2), ("Summary", True, "edit", "", True, False, ""))
    check("one with several says so", field(3), ("Description", True, "multi-line edit", "Optional", True, False, ""))
    check("also when it's read-only", field(4), ("Log", True, "multi-line edit", "", True, True, "a\nb"))
    check("or disabled", field(5), ("Notes", True, "multi-line edit", "", False, False, "c\nd"))
    check("a button doesn't", node(6).CurrentLocalizedControlType, "button")
    check("a switch that's on says that it's a switch", toggle(7), ("Line numbers", True, "toggle switch", True))
    check("and so does one that's off", toggle(8), ("Word wrap", True, "toggle switch", False))
    check("a toggle button doesn't", toggle(9), ("Bold", True, "button", True))
    check("a radio button that isn't checked can be selected, not toggled", radio(11), ("Light", True, False, "Theme", []))
    check("one that's checked is selected", radio(12), ("Dark", True, True, "Theme", []))
    check("and is what its group has selected", selected(10), ["Dark"])
    # node() looks in the control view, which is the one that screen readers use.
    check("a paragraph that only holds others together is left out", node(13), None)
    everything = [*range(2, 11), 20, 21, 22, 14, 15, 16, 17, 50, 19]
    check("and what's in it is in its place, in order", inside(1), everything)
    check("also in the content view", inside(1, "Content"), everything)
    check("the words before a link are text", text(20), ("You can ", True))
    check("and so are those after it", text(22), (" in between.", True))
    check("a paragraph with only its own words is text", text(14), ("Only text.", True))
    check("and so is one with a label", text(15), ("Both versions stay.", True))
    check("which still has its link", inside(15), [23])
    check("a list item has what's in its paragraph", inside(30), [32, 33])
    check("and so does a cell", inside(41), [43, 44])
    check("a live paragraph's text is still there", text(50), ("Synced", True))
    check("a list item without a label is called what's in it", item(65), ("Dark mode", True, 2, 4))
    check("also when there's a list in it", item(60), ("Sync is faster Only changed notes are sent", True, 1, 4))
    check("and so is an item in that list", item(63), ("Only changed notes are sent", True, 1, 1))
    check("or a link in it", item(67), ("See the guide", True, 3, 4))
    check("one with a label is called that", item(71), ("Search", True, 4, 4))
    for view in ("Control", "Content"):
        check(f"text that's in the item's name isn't read again ({view})", [inside(id, view) for id in (65, 60, 63, 67)], [[], [62], [], [70]])
        check(f"but text that isn't in it is still there ({view})", inside(71, view), [72])
    check("what's in a field is valid until the program says it isn't", valid(2), (True, ""))
    handler = Events()
    uia.AddPropertyChangedEventHandlerNativeArray(window, U.TreeScope_Subtree, None, handler, (ctypes.c_int * len(KINDS))(*KINDS), len(KINDS))
    time.sleep(1)
    press(ord("I"))
    until(lambda: changes("valid"))
    time.sleep(1)
    check("then it isn't, and the help text says why", valid(2), (False, "Enter a summary"))
    check("and it says that it changed, while it has the focus", changes("valid"), [("Summary", False)])
    check("and that it's enabled, which it was already, for NVDA", changes("enabled"), [("Summary", True)])
    press(ord("T"))
    now = "Sync is instant Only changed notes are sent"
    check("a change in the text of a list item changes the item's name", until(lambda: (now, now) in changes("name")), True)
    check("which is what it says then", item(60)[0], now)
finally:
    uia.RemoveAllEventHandlers()
    proc.kill()
    proc.wait()

# In a language without a translation, it keeps the word that XAML has. The language is a setting, and only a
# portable copy has its settings beside it. Anyone else's stay as they are.
if (exe.parent / ".portable").exists():
    settings = exe.parent / "settings" / "settings.json"
    before = settings.read_bytes() if settings.exists() else None
    settings.parent.mkdir(exist_ok=True)
    settings.write_text('{ "language": "de-DE" }', encoding="utf-8")
    try:
        proc = opened()
        try:
            check("the terminal is in German", find(U.UIA_ClassNamePropertyId, "TermControl", window).CurrentLocalizedControlType, "Terminal")
            check("where a field with several lines has the usual word", node(3).CurrentLocalizedControlType, node(2).CurrentLocalizedControlType)
            check("and so does a switch", node(7).CurrentLocalizedControlType, node(6).CurrentLocalizedControlType)
        finally:
            proc.kill()
            proc.wait()
    finally:
        settings.unlink(missing_ok=True) if before is None else settings.write_bytes(before)
else:
    print("skip  other languages, because this isn't a portable copy")
print(f"{failures} failed")
sys.exit(1 if failures else 0)

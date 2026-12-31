// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

// Connects OSC 508 (https://osc508.github.io/spec/) to the terminal. The protocol is in
// src/terminal/osc508, and what assistive technology sees is in TerminalControl.

#include "pch.h"
#include "Terminal.hpp"

using namespace Microsoft::Terminal::Core;
using namespace Microsoft::Console;

// Everything in the sequences is ASCII. Anything else becomes a character that isn't valid in them.
static std::string narrow(const std::wstring_view str)
{
    std::string result(str.size(), '\0');
    std::ranges::transform(str, result.begin(), [](const wchar_t ch) {
        return ch < 0x80 ? static_cast<char>(ch) : '?';
    });
    return result;
}

static std::wstring widen(const std::string_view str)
{
    return { str.begin(), str.end() };
}

void Terminal::SetSemanticTreeMode(const int mode, const bool enable)
{
    _assertLocked();
    _semanticTree.set_mode(mode, enable, _inAltBuffer(), GetTickCount64());
    _semanticTreeAfter();
}

// How long the screen's text waits for a program that asked about the mode to turn it on, and then for its first tree
static constexpr uint32_t askedHold = 500;
static constexpr uint32_t startedHold = 1000;

int Terminal::GetSemanticTreeMode(const int mode) const noexcept
{
    _assertLocked();
    // Only a program that can describe its interface asks. Many draw it before they read the answer, and
    // a screen reader would start on that.
    if (mode == Osc508::Session::k_mode_session && !_semanticTree.enabled() && _pfnSemanticTreeChanged)
    {
        try
        {
            _pfnSemanticTreeChanged(askedHold);
        }
        CATCH_LOG();
    }
    return _semanticTree.mode_value(mode);
}

void Terminal::SemanticTreeSequence(const std::wstring_view string)
{
    _assertLocked();
    _semanticTreeSynchronize();
    // The parser doesn't say if the sequence ended with BEL or ST, so this counts the shorter one.
    // With ESC ] and "508;" that's seven more than the string.
    _semanticTree.sequence(narrow(string), string.size() + 7, GetTickCount64());
    _semanticTreeAfter();
}

void Terminal::EndSemanticTree()
{
    _assertLocked();
    _semanticTree.end();
    _semanticTreeAfter();
}

// A program can draw a frame and describe it between setting and resetting DEC mode 2026. The renderer
// waits for the end of it, and so does the tree (§8.5).
void Terminal::SynchronizedOutputChanged()
{
    _assertLocked();
    if (_semanticTreeSynchronize())
    {
        _semanticTreeAfter();
    }
}

// Follows the mode, and returns whether that let something go. The renderer resets the mode by itself if a
// frame takes too long, without telling anyone, so this is called whenever something looks at the tree.
bool Terminal::_semanticTreeSynchronize()
{
    const auto isSet = _renderSettings.GetRenderMode(RenderSettings::Mode::SynchronizedOutput);
    const auto letsGo = !isSet && _semanticTree.has_held();
    if (isSet != _semanticTree.is_synchronized())
    {
        _semanticTree.set_synchronized(isSet);
    }
    return letsGo;
}

// Remembers the tree and where it is. Bounds are relative to the program's region, which the cursor's row
// places (§7.5).
void Terminal::_semanticTreePlace()
{
    _semanticTreeSeen = _semanticTree.tree();
    if (_semanticTreeSeen)
    {
        const auto& region = _semanticTreeSeen->region;
        _semanticTreeTop = region ? _activeBuffer().GetCursor().GetPosition().y - gsl::narrow_cast<til::CoordType>(region->cursor) :
                                    _GetMutableViewport().Top();
    }
}

// Sends what the session wants to say, and tells the UI if there's something new to show. The UI
// thread picks it up later, so many updates in a row cost it one refresh.
void Terminal::_semanticTreeAfter()
{
    if (const auto replies = _semanticTree.take_replies(); !replies.empty())
    {
        ReturnResponse(widen(replies));
    }
    const auto wasEnabled = std::exchange(_semanticTreeWasEnabled, _semanticTree.enabled());
    const auto started = _semanticTree.enabled() && !wasEnabled;
    std::optional<uint32_t> hold;
    if (_semanticTree.tree())
    {
        hold = _semanticTree.tree()->supplement ? 0 : startedHold;
    }
    else if (started || !_semanticTree.enabled())
    {
        hold = started ? startedHold : 0;
    }
    if (_semanticTree.tree() != _semanticTreeSeen || _semanticTree.has_announcements())
    {
        _semanticTreePlace();
        if (_pfnSemanticTreeChanged)
        {
            _pfnSemanticTreeChanged(hold);
        }
    }
    else if (_pfnSemanticTreeChanged && _semanticTree.enabled())
    {
        // The modes for actions may have changed.
        _pfnSemanticTreeChanged(hold);
    }
}

void Terminal::SetSemanticTreeChangedCallback(std::function<void(std::optional<uint32_t>)> pfn) noexcept
{
    _pfnSemanticTreeChanged.swap(pfn);
}

Terminal::SemanticTree Terminal::TakeSemanticTree()
{
    _assertLocked();
    if (_semanticTreeSynchronize())
    {
        // Anything to send to the program goes with the next poll.
        _semanticTreePlace();
    }
    return {
        .tree = _semanticTree.tree(),
        .announcements = _semanticTree.take_announcements(),
        .top = _semanticTreeTop - _VisibleStartIndex(),
        .enabled = _semanticTree.enabled(),
        .numericActions = _semanticTree.mode_value(Osc508::Session::k_mode_numeric_actions) == 1,
        .textActions = _semanticTree.mode_value(Osc508::Session::k_mode_text_actions) == 1,
        .waitsForFrame = _semanticTree.has_held(),
    };
}

std::wstring Terminal::WantSemanticTree()
{
    _assertLocked();
    _semanticTree.set_wanted(GetTickCount64());
    return widen(_semanticTree.take_replies());
}

std::wstring Terminal::PollSemanticTree()
{
    _assertLocked();
    _semanticTree.poll(GetTickCount64());
    return widen(_semanticTree.take_replies());
}

std::wstring Terminal::SemanticTreeAction(const uint32_t id, const std::string_view name, const uint16_t custom) const
{
    _assertLocked();
    return widen(_semanticTree.action(id, name, custom));
}

std::wstring Terminal::SemanticTreeSetValue(const uint32_t id, const std::string_view value) const
{
    _assertLocked();
    return widen(_semanticTree.set_value(id, value));
}

std::wstring Terminal::SemanticTreeSetValue(const uint32_t id, const double value) const
{
    _assertLocked();
    return widen(_semanticTree.set_value(id, value));
}

std::wstring Terminal::SemanticTreeSetSelection(const uint32_t id, const uint32_t anchor, const uint32_t focus) const
{
    _assertLocked();
    return widen(_semanticTree.set_selection(id, anchor, focus));
}

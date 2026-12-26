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

int Terminal::GetSemanticTreeMode(const int mode) const noexcept
{
    _assertLocked();
    return _semanticTree.mode_value(mode);
}

void Terminal::SemanticTreeSequence(const std::wstring_view string)
{
    _assertLocked();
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
    std::optional<bool> replaces;
    if (_semanticTree.tree())
    {
        replaces = !_semanticTree.tree()->supplement;
    }
    else if (started || !_semanticTree.enabled())
    {
        replaces = started;
    }
    if (_semanticTree.tree() != _semanticTreeSeen || _semanticTree.has_announcements())
    {
        _semanticTreeSeen = _semanticTree.tree();
        if (_semanticTreeSeen)
        {
            // Bounds are relative to the program's region, which the cursor's row places (§7.5).
            const auto& region = _semanticTreeSeen->region;
            _semanticTreeTop = region ? _activeBuffer().GetCursor().GetPosition().y - gsl::narrow_cast<til::CoordType>(region->cursor) :
                                        _GetMutableViewport().Top();
        }
        if (_pfnSemanticTreeChanged)
        {
            _pfnSemanticTreeChanged(replaces);
        }
    }
    else if (_pfnSemanticTreeChanged && _semanticTree.enabled())
    {
        // The modes for actions may have changed.
        _pfnSemanticTreeChanged(replaces);
    }
}

void Terminal::SetSemanticTreeChangedCallback(std::function<void(std::optional<bool>)> pfn) noexcept
{
    _pfnSemanticTreeChanged.swap(pfn);
}

Terminal::SemanticTree Terminal::TakeSemanticTree()
{
    _assertLocked();
    return {
        .tree = _semanticTree.tree(),
        .announcements = _semanticTree.take_announcements(),
        .top = _semanticTreeTop - _VisibleStartIndex(),
        .enabled = _semanticTree.enabled(),
        .numericActions = _semanticTree.mode_value(Osc508::Session::k_mode_numeric_actions) == 1,
        .textActions = _semanticTree.mode_value(Osc508::Session::k_mode_text_actions) == 1,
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

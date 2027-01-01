// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Moving through the text of a field, the way UI Automation's text ranges do:
 * https://learn.microsoft.com/windows/win32/winauto/uiauto-uiautomationtextunits
 * Offsets count UTF-16 units. Nothing here knows about Windows.
 */

#pragma once

#include <algorithm>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Microsoft::Console::Osc508
{
    enum class Unit
    {
        eCHARACTER,
        eWORD,
        eLINE,
        eALL
    };

    /* A field's text, and where the characters in it start: what a user
     * takes for one character can be several code points. */
    struct FieldText
    {
        std::wstring text;
        std::vector<size_t> characters;

        std::vector<size_t> starts(Unit unit) const
        {
            if (unit == Unit::eCHARACTER)
                return characters;
            auto result = std::vector<size_t>{ 0 };
            if (unit == Unit::eALL)
                return result;
            auto const space = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\n' || c == 0x3000; };
            for (auto i = size_t{ 1 }; i <= text.size(); ++i)
            {
                /* The line after a newline at the end is empty, but it's there. */
                auto const line = text[i - 1] == L'\n';
                auto const word = i < text.size() && (line || (space(text[i - 1]) && !space(text[i])));
                if (unit == Unit::eLINE ? line : word)
                    result.push_back(i);
            }
            return result;
        }
    };

    struct TextRange
    {
        size_t start{ 0 };
        size_t end{ 0 };

        bool operator==(TextRange const&) const = default;

        /* The program may have changed the text since the range was made. */
        void clamp(FieldText const& field)
        {
            start = std::min(start, field.text.size());
            end = std::clamp(end, start, field.text.size());
        }

        /* The whole unit that the start is in. After the last character or
         * word there's nothing to be in, so the range is empty there. */
        void expand(FieldText const& field, Unit unit)
        {
            clamp(field);
            auto const size = field.text.size();
            if (start == size && (unit == Unit::eCHARACTER || unit == Unit::eWORD))
            {
                end = start;
                return;
            }
            auto const starts = field.starts(unit);
            auto const next = std::ranges::upper_bound(starts, start);
            end = next == starts.end() ? size : *next;
            start = next == starts.begin() ? 0 : *(next - 1);
        }

        /* Returns how many units it moved, less than @count at either end. */
        int move(FieldText const& field, Unit unit, int count)
        {
            clamp(field);
            auto const empty = start == end;
            if (!empty)
                expand(field, unit);
            /* Only an empty range can be after the last character. */
            auto const moved = step(field, unit, count, empty, start);
            if (moved || empty)
                end = start;
            if (moved && !empty)
                expand(field, unit);
            return moved;
        }

        int move_start(FieldText const& field, Unit unit, int count)
        {
            clamp(field);
            auto const moved = step(field, unit, count, true, start);
            end = std::max(start, end);
            return moved;
        }

        int move_end(FieldText const& field, Unit unit, int count)
        {
            clamp(field);
            auto const moved = step(field, unit, count, true, end);
            start = std::min(start, end);
            return moved;
        }

    private:
        static int step(FieldText const& field, Unit unit, int count, bool to_end, size_t& at)
        {
            auto stops = field.starts(unit);
            if (to_end && (stops.empty() || stops.back() != field.text.size()))
                stops.push_back(field.text.size());
            auto moved = 0;
            for (; moved < count; ++moved)
            {
                auto const next = std::ranges::upper_bound(stops, at);
                if (next == stops.end())
                    break;
                at = *next;
            }
            for (; moved > count; --moved)
            {
                auto const next = std::ranges::lower_bound(stops, at);
                if (next == stops.begin())
                    break;
                at = *(next - 1);
            }
            return moved;
        }
    };

    /* The program counts code points (§7.8), and Windows UTF-16 units. */
    inline size_t utf16_offset(std::wstring_view text, size_t code_points) noexcept
    {
        auto i = size_t{ 0 };
        for (; i < text.size() && code_points; --code_points)
            i += i + 1 < text.size() && (text[i] & 0xfc00) == 0xd800 && (text[i + 1] & 0xfc00) == 0xdc00 ? 2 : 1;
        return i;
    }

    inline uint32_t code_point_offset(std::wstring_view text, size_t offset) noexcept
    {
        auto count = uint32_t{ 0 };
        for (auto i = size_t{ 0 }; i < std::min(offset, text.size()); ++count)
            i += i + 1 < text.size() && (text[i] & 0xfc00) == 0xd800 && (text[i + 1] & 0xfc00) == 0xdc00 ? 2 : 1;
        return count;
    }

    /* When to say something that keeps changing (§11.2, §12.7). What follows a
     * key press is an answer to it, so that's said at once. Anything else waits
     * a second after the last time, or it would never stop talking. */
    struct Pace
    {
        static constexpr uint64_t k_gap_after_key = 100;
        static constexpr uint64_t k_gap = 1000;

        std::optional<uint64_t> said_at;

        /* How long to wait, in milliseconds. */
        uint64_t wait(uint64_t now, uint64_t key_at) const noexcept
        {
            if (!said_at)
                return 0;
            auto const next = *said_at + (key_at > *said_at ? k_gap_after_key : k_gap);
            return next > now ? next - now : 0;
        }
    };

    /* How long what a program has to say waits after the focus has moved, because
     * a screen reader would cut it off to say what has the focus now. When the
     * focus leaves a menu, JAWS only starts on that after 250 to 300 ms. */
    struct FocusGap
    {
        static constexpr uint64_t k_gap = 150;
        static constexpr uint64_t k_gap_after_menu = 500;

        uint64_t until = 0;

        /* An earlier wait still holds when the focus moves on during it. */
        void moved(uint64_t now, bool leaves_menu) noexcept
        {
            until = std::max(until, now + (leaves_menu ? k_gap_after_menu : k_gap));
        }

        /* How long to wait, in milliseconds. */
        uint64_t wait(uint64_t now) const noexcept
        {
            return until > now ? until - now : 0;
        }
    };

} // namespace Microsoft::Console::Osc508

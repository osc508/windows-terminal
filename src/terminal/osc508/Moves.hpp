// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* What to say when a key such as j moves the caret of a text field. Screen readers read the text at the caret
 * after the arrow keys and their like, and take a letter for typing. Nothing here knows about Windows or reads
 * a clock. Text is UTF-8, and offsets are in bytes unless they come from a program. */

#pragma once

#include "Osc508.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Microsoft::Console::Osc508
{
    /* Where a caret has moved to without an edit */
    enum class Move
    {
        eNONE,
        eCHARACTER,
        eWORD,
        eLINE,
        eSCROLLED, /* to a line of another part of the same text */
    };

    /* What a screen reader makes of a key */
    enum class KeyKind
    {
        eMOVES, /* reads where the caret is, or doesn't expect it to have moved */
        eEDITS, /* such as Enter, which can bring a new line and scroll the text */
        eOTHER,
    };

    /* The program counts code points (§7.8). */
    inline size_t byte_offset(std::string_view text, size_t code_points) noexcept
    {
        auto i = size_t{ 0 };
        for (; i < text.size() && code_points; --code_points)
            for (++i; i < text.size() && (text[i] & 0xc0) == 0x80;)
                ++i;
        return i;
    }

    /* Whether @after is another part of the text that @before is a part of: the same lines, further up or
     * down, or none of them after a jump. */
    inline bool is_scrolled(std::string_view before, std::string_view after)
    {
        /* More than any window shows. It keeps this from taking long. */
        constexpr auto k_max_lines = size_t{ 1000 };

        auto const split = [](std::string_view str) {
            auto lines = std::vector<std::string_view>{};
            /* The end of the last line isn't one more. */
            if (str.ends_with('\n'))
                str.remove_suffix(1);
            while (lines.size() <= k_max_lines)
            {
                auto const end = str.find('\n');
                lines.push_back(str.substr(0, end));
                if (end == str.npos)
                    break;
                str.remove_prefix(end + 1);
            }
            return lines;
        };
        auto const a = split(before), b = split(after);
        if (a.size() > k_max_lines || b.size() > k_max_lines)
            return false;

        /* Half of the lines have to be the same, or two that aren't empty, as paging leaves little more.
         * Empty lines alone say nothing about where they're from. */
        auto const most = std::max(a.size(), b.size());
        auto const overlaps = [&](auto const& upper, auto const& lower) {
            for (auto by = size_t{ 1 }; by < upper.size(); ++by)
            {
                auto const same = std::min(upper.size() - by, lower.size());
                auto const from = upper.begin() + by;
                if (!std::equal(from, from + same, lower.begin()))
                    continue;
                auto const filled = std::count_if(from, from + same, [](auto line) { return !line.empty(); });
                if (filled >= (same * 2 >= most ? 1 : 2))
                    return true;
            }
            return false;
        };
        if (overlaps(a, b) || overlaps(b, a))
            return true;

        /* A jump further away leaves nothing in common but lines that a text has many of, such as a closing
         * bracket. An edit leaves most lines, if perhaps in other places. */
        if (a.size() < 3 || b.size() < 3)
            return false;
        auto const known = std::set<std::string_view>(a.begin(), a.end());
        auto filled = size_t{ 0 }, same = size_t{ 0 };
        for (auto const line : b)
        {
            if (line.empty())
                continue;
            ++filled;
            same += known.contains(line);
        }
        return same * 4 < filled;
    }

    /* Whether only one line is different, with as many lines as before. Typing and deleting leave the caret
     * where the change ends, so what's after @caret is compared first. */
    inline bool is_edit_in_line(std::string_view before, std::string_view after, size_t caret) noexcept
    {
        auto const same_end = [&](size_t most) {
            auto n = size_t{ 0 };
            while (n < most && before[before.size() - 1 - n] == after[after.size() - 1 - n])
                ++n;
            return n;
        };
        auto const shorter = std::min(before.size(), after.size());
        auto const after_caret = same_end(std::min(shorter, after.size() - std::min(caret, after.size())));
        auto start = size_t{ 0 };
        while (start < shorter - after_caret && before[start] == after[start])
            ++start;
        auto const end = same_end(shorter - start);
        return before.substr(start, before.size() - start - end).find('\n') == before.npos &&
               after.substr(start, after.size() - start - end).find('\n') == after.npos;
    }

    /* Programs with a long text only send the part of it that's shown, so a caret that moves past the edge
     * changes the text too. */
    inline Move find_move(std::string_view before, size_t old_caret, std::string_view after, size_t caret)
    {
        if (before != after)
        {
            /* Typing among lines that are alike can look like scrolling, but it stays within its line. */
            if (is_edit_in_line(before, after, caret))
                return Move::eNONE;
            return is_scrolled(before, after) ? Move::eSCROLLED : Move::eNONE;
        }

        old_caret = std::min(old_caret, before.size());
        caret = std::min(caret, after.size());
        if (old_caret == caret)
            return Move::eNONE;
        auto const first = std::min(old_caret, caret), last = std::max(old_caret, caret);
        auto const between = after.substr(first, last - first);
        if (between.find('\n') != between.npos)
            return Move::eLINE;
        return byte_offset(between, 1) == between.size() ? Move::eCHARACTER : Move::eWORD;
    }

    /* The character, word or line at the caret, without the end of the line. */
    inline std::string text_at(std::string_view text, size_t caret, Move move)
    {
        caret = std::min(caret, text.size());
        auto const before = caret ? text.rfind('\n', caret - 1) : text.npos;
        auto const start = before == text.npos ? 0 : before + 1;
        auto const line = text.substr(start, text.find('\n', caret) - start);
        auto const at = caret - start;
        if (move == Move::eCHARACTER)
            return std::string{ line.substr(at, byte_offset(line.substr(at), 1)) };
        if (move == Move::eWORD && at < line.size() && line[at] != ' ' && line[at] != '\t')
        {
            auto const space = at ? line.find_last_of(" \t", at - 1) : line.npos;
            auto const from = space == line.npos ? 0 : space + 1;
            return std::string{ line.substr(from, line.find_first_of(" \t", at) - from) };
        }
        return move == Move::eWORD ? std::string{ line.substr(at, 1) } : std::string{ line };
    }

    /* Decides what to say about the moves in the field with the focus, and when. */
    class MoveWatch
    {
    public:
        struct Said
        {
            Move move;
            std::string text;
        };

        void key(KeyKind key, uint64_t now) noexcept
        {
            m_key = key;
            m_key_at = now;
            m_key_pending = true;
            if (key == KeyKind::eMOVES)
                m_move = Move::eNONE;
        }

        /* Another field has the focus, or none. */
        void clear() noexcept { m_move = Move::eNONE; }

        /* The program sent the field again. Both have to be text that a caret can move through. */
        void changed(Node const& before, Node const& node, uint64_t now)
        {
            if (!before.sel || !node.sel)
                return clear();
            auto const& old = before.value ? *before.value : k_empty;
            auto const& text = node.value ? *node.value : k_empty;
            if (before.sel->anchor == node.sel->anchor && before.sel->focus == node.sel->focus && old == text)
                return;
            auto const waiting = std::exchange(m_move, Move::eNONE);

            /* The first thing that a key does can take a while to get here over a slow connection. What comes
             * long after that is the program's doing. */
            auto const limit = std::exchange(m_key_pending, false) ? k_first_change : k_later_change;
            if (m_key == KeyKind::eMOVES || now - m_key_at > limit)
                return;
            /* Screen readers say what is selected by themselves. */
            if (node.is_protected || node.sel->anchor != node.sel->focus)
                return;

            /* A block cursor stands on the last character of what was selected. */
            auto const old_caret = before.sel->focus - (before.sel->focus > before.sel->anchor ? 1 : 0);
            auto const caret = byte_offset(text, node.sel->focus);
            auto const move = find_move(old, byte_offset(old, old_caret), text, caret);
            /* A new line at the bottom looks like scrolling. */
            if (move == Move::eNONE || (move == Move::eSCROLLED && m_key == KeyKind::eEDITS))
                return;

            /* The first move is said at once. When more follow quickly, such as while j is held down, only the
             * last one is, once the caret rests. Or a screen reader would go on with all the lines in between,
             * long after the key was let go. */
            m_due = waiting != Move::eNONE || (m_moved_at && now < *m_moved_at + k_quick) ? now + k_rest : now;
            m_moved_at = now;
            m_move = std::max(move, waiting);
        }

        /* How long until take() has something, in milliseconds, or nothing if it won't. */
        std::optional<uint64_t> wait(uint64_t now) const noexcept
        {
            if (m_move == Move::eNONE)
                return std::nullopt;
            return m_due > now ? m_due - now : 0;
        }

        /* Whether the caret keeps moving, so that events about the field can wait until take() too. Narrator
         * goes through each one, and would only get to the line where the caret stops seconds later. */
        bool holds_events(uint64_t now) const noexcept { return wait(now).value_or(0) > 0; }

        /* What's at the caret of the field with the focus now. */
        std::optional<Said> take(Node const& node, uint64_t now)
        {
            if (wait(now) != 0)
                return std::nullopt;
            auto const move = std::exchange(m_move, Move::eNONE);
            if (!node.sel)
                return std::nullopt;
            auto const& text = node.value ? *node.value : k_empty;
            return Said{ move, text_at(text, byte_offset(text, node.sel->focus), move) };
        }

    private:
        static constexpr uint64_t k_first_change = 5000;
        static constexpr uint64_t k_later_change = 1000;
        static constexpr uint64_t k_quick = 250;
        static constexpr uint64_t k_rest = 150;
        inline static std::string const k_empty{};

        KeyKind m_key{ KeyKind::eMOVES };
        uint64_t m_key_at{ 0 };
        bool m_key_pending{ false }; /* nothing has changed since the key */
        Move m_move{ Move::eNONE };
        std::optional<uint64_t> m_moved_at{};
        uint64_t m_due{ 0 };
    };

} // namespace Microsoft::Console::Osc508

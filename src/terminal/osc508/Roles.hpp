// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Roles that UI Automation has no control type for. They're groups or text there, and only a word of their
 * own says which one they are, https://www.w3.org/TR/core-aam/. Nothing here knows about Windows. */

#pragma once

#include "Osc508.hpp"

#include <string_view>

namespace Microsoft::Console::Osc508
{
    enum class RoleWord
    {
        eNONE,
        eREGION,
        eALERT,
        eLOG,
        eTIMER,
        eNOTE,
        eFIGURE,
        eCODE,
    };

    /* Whether the program gave it a name matters for a region. One without a name is only a group, and no
     * place to jump to. */
    inline RoleWord role_word(std::string_view const role, bool const is_named) noexcept
    {
        return role == "region" ? (is_named ? RoleWord::eREGION : RoleWord::eNONE) :
               role == "alert"  ? RoleWord::eALERT :
               role == "log"    ? RoleWord::eLOG :
               role == "timer"  ? RoleWord::eTIMER :
               role == "note"   ? RoleWord::eNOTE :
               role == "figure" ? RoleWord::eFIGURE :
               role == "code"   ? RoleWord::eCODE :
                                  RoleWord::eNONE;
    }

    /* Whether its value is something to read even without a name, such as the time of a timer. Without this
     * it would be a group with nothing to say, which screen readers are never shown. */
    inline bool is_group_with_value(Node const& node) noexcept
    {
        return node.value && !node.value->empty() &&
               (node.role == "log" || node.role == "timer" || node.role == "note" || node.role == "figure");
    }

    /* Whether it's a log that the program says nothing about the liveness of. It's marked polite, as in browsers,
     * but that's only a mark: what's announced depends on Node::liveness(), which is off for it, because
     * announcing a log would say all of it again for each new line. */
    inline bool is_log_by_default(Node const& node) noexcept
    {
        return node.role == "log" && !node.live;
    }

} // namespace Microsoft::Console::Osc508

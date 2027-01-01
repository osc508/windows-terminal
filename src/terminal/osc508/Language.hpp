// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Which language something is in. Nothing here knows about Windows. */

#pragma once

#include "Osc508.hpp"

#include <string>
#include <unordered_map>

namespace Microsoft::Console::Osc508
{
    /* The tag that the node says, or else the nearest one around it that says any. Empty if none does.
     * @parents has what each node is in. */
    inline std::string language_of(Tree const& tree, std::unordered_map<uint32_t, uint32_t> const& parents, uint32_t id)
    {
        while (auto const node = tree.get(id))
        {
            if (node->lang && !node->lang->empty())
                return *node->lang;
            auto const parent = parents.find(id);
            if (parent == parents.end())
                break;
            id = parent->second;
        }
        return {};
    }

} // namespace Microsoft::Console::Osc508

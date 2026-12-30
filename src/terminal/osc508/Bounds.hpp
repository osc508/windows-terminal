// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Where a node is, in cells. Nothing here knows about UI Automation.
 *
 * Programs don't have to say where a node is. One that doesn't is where the nodes inside it are, or else
 * where the nearest node around it is. A table's row often has bounds when its cells don't, and a highlight
 * around the row says more than one around everything.
 */

#pragma once

#include "Osc508.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace Microsoft::Console::Osc508
{
    /* [col, row, cols, rows] from the top left of the program's region, or nothing if neither the node, nor
     * anything in it, nor anything around it says where it is.
     *
     * @is_shown says whether the node with an id is there for screen readers, and @parent_of gets from a
     * node's id to its parent's, or 0. */
    template<typename IsShown, typename ParentOf>
    std::optional<std::array<int, 4>> bounds_of(Tree const& tree, uint32_t id, IsShown&& is_shown, ParentOf&& parent_of)
    {
        auto result = std::optional<std::array<int, 4>>{};
        auto todo = std::vector<uint32_t>{ id };
        while (!todo.empty())
        {
            auto const node = tree.get(todo.back());
            todo.pop_back();
            if (!node || !is_shown(node->id))
                continue;
            if (!node->bounds)
            {
                todo.insert(todo.end(), node->children.begin(), node->children.end());
                continue;
            }
            auto const& more = *node->bounds;
            if (!result)
            {
                result = more;
                continue;
            }
            auto& all = *result;
            auto const right = std::max(all[0] + all[2], more[0] + more[2]);
            auto const bottom = std::max(all[1] + all[3], more[1] + more[3]);
            all[0] = std::min(all[0], more[0]);
            all[1] = std::min(all[1], more[1]);
            all[2] = right - all[0];
            all[3] = bottom - all[1];
        }
        for (auto next = parent_of(id); !result && next; next = parent_of(next))
            if (auto const node = tree.get(next))
                result = node->bounds;
        return result;
    }
}

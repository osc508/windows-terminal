// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Gives the text of an alert, log, timer, note or figure to a text node inside it. Nothing here knows about
 * Windows.
 *
 * They're groups in UI Automation, and Narrator doesn't say the value of a group, or read one that has a name
 * and nothing in it. In a browser their text is an element of its own, which every screen reader reads. */

#pragma once

#include "Osc508.hpp"
#include "Roles.hpp"

#include <memory>

namespace Microsoft::Console::Osc508
{
    /* The id of the text inside the node with this id. Programs can use any id, but hardly do such large ones. */
    constexpr uint32_t group_text_id(uint32_t const id) noexcept
    {
        return id ^ 0x80000000u;
    }

    /* The text inside a node that its value was moved to, or nullptr. A program that sends the same thing by
     * itself means the same with it. */
    inline Node const* group_text(Tree const& tree, Node const& node) noexcept
    {
        if (role_word(node.role, false) == RoleWord::eNONE || node.children.empty() || node.children.front() != group_text_id(node.id))
            return nullptr;
        auto const text = tree.get(node.children.front());
        return text && text->role == "text" ? text : nullptr;
    }

    /* Whether the value should be moved. What the user can move the focus to keeps it, because a screen reader
     * says the value of what has the focus, and what changes about it, but not the text inside it. So does
     * text with a caret, which is read through the text pattern. */
    inline bool has_text_to_move(Tree const& tree, Node const& node) noexcept
    {
        auto const is_group = is_group_with_value(node) || (node.role == "alert" && node.value && !node.value->empty());
        return is_group && !node.sel && node.actions.empty() && node.id != tree.focus && !tree.get(group_text_id(node.id));
    }

    /* The tree with the values moved. It's the same one if there are none to move. */
    inline std::shared_ptr<Tree const> with_group_text(std::shared_ptr<Tree const> const& tree)
    {
        auto result = std::shared_ptr<Tree>{};
        if (!tree)
            return tree;
        for (auto const& [id, node] : tree->nodes)
        {
            if (!has_text_to_move(*tree, *node))
                continue;
            if (!result)
                result = std::make_shared<Tree>(*tree);
            auto group = std::make_shared<Node>(*node);
            auto text = std::make_shared<Node>();
            text->id = group_text_id(id);
            text->role = "text";
            text->value.swap(group->value);
            text->lang = node->lang;
            text->bounds = node->bounds;
            group->children.insert(group->children.begin(), text->id);
            result->nodes[text->id] = std::move(text);
            result->nodes[id] = std::move(group);
        }
        return result ? result : tree;
    }

} // namespace Microsoft::Console::Osc508

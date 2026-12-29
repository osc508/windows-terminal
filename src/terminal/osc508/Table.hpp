// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Which cell of a table is where, and which headers belong to it. Nothing here knows about UI Automation.
 *
 * Programs say where a cell is with row and col, which count from 0 (§7.3). Where they don't, a cell comes
 * after the one before it. A column header heads every cell in its column, and a row header every cell in
 * its row. The protocol has no cells that span several rows or columns, and no other way to name a header.
 */

#pragma once

#include "Osc508.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace Microsoft::Console::Osc508
{
    class Table
    {
    public:
        struct Cell
        {
            uint32_t id;
            uint32_t row;
            uint32_t col;
            bool column_header;
            bool row_header;
        };

        static bool is_table(std::string_view role) noexcept
        {
            return role == "table" || role == "grid";
        }

        static bool is_cell(std::string_view role) noexcept
        {
            return role == "cell" || role == "gridcell" || role == "columnheader" || role == "rowheader";
        }

        /* The table that a cell is in, given a way to get from a node's id to its parent's, or 0. */
        template<typename ParentOf>
        static uint32_t around(Tree const& tree, uint32_t id, ParentOf&& parent_of)
        {
            auto const cell = tree.get(id);
            if (!cell || !is_cell(cell->role))
                return 0;
            for (auto next = parent_of(id); next; next = parent_of(next))
            {
                auto const node = tree.get(next);
                if (!node || is_cell(node->role))
                    return 0;
                if (is_table(node->role))
                    return next;
            }
            return 0;
        }

        Table() = default;

        Table(Tree const& tree, uint32_t id)
        {
            auto const node = tree.get(id);
            if (!node || !is_table(node->role))
                return;
            add_rows(tree, *node);
            /* Long tables say how big they are, because they don't send every row. */
            rows = std::max(node->rows.value_or(0), m_rows);
            cols = std::max(node->cols.value_or(0), m_cols);
        }

        Cell const* find(uint32_t id) const noexcept
        {
            auto const it = std::ranges::find(cells, id, &Cell::id);
            return it == cells.end() ? nullptr : &*it;
        }

        Cell const* at(uint32_t row, uint32_t col) const noexcept
        {
            auto const it = std::ranges::find_if(cells, [&](auto const& c) { return c.row == row && c.col == col; });
            return it == cells.end() ? nullptr : &*it;
        }

        /* All of the table's column headers, or row headers. */
        std::vector<uint32_t> column_headers() const
        {
            return ids([](auto const& c) { return c.column_header; });
        }

        std::vector<uint32_t> row_headers() const
        {
            return ids([](auto const& c) { return c.row_header; });
        }

        /* Those of one cell, in the order of the tree. A column header has no column headers of its own,
         * and neither has a row header row headers. */
        std::vector<uint32_t> column_headers(uint32_t id) const
        {
            auto const cell = find(id);
            if (!cell || cell->column_header)
                return {};
            return ids([&](auto const& c) { return c.column_header && c.col == cell->col; });
        }

        std::vector<uint32_t> row_headers(uint32_t id) const
        {
            auto const cell = find(id);
            if (!cell || cell->row_header)
                return {};
            return ids([&](auto const& c) { return c.row_header && c.row == cell->row; });
        }

        std::vector<Cell> cells;
        uint32_t rows{ 0 };
        uint32_t cols{ 0 };

    private:
        static constexpr uint32_t after(uint32_t index) noexcept
        {
            return index == UINT32_MAX ? index : index + 1;
        }

        template<typename Wanted>
        std::vector<uint32_t> ids(Wanted&& wanted) const
        {
            auto result = std::vector<uint32_t>{};
            for (auto const& cell : cells)
                if (wanted(cell))
                    result.push_back(cell.id);
            return result;
        }

        /* Rows can be in groups. What's inside a cell, such as another table, isn't part of this one. */
        void add_rows(Tree const& tree, Node const& node)
        {
            for (auto const id : node.children)
            {
                auto const child = tree.get(id);
                if (!child || child->hidden)
                    continue;
                if (child->role == "row")
                    add_row(tree, *child);
                else if (child->role == "rowgroup" || child->role == "group" || child->role == "generic")
                    add_rows(tree, *child);
            }
        }

        void add_row(Tree const& tree, Node const& node)
        {
            auto found = std::vector<Node const*>{};
            find_cells(tree, node, found);
            auto row = node.row;
            for (auto const cell : found)
                if (!row)
                    row = cell->row;
            auto const index = row.value_or(m_next_row);
            m_next_row = after(index);
            m_rows = std::max(m_rows, m_next_row);
            auto next_col = uint32_t{ 0 };
            for (auto const cell : found)
            {
                auto const at_row = cell->row.value_or(index);
                auto const at_col = cell->col.value_or(next_col);
                next_col = after(at_col);
                m_rows = std::max(m_rows, after(at_row));
                m_cols = std::max(m_cols, next_col);
                cells.push_back({ cell->id, at_row, at_col, cell->role == "columnheader", cell->role == "rowheader" });
            }
        }

        static void find_cells(Tree const& tree, Node const& node, std::vector<Node const*>& found)
        {
            for (auto const id : node.children)
            {
                auto const child = tree.get(id);
                if (!child || child->hidden)
                    continue;
                if (is_cell(child->role))
                    found.push_back(child);
                else if (child->role == "group" || child->role == "generic")
                    find_cells(tree, *child, found);
            }
        }

        uint32_t m_next_row{ 0 }, m_rows{ 0 }, m_cols{ 0 };
    };
} // namespace Microsoft::Console::Osc508

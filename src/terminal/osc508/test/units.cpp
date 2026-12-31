// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Checks Bounds.hpp, GroupText.hpp, Language.hpp, Numbers.hpp, Roles.hpp, Table.hpp and TextUnits.hpp. Builds anywhere: c++ -std=c++20 units.cpp && ./a.out */

#include "../Bounds.hpp"
#include "../GroupText.hpp"
#include "../Language.hpp"
#include "../Numbers.hpp"
#include "../Roles.hpp"
#include "../Table.hpp"
#include "../TextUnits.hpp"

#include <cstdio>

using namespace Microsoft::Console::Osc508;

static int failures = 0;

static void expect(char const* what, bool ok)
{
    if (!ok)
    {
        ++failures;
        std::printf("FAIL %s\n", what);
    }
}

static FieldText field(std::wstring text)
{
    auto result = FieldText{ std::move(text), {} };
    for (auto i = size_t{ 0 }; i < result.text.size(); ++i)
        if ((result.text[i] & 0xfc00) != 0xdc00)
            result.characters.push_back(i);
    return result;
}

using Ids = std::vector<uint32_t>;
using Place = std::optional<uint32_t>;

static void add(Tree& tree, uint32_t id, char const* role, Ids children = {}, Place row = {}, Place col = {})
{
    auto node = std::make_shared<Node>();
    node->id = id;
    node->role = role;
    node->children = std::move(children);
    node->row = row;
    node->col = col;
    tree.nodes[id] = std::move(node);
}

static Node& edit(Tree& tree, uint32_t id)
{
    return const_cast<Node&>(*tree.get(id));
}

static void bounds()
{
    using Bounds = std::optional<std::array<int, 4>>;
    /* A row that says where it is, with a cell that doesn't and one that does, and a row that doesn't. */
    auto grid = Tree{};
    add(grid, 1, "grid", { 10, 20, 30 });
    add(grid, 10, "row", { 11, 12 });
    edit(grid, 10).bounds = { 0, 3, 40, 1 };
    add(grid, 11, "gridcell", { 13 });
    add(grid, 12, "gridcell");
    edit(grid, 12).bounds = { 16, 3, 8, 1 };
    add(grid, 13, "text");
    add(grid, 20, "row", { 21, 22, 23 });
    add(grid, 21, "gridcell");
    edit(grid, 21).bounds = { 2, 5, 4, 1 };
    add(grid, 22, "gridcell");
    edit(grid, 22).bounds = { 10, 4, 6, 3 };
    add(grid, 23, "gridcell");
    edit(grid, 23).bounds = { 60, 60, 9, 9 };
    add(grid, 30, "row", { 31 });
    add(grid, 31, "gridcell");
    auto const of = [&](uint32_t id) {
        return bounds_of(grid, id, [](uint32_t node) { return node != 23; }, [&](uint32_t child) {
            for (auto const& [parent, node] : grid.nodes)
                if (std::ranges::find(node->children, child) != node->children.end())
                    return parent;
            return uint32_t{ 0 };
        });
    };
    expect("a node's own bounds", of(12) == Bounds{ { 16, 3, 8, 1 } } && of(10) == Bounds{ { 0, 3, 40, 1 } });
    expect("a cell without bounds is where its row is", of(11) == of(10));
    expect("and so is what's in it", of(13) == of(10));
    expect("a row without bounds is where its cells are", of(20) == Bounds{ { 2, 4, 14, 3 } });
    expect("a grid without bounds is where its rows are", of(1) == Bounds{ { 0, 3, 40, 4 } });
    expect("nothing says where it is", !of(30) && !of(31));
    edit(grid, 1).bounds = { 0, 0, 80, 20 };
    expect("the nearest node around it", of(31) == Bounds{ { 0, 0, 80, 20 } } && of(11) == of(10));
}

static void tables()
{
    /* Two rows of customers, as the example program sends them. */
    auto grid = Tree{};
    add(grid, 1, "grid", { 10, 20, 30 });
    add(grid, 10, "row", { 11, 12 }, 0);
    add(grid, 11, "columnheader", {}, 0, 0);
    add(grid, 12, "columnheader", {}, 0, 1);
    add(grid, 20, "row", { 21, 22 }, 1);
    add(grid, 21, "rowheader", {}, 1, 0);
    add(grid, 22, "gridcell", {}, 1, 1);
    add(grid, 30, "row", { 31, 32 }, 2);
    add(grid, 31, "rowheader", {}, 2, 0);
    add(grid, 32, "gridcell", {}, 2, 1);
    auto const given = Table{ grid, 1 };
    expect("the size of a table", given.rows == 3 && given.cols == 2);
    expect("all its headers", given.column_headers() == Ids{ 11, 12 } && given.row_headers() == Ids{ 21, 31 });
    expect("a cell's column header", given.column_headers(32) == Ids{ 12 });
    expect("a cell's row header", given.row_headers(32) == Ids{ 31 });
    expect("a row header has a column header", given.column_headers(31) == Ids{ 11 });
    expect("but not itself", given.row_headers(31).empty());
    expect("a column header has none", given.column_headers(12).empty() && given.row_headers(12).empty());
    expect("a cell by its place", given.at(2, 1) && given.at(2, 1)->id == 32 && !given.at(3, 0));
    expect("a row isn't a cell", !given.find(20) && given.column_headers(20).empty());

    /* The same without places. */
    auto ordered = grid;
    for (auto& [id, node] : ordered.nodes)
    {
        auto copy = std::make_shared<Node>(*node);
        copy->row = copy->col = std::nullopt;
        node = std::move(copy);
    }
    auto const counted = Table{ ordered, 1 };
    expect("cells count from the first", counted.find(32) && counted.find(32)->row == 2 && counted.find(32)->col == 1);
    expect("and find their headers", counted.column_headers(32) == Ids{ 12 } && counted.row_headers(32) == Ids{ 31 });
    edit(ordered, 22).col = 5;
    edit(ordered, 20).row = 7;
    auto const mixed = Table{ ordered, 1 };
    expect("places count on from a given one", mixed.find(22)->row == 7 && mixed.find(22)->col == 5 && mixed.find(32)->row == 8);
    expect("a column without a header", mixed.column_headers(22).empty() && mixed.row_headers(22) == Ids{ 21 });

    /* A long table that has scrolled, with and without its header row. */
    auto scrolled = Tree{};
    add(scrolled, 1, "table", { 10, 20 });
    edit(scrolled, 1).rows = 50001;
    edit(scrolled, 1).cols = 4;
    add(scrolled, 10, "row", { 11 }, 0);
    add(scrolled, 11, "columnheader", {}, {}, 3);
    add(scrolled, 20, "row", { 21 });
    add(scrolled, 21, "cell", {}, 900, 3);
    auto const some = Table{ scrolled, 1 };
    expect("the size counts rows that aren't there", some.rows == 50001 && some.cols == 4);
    expect("a header far above", some.column_headers(21) == Ids{ 11 } && some.find(21)->row == 900);
    edit(scrolled, 1).children = { 20 };
    auto const without = Table{ scrolled, 1 };
    expect("no header if it isn't sent", without.column_headers(21).empty() && without.column_headers().empty() && without.find(21));

    /* Two header rows in a group, a table in a cell, and no headers at all. */
    auto deep = Tree{};
    add(deep, 1, "table", { 2, 40 });
    add(deep, 2, "rowgroup", { 10, 20 });
    add(deep, 10, "row", { 11, 12 });
    add(deep, 11, "columnheader");
    add(deep, 12, "columnheader");
    add(deep, 20, "row", { 21, 22 });
    add(deep, 21, "columnheader");
    add(deep, 22, "columnheader");
    add(deep, 40, "row", { 41, 42 });
    add(deep, 41, "cell");
    add(deep, 42, "cell", { 50 });
    add(deep, 50, "table", { 51 });
    add(deep, 51, "row", { 52 });
    add(deep, 52, "cell");
    auto const outer = Table{ deep, 1 };
    expect("several header rows", outer.column_headers(42) == Ids{ 12, 22 } && outer.find(42)->row == 2);
    expect("a table in a cell is its own", !outer.find(52) && outer.cells.size() == 6);
    auto const inner = Table{ deep, 50 };
    expect("a table without headers", inner.find(52) && inner.column_headers(52).empty() && inner.row_headers(52).empty());
    auto const parent_of = [&](uint32_t id) {
        for (auto const& [parent, node] : deep.nodes)
            if (std::ranges::find(node->children, id) != node->children.end())
                return parent;
        return uint32_t{ 0 };
    };
    expect("the table around a cell", Table::around(deep, 52, parent_of) == 50 && Table::around(deep, 42, parent_of) == 1);
    expect("and around nothing else", Table::around(deep, 40, parent_of) == 0 && Table::around(deep, 99, parent_of) == 0);

    auto odd = Tree{};
    add(odd, 1, "grid", { 2 });
    add(odd, 2, "row", { 3, 4 }, UINT32_MAX);
    add(odd, 3, "cell", {}, {}, UINT32_MAX);
    add(odd, 4, "cell");
    expect("the largest places", Table{ odd, 1 }.rows == UINT32_MAX && Table{ odd, 1 }.cols == UINT32_MAX);
    expect("no table", Table{ odd, 2 }.cells.empty() && Table{ odd, 9 }.cells.empty());
}

static void languages()
{
    auto tree = Tree{};
    auto const add = [&](uint32_t id, std::optional<std::string> lang) {
        auto node = std::make_shared<Node>();
        node->id = id;
        node->lang = std::move(lang);
        tree.nodes[id] = std::move(node);
    };
    add(1, "sv");
    add(2, std::nullopt);
    add(3, "fr-CA");
    add(4, "");
    add(5, std::nullopt);
    auto const parents = std::unordered_map<uint32_t, uint32_t>{ { 2, 1 }, { 3, 2 }, { 4, 3 } };
    expect("its own language", language_of(tree, parents, 3) == "fr-CA");
    expect("the language of what it's in", language_of(tree, parents, 2) == "sv");
    expect("an empty language is none", language_of(tree, parents, 4) == "fr-CA");
    expect("no language", language_of(tree, parents, 5).empty());
    expect("a node that isn't there", language_of(tree, parents, 9).empty());
}

int main()
{
    languages();
    bounds();
    tables();

    auto const words = field(L"git  commit now");
    auto const at = [](size_t start, size_t end) { return TextRange{ start, end }; };
    auto const expanded = [](FieldText const& f, size_t start, Unit unit) {
        auto r = TextRange{ start, start };
        r.expand(f, unit);
        return r;
    };
    expect("a character", expanded(words, 1, Unit::eCHARACTER) == at(1, 2));
    expect("no character after the last", expanded(words, 15, Unit::eCHARACTER) == at(15, 15));
    expect("a word with its spaces", expanded(words, 1, Unit::eWORD) == at(0, 5));
    expect("the last word", expanded(words, 13, Unit::eWORD) == at(12, 15));
    expect("one line", expanded(words, 15, Unit::eLINE) == at(0, 15));
    expect("everything", expanded(words, 7, Unit::eALL) == at(0, 15));

    auto caret = at(15, 15);
    expect("back one", caret.move(words, Unit::eCHARACTER, -1) == -1 && caret == at(14, 14));
    expect("and forward to the end", caret.move(words, Unit::eCHARACTER, 5) == 1 && caret == at(15, 15));
    auto letter = at(14, 15);
    expect("a letter can't move past the last", letter.move(words, Unit::eCHARACTER, 1) == 0 && letter == at(14, 15));
    expect("but can move back", letter.move(words, Unit::eCHARACTER, -20) == -14 && letter == at(0, 1));
    auto word = at(0, 5);
    expect("a word on", word.move(words, Unit::eWORD, 1) == 1 && word == at(5, 12));
    auto stretched = at(5, 5);
    expect("the end moves", stretched.move_end(words, Unit::eWORD, 1) == 1 && stretched == at(5, 12));
    expect("the start moves past it", stretched.move_start(words, Unit::eCHARACTER, 9) == 9 && stretched == at(14, 14));

    auto const lines = field(L"one\ntwo\n");
    expect("the second line", expanded(lines, 5, Unit::eLINE) == at(4, 8));
    expect("the empty last line", expanded(lines, 8, Unit::eLINE) == at(8, 8));
    auto line = at(0, 4);
    expect("lines move", line.move(lines, Unit::eLINE, 1) == 1 && line == at(4, 8));

    auto const empty = field(L"");
    expect("an empty field", expanded(empty, 0, Unit::eLINE) == at(0, 0) && expanded(empty, 0, Unit::eCHARACTER) == at(0, 0));
    auto nowhere = at(0, 0);
    expect("nowhere to go", nowhere.move(empty, Unit::eCHARACTER, 1) == 0 && nowhere.move(empty, Unit::eWORD, -1) == 0);
    auto old = at(9, 12);
    expect("a range from before the text got shorter", old.move(empty, Unit::eCHARACTER, -1) == 0 && old == at(0, 0));

    auto const emoji = std::wstring{ L'a', wchar_t(0xd83d), wchar_t(0xde80), L'b' };
    expect("code points to UTF-16", utf16_offset(emoji, 2) == 3 && utf16_offset(emoji, 99) == 4);
    expect("and back", code_point_offset(emoji, 3) == 2 && code_point_offset(emoji, 99) == 3);

    auto pace = Pace{};
    expect("the first is said at once", pace.wait(5000, 0) == 0);
    pace.said_at = 5000;
    expect("the next waits", pace.wait(5020, 4900) == 980);
    expect("unless a key was pressed", pace.wait(5200, 5150) == 0);

    auto gap = FocusGap{};
    expect("no wait before the focus moves", gap.wait(5000) == 0);
    gap.moved(5000, false);
    expect("a short wait after it moves", gap.wait(5000) == FocusGap::k_gap && gap.wait(5000 + FocusGap::k_gap) == 0);
    gap.moved(6000, true);
    expect("a longer one after it leaves a menu", gap.wait(6000) == FocusGap::k_gap_after_menu && FocusGap::k_gap_after_menu > FocusGap::k_gap);
    gap.moved(6010, false);
    expect("which another move doesn't shorten", gap.wait(6010) == FocusGap::k_gap_after_menu - 10);

    for (auto const& [number, text] : std::vector<std::pair<double, char const*>>{
             { 7, "7" }, { 0, "0" }, { -0.0, "0" }, { -5, "-5" }, { 30, "30" }, { 100, "100" }, { 2.5, "2.5" }, { 0.1 + 0.2, "0.3" }, { 0.05, "0.05" }, { 12000, "12000" }, { 1e16, "10000000000000000" }, { 1e-7, "0.0000001" } })
    {
        expect(text, plain_number(number) == text);
        expect("and back", std::abs(parse_number(text).value_or(1e300) - number) < 1e-9);
    }
    expect("the largest number fits", plain_number(1.7976931348623157e308).size() == 309 && plain_number(5e-324).starts_with("0.000"));
    expect("text that isn't a number", !parse_number("") && !parse_number("7 o'clock") && !parse_number(" 7") && !parse_number("inf") && !parse_number("nan"));

    auto number = Node{};
    number.num = 7;
    number.role = "slider";
    expect("a slider's number isn't its value", !value_text(number));
    number.role = "separator";
    expect("a splitter's number is", value_text(number) == "7");
    number.role = "scrollbar";
    expect("and so is a scroll bar's", value_text(number) == "7");
    number.role = "spinbutton";
    expect("a spin button's number is", value_text(number) == "7");
    number.value = "7 in the morning";
    expect("unless it has words for it", value_text(number) == "7 in the morning");
    number.num.reset();
    expect("and without a number it's the words", value_text(number) == "7 in the morning" && !is_number_in_field(number));

    for (auto const& [role, expected] : std::vector<std::pair<char const*, RoleWord>>{
             { "alert", RoleWord::eALERT }, { "log", RoleWord::eLOG }, { "timer", RoleWord::eTIMER }, { "note", RoleWord::eNOTE }, { "figure", RoleWord::eFIGURE }, { "code", RoleWord::eCODE }, { "group", RoleWord::eNONE }, { "status", RoleWord::eNONE }, { "text", RoleWord::eNONE } })
        expect(role, role_word(role, true) == expected && role_word(role, false) == expected);
    expect("a region with a name says that it's one", role_word("region", true) == RoleWord::eREGION);
    expect("and one without is only a group", role_word("region", false) == RoleWord::eNONE);

    auto clock = Node{};
    clock.role = "timer";
    expect("a timer without a time has nothing to read", !is_group_with_value(clock));
    clock.value = "";
    expect("nor does one with an empty one", !is_group_with_value(clock));
    clock.value = "4:32";
    expect("but the time is", is_group_with_value(clock));
    clock.role = "group";
    expect("a group isn't read for its value", !is_group_with_value(clock));

    expect("only a log is marked as one", !is_log_by_default(clock));
    clock.role = "log";
    expect("which it is by default", is_log_by_default(clock));
    clock.live = Live::eOFF;
    expect("but not when the program says how live it is", !is_log_by_default(clock));

    {
        auto tree = std::make_shared<Tree>();
        auto const add = [&](uint32_t id, char const* role, std::optional<std::string> label, std::optional<std::string> value) -> Node& {
            auto node = std::make_shared<Node>();
            node->id = id;
            node->role = role;
            node->label = std::move(label);
            node->value = std::move(value);
            auto& result = *node;
            tree->nodes[id] = std::move(node);
            return result;
        };
        tree->root = 1;
        tree->focus = 2;
        add(1, "group", {}, {}).children = { 2, 3, 4, 5, 6, 7, 8, 9, 10 };
        add(2, "log", "Focused", "one");
        add(3, "group", {}, "x");
        add(4, "status", {}, "Saved");
        add(5, "code", {}, "make");
        add(6, "timer", {}, "");
        add(7, "log", {}, "one").sel = Selection{ 0, 0 };
        add(8, "note", {}, "x").actions = { "focus" };
        add(9, "alert", {}, {});
        add(10, "note", {}, "x");
        add(group_text_id(10), "button", {}, {});
        expect("without a text to move it's the same tree", with_group_text(tree) == tree);
        expect("nor is there one without a tree", !with_group_text(nullptr));

        add(9, "alert", {}, "Disk full");
        add(11, "log", "Output", "one").children = { 12 };
        add(12, "link", "More", {});
        auto const moved = with_group_text(tree);
        auto const& alert = *moved->get(9);
        auto const& log = *moved->get(11);
        expect("a text that can be moved makes another tree", moved != tree && moved->nodes.size() == tree->nodes.size() + 2);
        expect("the one that was sent keeps it", tree->get(9)->value == "Disk full" && tree->get(9)->children.empty());
        expect("the text of an alert is in it", !alert.value && group_text(*moved, alert) && group_text(*moved, alert)->value == "Disk full");
        expect("that of a log comes before what else is in it", log.children == Ids{ group_text_id(11), 12 } && log.label == "Output" && !log.value);
        for (auto const id : { 2u, 3u, 4u, 5u, 6u, 7u, 8u, 10u })
            expect("the others are as they were", moved->nodes.at(id) == tree->nodes.at(id) && !group_text(*moved, *moved->get(id)));
        expect("and doing it again changes nothing", with_group_text(moved) == moved);
    }

    std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}

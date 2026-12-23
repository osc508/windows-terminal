// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Checks TextUnits.hpp. Builds anywhere: c++ -std=c++20 units.cpp && ./a.out */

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

int main()
{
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
    expect("the next waits", pace.wait(5020, 4900) == 2980);
    expect("unless a key was pressed", pace.wait(5200, 5150) == 0);

    std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}

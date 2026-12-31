// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Checks Moves.hpp. Builds anywhere: c++ -std=c++20 moves.cpp && ./a.out */

#include "../Moves.hpp"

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

/* What is said when a key that a screen reader doesn't know moves the caret. */
static void moves()
{
    auto const is = [](std::string const& before, size_t old_caret, std::string const& after, size_t caret, Move want) {
        auto const what = before + " " + std::to_string(old_caret) + " -> " + after + " " + std::to_string(caret);
        expect(what.c_str(), find_move(before, old_caret, after, caret) == want);
    };
    auto const text = std::string{ "use a;\nmod b;\n\nfn c() {}" };
    is(text, 0, text, 0, Move::eNONE);
    is(text, 0, text, 7, Move::eLINE);
    is(text, 7, text, 0, Move::eLINE);
    is(text, 6, text, 7, Move::eLINE);
    is(text, 7, text, 14, Move::eLINE);
    is(text, 14, text, 15, Move::eLINE);
    is(text, 0, text, 1, Move::eCHARACTER);
    is(text, 0, text, 4, Move::eWORD);
    /* Carets past the end */
    is(text, 0, text, 99, Move::eLINE);
    is(text, 99, text, text.size(), Move::eNONE);
    /* Characters, not bytes */
    is("\U0001F600\u00e5b", 0, "\U0001F600\u00e5b", 4, Move::eCHARACTER);
    is("\u65e5\u672c\n\u8a9e", 3, "\u65e5\u672c\n\u8a9e", 7, Move::eLINE);

    /* The window moved over the text. */
    is("aaa\nbbb\nccc", 8, "bbb\nccc\nddd", 8, Move::eSCROLLED);
    is("bbb\nccc\nddd", 0, "aaa\nbbb\nccc", 0, Move::eSCROLLED);
    is("a\nb\nc\nd", 6, "c\nd\ne\nf", 6, Move::eSCROLLED);
    /* Also if the last line ends too, as in Helix */
    is("a\nb\nc\nd\n", 6, "b\nc\nd\ne\n", 6, Move::eSCROLLED);
    is("b\nc\nd\n\n", 0, "a\nb\nc\nd\n", 0, Move::eSCROLLED);
    /* By a page, with two lines left */
    is("a\nb\nc\nd\ne\nf", 0, "e\nf\ng\nh\ni\nj", 0, Move::eSCROLLED);
    is("e\nf\ng\nh\ni\nj", 0, "a\nb\nc\nd\ne\nf", 0, Move::eSCROLLED);
    /* By a page or more, with next to nothing left */
    is("a\nb\nc\nd\n\nf", 0, "\nf\ng\nh\ni\nj", 0, Move::eSCROLLED);
    is("a\nb\nc\n}\n", 0, "d\n}\n\ne\nf\ng\nh\n", 0, Move::eSCROLLED);
    is("a\nb\nc\nd", 6, "d\ne\nf\ng", 6, Move::eNONE);
    /* Too short to tell */
    is("a\nb", 0, "c\nd", 0, Move::eNONE);
    is("a\nb\nc", 0, "", 0, Move::eNONE);

    /* Edits */
    is(text, 0, "X" + text, 1, Move::eNONE);
    is("abc", 2, "abd", 3, Move::eNONE);
    is("a\n\n", 0, "\n\nb", 0, Move::eNONE);
    is("", 0, "a", 1, Move::eNONE);
    /* Among lines that are alike */
    is("foo\nfoo", 3, "foox\nfoo", 4, Move::eNONE);
    is("}\n}\n}", 0, " }\n}\n}", 1, Move::eNONE);
    is("x}\n}\n}", 1, "}\n}\n}", 0, Move::eNONE);
    /* A line more or less in the middle */
    is("a\nb\nc\nd", 2, "a\nc\nd\ne", 2, Move::eNONE);
    is("a\nb\nc", 1, "a\n\nb\nc", 2, Move::eNONE);
    /* A line deleted near the top of a window, so that one comes up at the bottom */
    is("a\nb\nc\nd\ne\nf\ng\nh", 2, "a\nc\nd\ne\nf\ng\nh\ni", 2, Move::eNONE);

    /* Too many lines to look through */
    auto many = std::string{};
    for (auto i = 0; i < 8000; ++i)
        many += "a\n";
    expect("too many lines", find_move(many + "b", 0, "b\n" + many, 0) == Move::eNONE);

    auto const said = [](std::string_view in, size_t caret, Move move) { return text_at(in, caret, move); };
    expect("a line", said("ab\ncd e\n", 4, Move::eLINE) == "cd e" && said("ab\ncd", 0, Move::eSCROLLED) == "ab");
    expect("the end of a line is still in it", said("ab\ncd", 2, Move::eLINE) == "ab" && said("ab\ncd", 3, Move::eLINE) == "cd");
    expect("an empty line", said("a\n\nb", 2, Move::eLINE).empty() && said("a\n", 2, Move::eLINE).empty() && said("", 9, Move::eLINE).empty());
    expect("a word", said("use a::b; x", 6, Move::eWORD) == "a::b;" && said("use a", 0, Move::eWORD) == "use" && said("use a", 3, Move::eWORD) == " ");
    expect("a character", said("a\u00e5b", 1, Move::eCHARACTER) == "\u00e5" && said("a b", 1, Move::eCHARACTER) == " " && said("a\nb", 1, Move::eCHARACTER).empty());
    expect("code points to bytes", byte_offset("\U0001F680\u00e5b", 1) == 4 && byte_offset("\U0001F680\u00e5b", 2) == 6 && byte_offset("\u00e5", 9) == 2);

    /* Lines of six characters, of which the caret is in one */
    auto const at = [](uint32_t line, std::string value = "line0\nline1\nline2\nline3\nline4\n") {
        auto node = Node{};
        node.role = "textbox";
        node.value = std::move(value);
        node.sel = Selection{ line * 6, line * 6 };
        return node;
    };
    auto watch = MoveWatch{};
    auto const take = [&](Node const& node, uint64_t now) {
        auto const result = watch.take(node, now);
        return result ? result->text : "-";
    };
    watch.changed(at(0), at(1), 1000);
    expect("nothing without a key", !watch.wait(1000));
    watch.key(KeyKind::eOTHER, 2000);
    watch.changed(at(0), at(1), 2030);
    expect("a line is said at once", watch.wait(2030) == 0 && take(at(1), 2030) == "line1");
    expect("and once", !watch.wait(2030) && take(at(1), 2300) == "-");
    watch.key(KeyKind::eOTHER, 2080);
    watch.changed(at(1), at(2), 2100);
    expect("a quick one waits", watch.wait(2100) == 150 && take(at(2), 2200) == "-");
    watch.key(KeyKind::eOTHER, 2180);
    watch.changed(at(2), at(3), 2200);
    expect("until the caret rests", watch.wait(2260) == 90 && take(at(3), 2350) == "line3");
    watch.key(KeyKind::eOTHER, 4000);
    watch.changed(at(3), at(2), 4020);
    watch.key(KeyKind::eMOVES, 4020);
    expect("an arrow key has the screen reader say it", !watch.wait(4500));
    watch.changed(at(2), at(3), 4030);
    expect("and so nothing else does", !watch.wait(4500));
    watch.key(KeyKind::eOTHER, 5000);
    watch.changed(at(0), at(0), 5010);
    expect("a key that moves nothing", !watch.wait(5010));
    watch.changed(at(0), at(1), 9900);
    expect("a slow connection", take(at(1), 9900) == "line1");
    watch.changed(at(1), at(2), 9950);
    expect("but not what the program does later", !watch.wait(9950));
    watch.key(KeyKind::eOTHER, 20000);
    watch.changed(at(0), at(0, "xline0\nline1\n"), 20010);
    expect("typing", !watch.wait(20010));
    watch.key(KeyKind::eEDITS, 21000);
    watch.changed(at(4), at(4, "line1\nline2\nline3\nline4\nline5\n"), 21010);
    expect("a new line at the bottom", !watch.wait(21010));
    watch.key(KeyKind::eOTHER, 22000);
    watch.changed(at(4), at(4, "line1\nline2\nline3\nline4\nline5\n"), 22010);
    expect("scrolling", take(at(4, "line1\nline2\nline3\nline4\nline5\n"), 22010) == "line5");
    auto selected = at(1);
    selected.sel = Selection{ 6, 9 };
    watch.key(KeyKind::eOTHER, 23000);
    watch.changed(at(1), selected, 23010);
    expect("a selection", !watch.wait(23010));
    auto after = at(1);
    after.sel = Selection{ 7, 7 };
    watch.key(KeyKind::eOTHER, 24000);
    watch.changed(selected, after, 24010);
    expect("back one from the end of a selection", take(after, 24010) == "i");
    auto secret = at(1);
    secret.is_protected = true;
    watch.key(KeyKind::eOTHER, 25000);
    watch.changed(at(0), secret, 25010);
    expect("a password", !watch.wait(25010));
    watch.key(KeyKind::eOTHER, 26000);
    watch.changed(at(0), at(1), 26010);
    watch.clear();
    expect("another field", !watch.wait(26010));

    /* A key held down for two seconds. The events about the first move are sent at once, and the others when
     * the caret rests, once. */
    auto events = 0;
    auto now = uint64_t{ 30000 };
    for (auto i = uint32_t{ 0 }; i < 60; ++i, now += 33)
    {
        watch.key(KeyKind::eOTHER, now);
        watch.changed(at(i % 4), at(i % 4 + 1), now);
        watch.take(at(i % 4 + 1), now);
        events += !watch.holds_events(now);
    }
    expect("a held key has the events wait", events == 1 && watch.holds_events(now));
    now += *watch.wait(now);
    expect("until the caret rests", take(at(4), now) == "line4" && !watch.holds_events(now));
    watch.key(KeyKind::eOTHER, now + 10);
    watch.changed(at(0), at(1), now + 10);
    expect("a move soon after", watch.holds_events(now + 10));
    watch.key(KeyKind::eMOVES, now + 20);
    expect("an arrow key ends the wait", !watch.holds_events(now + 20));
    watch.key(KeyKind::eOTHER, now + 1000);
    watch.changed(at(0), at(1), now + 1000);
    watch.key(KeyKind::eOTHER, now + 1030);
    watch.changed(at(1), at(2), now + 1030);
    expect("a second move waits", watch.holds_events(now + 1030));
    watch.key(KeyKind::eOTHER, now + 1060);
    watch.changed(at(2), at(2, "line0\nline1\nxline2\nline3\nline4\n"), now + 1060);
    expect("typing ends it too", !watch.holds_events(now + 1060));
}

int main()
{
    moves();
    std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}

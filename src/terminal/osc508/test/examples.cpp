// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Runs the shared examples of https://github.com/osc508/spec (tests/). Needs
 * only a C++20 compiler and nlohmann/json, so it runs on any system:
 * c++ -std=c++20 examples.cpp ../Osc508.cpp && ./a.out updates.json messages.json */

#include "../Osc508.hpp"

#include <cstdio>
#include <fstream>
#include <limits>

#include <nlohmann/json.hpp>

using json = nlohmann::json;
using namespace Microsoft::Console::Osc508;

static json
to_json(Node const& n)
{
    auto j = json{ { "id", n.id }, { "role", n.role }, { "children", n.children }, { "labelled_by", n.labelled_by }, { "described_by", n.described_by }, { "controls", n.controls }, { "actions", n.actions }, { "busy", n.busy }, { "disabled", n.disabled }, { "required", n.required }, { "invalid", n.invalid }, { "protected", n.is_protected }, { "secret", n.is_protected }, { "multiline", n.multiline }, { "multiselectable", n.multiselectable }, { "readonly", n.readonly } };
    auto const put = [&](char const* name, auto const& v) { if (v) j[name] = *v; };
    put("label", n.label);
    put("value", n.value);
    put("description", n.description);
    put("placeholder", n.placeholder);
    put("lang", n.lang);
    put("selected", n.selected);
    put("expanded", n.expanded);
    put("pressed", n.pressed);
    put("num", n.num);
    put("min", n.min);
    put("max", n.max);
    put("step", n.step);
    put("pos", n.pos);
    put("size", n.size);
    put("level", n.level);
    put("rows", n.rows);
    put("cols", n.cols);
    put("row", n.row);
    put("col", n.col);
    put("active", n.active);
    put("active_descendant", n.active);
    put("bounds", n.bounds);
    if (n.has_popup)
        j["has_popup"] = std::array{ "menu", "listbox", "tree", "grid", "dialog" }[size_t(*n.has_popup)];
    if (n.orientation)
        j["orientation"] = *n.orientation == Orientation::eVERTICAL ? "vertical" : "horizontal";
    if (n.checked)
        j["checked"] = *n.checked == Checked::eMIXED ? json("mixed") : json(*n.checked == Checked::eTRUE);
    if (n.live)
        j["live"] = *n.live == Live::eOFF ? "off" : *n.live == Live::ePOLITE ? "polite" :
                                                                               "assertive";
    if (n.sel)
        j["sel"] = j["selection"] = { { "anchor", n.sel->anchor }, { "focus", n.sel->focus } };
    for (auto const& [id, label] : n.custom_actions)
        j["custom_actions"].push_back({ { "id", id }, { "label", label } });
    return j;
}

static json
to_json(Tree const& t)
{
    auto j = json{ { "name", t.name }, { "seq", t.seq }, { "root", t.root }, { "focus", t.focus }, { "presentation", t.supplement ? "supplement" : "replace" } };
    if (t.region)
        j["region"] = { { "rows", t.region->rows }, { "cursor", t.region->cursor } };
    for (auto const& [id, node] : t.nodes)
        j["nodes"][std::to_string(id)] = to_json(*node);
    return j;
}

/* Whether @got has what @want lists. Absent, false and empty are the same. */
static bool
matches(json const& want, json const& got)
{
    if (want.is_null())
        return got.is_null() || got == false || (got.is_array() && got.empty());
    if (want.is_object())
    {
        if (!got.is_object())
            return false;
        for (auto const& [key, v] : want.items())
            if (!matches(v, got.contains(key) ? got[key] : json{}))
                return false;
        return true;
    }
    if (want.is_array())
    {
        if (!got.is_array() || want.size() != got.size())
            return want.empty() && got.is_null();
        for (auto i = size_t{ 0 }; i < want.size(); ++i)
            if (!matches(want[i], got[i]))
                return false;
        return true;
    }
    if (want == false && got.is_null())
        return true;
    return want == got;
}

static int
check_updates(json const& cases)
{
    auto failed = 0;
    for (auto const& c : cases)
    {
        auto before = std::shared_ptr<Tree const>{};
        for (auto const& u : c.value("before", json::array()))
            before = apply_update(before.get(), u.get<std::string>()).tree;
        auto const r = apply_update(before.get(), c["update"].get<std::string>());
        auto const got = r.result == Result::eAPPLIED  ? "applied" :
                         r.result == Result::eREJECTED ? "rejected" :
                                                         "incomplete";
        auto ok = c["result"] == got;
        if (ok && r.tree && c.contains("expect"))
            ok = matches(c["expect"], to_json(*r.tree));
        if (!ok)
        {
            std::printf("FAIL update: %s (got %s)\n", c["name"].get<std::string>().c_str(), got);
            ++failed;
        }
    }
    return failed;
}

static std::optional<Key>
test_key()
{
    return Key{ { 12345, 54321, 33333 } };
}

static int
check_messages(json const& cases)
{
    auto failed = 0;
    for (auto const& c : cases)
    {
        auto session = Session{};
        auto now = uint64_t{ 0 };
        session.set_wanted(now);
        session.set_key_source(test_key);
        session.enable(false, now);

        /* Windows Terminal's parser gives a dispatcher what's between
                 * the OSC and its terminator, without saying which one it was. */
        auto osc = std::string{};
        auto escaped = false, inside = false;
        for (auto const& write : c["writes"])
        {
            now += write["after"].get<uint64_t>();
            for (auto const ch : write["bytes"].get<std::string>())
            {
                if (inside && (ch == 7 || (escaped && ch == '\\')))
                {
                    if (osc.starts_with("508;"))
                        session.sequence(std::string_view{ osc }.substr(4), osc.size() + 3, now);
                    inside = false;
                }
                else if (escaped && ch == ']')
                {
                    inside = true;
                    osc.clear();
                }
                else if (inside && ch != 0x1b)
                {
                    osc += ch;
                }
                escaped = ch == 0x1b;
            }
        }

        auto const& expect = c["expect"];
        auto got = json{ { "seq", session.tree() ? json(session.tree()->seq) : json{} },
                         { "announced", json::array() } };
        for (auto const& a : session.take_announcements())
            got["announced"].push_back({ { "text", a.text },
                                         { "priority", a.assertive ? "assertive" : "polite" } });
        if (got["seq"] != expect["seq"] || got["announced"] != expect["announced"])
        {
            std::printf("FAIL message: %s (got %s)\n", c["name"].get<std::string>().c_str(), got.dump().c_str());
            ++failed;
        }
    }
    return failed;
}

static int
check_actions()
{
    auto session = Session{};
    session.set_key_source(test_key);
    auto failed = 0;
    auto const expect = [&](char const* what, std::string const& got, std::string const& want) {
        if (got != want)
        {
            std::printf("FAIL action: %s (got %s)\n", what, json(got).dump().c_str());
            ++failed;
        }
    };
    auto const send = [&](std::string const& osc) { session.sequence(osc, osc.size() + 7, 0); };
    /* {"full":true,"seq":1,"root":1,"focus":1,"name":"t","nodes":[
         *  {"id":1,"role":"group","children":[70000]},
         *  {"id":70000,"role":"textbox","actions":["click","set_value"],
         *   "custom_actions":[{"id":3,"label":"Stage"}]}]} */
    auto const tree = std::string{ "t=update:f=1:k=12345.54321.33333;"
                                   "eyJmdWxsIjp0cnVlLCJzZXEiOjEsInJvb3QiOjEsImZvY3VzIjoxLCJuYW1lIjoidCIsIm5vZGVzIjpb"
                                   "eyJpZCI6MSwicm9sZSI6Imdyb3VwIiwiY2hpbGRyZW4iOls3MDAwMF19LHsiaWQiOjcwMDAwLCJyb2xl"
                                   "IjoidGV4dGJveCIsImFjdGlvbnMiOlsiY2xpY2siLCJzZXRfdmFsdWUiXSwiY3VzdG9tX2FjdGlvbnMi"
                                   "Olt7ImlkIjozLCJsYWJlbCI6IlN0YWdlIn1dfV19" };

    send(tree);
    expect("no tree before the mode is set", session.tree() ? "tree" : "", "");
    session.set_mode(2509, true, false, 0);
    expect("2509 without a session", std::to_string(session.mode_value(2509)), "2");
    session.set_mode(2508, true, false, 0);
    expect("capabilities", session.take_replies(), "\x1b[?508;1;1;4;1024;10000;7;12345;54321;33333y");
    session.set_wanted(0);
    expect("demand", session.take_replies(), "\x1b[?508;2y");
    send(tree);
    expect("tree", session.tree() ? "tree" : "", "tree");
    expect("click without 2509", session.action(70000, "click"), "");
    session.set_mode(2509, true, false, 0);
    expect("click", session.action(70000, "click"), "\x1b[?508;4;1;4464;1y");
    expect("custom", session.action(70000, "custom", 3), "\x1b[?508;4;1;4464;12;3y");
    expect("unknown custom", session.action(70000, "custom", 4), "");
    expect("not listed", session.action(70000, "expand"), "");
    expect("no such node", session.action(9, "click"), "");
    expect("text without 2510", session.set_value(70000, "x"), "");
    session.set_mode(2510, true, false, 0);
    /* The example in §9.3, with control characters to take out */
    expect("set_value", session.set_value(70000, "car\x1bgo\n t"), "\x1b]508;t=action:node=70000:do=set_value;eyJ2YWx1ZSI6ImNhcmdvIHQifQ\x1b\\");
    session.set_mode(2508, true, true, 0);
    expect("2509 after enabling again", std::to_string(session.mode_value(2509)), "2");
    session.screen_changed(false);
    expect("leaving the alternate screen", std::to_string(session.mode_value(2508)), "2");
    expect("nothing said at the end", session.take_replies(), "");
    return failed;
}

/* Messages come with the frame that they're sent in (§8.5). */
static int
check_frames()
{
    auto failed = 0;
    auto const expect = [&](bool ok, char const* what) {
        if (ok)
            return;
        std::printf("FAIL frames: %s\n", what);
        ++failed;
    };
    /* {"full":true,"seq":1,"root":1,"focus":1,"name":"t","nodes":[{"id":1,"role":"group"}]} */
    auto const tree = "t=update:f=1:k=12345.54321.33333;eyJmdWxsIjp0cnVlLCJzZXEiOjEsInJvb3QiOjEsImZvY3VzIjoxLCJuYW1lIjoidCIsIm5vZGVzIjpbeyJpZCI6MSwicm9sZSI6Imdyb3VwIn1dfQ";
    auto const hello = "t=announce:k=12345.54321.33333;eyJ0ZXh0IjoiSGkifQ"; /* {"text":"Hi"} */
    auto const clear = "t=clear:k=12345.54321.33333;";
    auto session = Session{};
    session.set_key_source(test_key);
    auto const send = [&](std::string const& osc) { session.sequence(osc, osc.size() + 7, 0); };

    session.enable(false, 0);
    session.set_synchronized(true);
    send(tree);
    send(hello);
    expect(!session.tree() && !session.has_announcements() && session.has_held(), "they wait");
    session.set_synchronized(false);
    expect(session.tree() && session.take_announcements().size() == 1 && !session.has_held(), "they come together");
    send(clear);
    expect(!session.tree(), "nothing waits outside a frame");

    session.set_synchronized(true);
    send(tree);
    send(clear);
    session.set_synchronized(false);
    expect(!session.tree(), "they keep their order");

    session.set_synchronized(true);
    send(tree);
    session.enable(false, 0);
    expect(!session.has_held(), "a new session has none of the last one's");
    session.set_synchronized(false);
    expect(!session.tree(), "nor its tree");

    session.set_synchronized(true);
    auto const big = "t=announce:k=12345.54321.33333;" + std::string(3000, 'A');
    for (auto i = 0; i < 1000 && (i == 0 || session.has_held()); ++i)
        send(big);
    expect(!session.has_held(), "there's a limit");
    return failed;
}

/* A value keeps its newlines and tabs where it can have them (§9.3). */
static int
check_lines()
{
    auto failed = 0;
    auto const expect = [&](std::string const& fields, char const* want) {
        auto session = Session{};
        session.set_key_source(test_key);
        session.set_mode(2508, true, false, 0);
        session.set_mode(2510, true, false, 0);
        /* {"full":true,"seq":1,"root":1,"focus":1,"name":"t","nodes":[{"id":1,"actions":["set_value"],<fields>}]} */
        auto const osc = "t=update:f=1:k=12345.54321.33333;" + fields;
        session.sequence(osc, osc.size() + 7, 0);
        auto const got = session.set_value(1, "a\x1b\n\tb");
        if (got == "\x1b]508;t=action:node=1:do=set_value;" + std::string{ want } + "\x1b\\" &&
            session.set_value(1, std::numeric_limits<double>::infinity()).empty())
            return;
        std::printf("FAIL lines: %s (got %s)\n", fields.c_str(), json(got).dump().c_str());
        ++failed;
    };
    auto const ab = "eyJ2YWx1ZSI6ImFiIn0", lines = "eyJ2YWx1ZSI6ImFcblx0YiJ9"; /* {"value":"ab"} and {"value":"a\n\tb"} */
    expect("eyJmdWxsIjp0cnVlLCJzZXEiOjEsInJvb3QiOjEsImZvY3VzIjoxLCJuYW1lIjoidCIsIm5vZGVzIjpbeyJpZCI6MSwiYWN0aW9ucyI6WyJzZXRfdmFsdWUiXSwicm9sZSI6InRleHRib3gifV19", ab); /* "role":"textbox" */
    expect("eyJmdWxsIjp0cnVlLCJzZXEiOjEsInJvb3QiOjEsImZvY3VzIjoxLCJuYW1lIjoidCIsIm5vZGVzIjpbeyJpZCI6MSwiYWN0aW9ucyI6WyJzZXRfdmFsdWUiXSwicm9sZSI6InRleHRib3giLCJtdWx0aWxpbmUiOnRydWV9XX0", lines); /* "role":"textbox","multiline":true */
    expect("eyJmdWxsIjp0cnVlLCJzZXEiOjEsInJvb3QiOjEsImZvY3VzIjoxLCJuYW1lIjoidCIsIm5vZGVzIjpbeyJpZCI6MSwiYWN0aW9ucyI6WyJzZXRfdmFsdWUiXSwicm9sZSI6ImRvY3VtZW50In1dfQ", lines); /* "role":"document" */
    expect("eyJmdWxsIjp0cnVlLCJzZXEiOjEsInJvb3QiOjEsImZvY3VzIjoxLCJuYW1lIjoidCIsIm5vZGVzIjpbeyJpZCI6MSwiYWN0aW9ucyI6WyJzZXRfdmFsdWUiXSwicm9sZSI6ImNvZGUifV19", lines); /* "role":"code" */
    expect("eyJmdWxsIjp0cnVlLCJzZXEiOjEsInJvb3QiOjEsImZvY3VzIjoxLCJuYW1lIjoidCIsIm5vZGVzIjpbeyJpZCI6MSwiYWN0aW9ucyI6WyJzZXRfdmFsdWUiXSwicm9sZSI6ImxvZyJ9XX0", lines); /* "role":"log" */
    return failed;
}

/* Each session has a key of its own, and nothing counts without it. */
static int
check_keys()
{
    auto failed = 0;
    auto const expect = [&](bool ok, char const* what) {
        if (ok)
            return;
        std::printf("FAIL keys: %s\n", what);
        ++failed;
    };
    auto const send = [](Session& session, std::string const& key) {
        /* {"full":true,"seq":1,"root":1,"focus":1,"name":"t","nodes":[{"id":1,"role":"group"}]} */
        auto const osc = "t=update:f=1" + key + ";eyJmdWxsIjp0cnVlLCJzZXEiOjEsInJvb3QiOjEsImZvY3VzIjoxLCJuYW1lIjoidCIsIm5vZGVzIjpbeyJpZCI6MSwicm9sZSI6Imdyb3VwIn1dfQ";
        session.sequence(osc, osc.size() + 7, 0);
    };

    auto session = Session{};
    session.set_key_source([] { return std::optional{ Key{ { 1, 65535, 3 } } }; });
    session.enable(false, 0);
    expect(session.take_replies() == "\x1b[?508;1;1;4;1024;10000;7;1;65535;3y", "capabilities");
    send(session, "");
    send(session, ":k=1.65535.4");
    expect(!session.tree() && session.take_replies().empty(), "wrong ones");
    send(session, ":k=1.65535.3");
    expect(session.tree() != nullptr, "the right one");

    /* Also if the mode was already set. */
    session.set_key_source(&Key::random);
    session.enable(false, 0);
    auto const first = session.take_replies();
    session.enable(false, 0);
    expect(first != session.take_replies(), "a new one each time");
    send(session, ":k=1.65535.3");
    expect(!session.tree(), "the last session's");

    session.set_key_source([] { return std::optional<Key>{}; });
    session.enable(false, 0);
    expect(!session.enabled() && session.take_replies().empty(), "no randomness");
    return failed;
}

/* Three fields have new names since draft 0.3.22, and the old ones still work. */
static int
check_names()
{
    auto failed = 0;
    auto const expect = [&](std::string const& fields, json const& want) {
        auto const update = R"({"full":true,"seq":1,"root":1,"focus":1,"name":"t","nodes":[{"id":1,"role":"combobox","value":"ab",)" + fields + "}]}";
        auto const r = apply_update(nullptr, update);
        if (!r.tree || !matches(want, to_json(*r.tree->nodes.at(1))))
        {
            std::printf("FAIL names: %s\n", fields.c_str());
            ++failed;
        }
    };
    auto const want = json{ { "active", 7 }, { "sel", { { "anchor", 1 }, { "focus", 2 } } } };
    expect(R"("active_descendant":7,"selection":{"anchor":1,"focus":2})", want);
    expect(R"("active":7,"sel":{"anchor":1,"focus":2})", want);
    /* The new name wins. */
    expect(R"("active_descendant":7,"active":8,"selection":{"anchor":1,"focus":2},"sel":{"anchor":0,"focus":0})", want);
    /* Either one hides a password, whatever the other says. */
    auto const hidden = json{ { "protected", true }, { "value", nullptr } };
    expect(R"("secret":true)", hidden);
    expect(R"("secret":"no")", hidden);
    expect(R"("secret":true,"protected":false)", hidden);
    expect(R"("secret":false,"protected":true)", hidden);
    return failed;
}

/* What an element opens (§7.3), and which ones can be partly checked. */
static int
check_states()
{
    auto failed = 0;
    auto const expect = [&](std::string const& fields, json const& want) {
        auto const update = R"({"full":true,"seq":1,"root":1,"focus":1,"name":"t","nodes":[{"id":1,)" + fields + "}]}";
        auto const r = apply_update(nullptr, update);
        if (!r.tree || !matches(want, to_json(*r.tree->nodes.at(1))))
        {
            std::printf("FAIL states: %s\n", fields.c_str());
            ++failed;
        }
    };
    for (auto const popup : { "menu", "listbox", "tree", "grid", "dialog" })
        expect(R"("role":"button","has_popup":")" + std::string{ popup } + '"', { { "has_popup", popup } });
    for (auto const wrong : { "true", "false", "null", R"("true")", R"("tooltip")", R"(["menu"])" })
        expect(R"("role":"button","has_popup":)" + std::string{ wrong }, { { "has_popup", nullptr } });
    for (auto const role : { "slider", "tablist", "toolbar", "menubar", "separator", "scrollbar", "listbox", "menu", "tree", "radiogroup" })
        for (auto const orientation : { "horizontal", "vertical" })
            expect(R"("orientation":")" + std::string{ orientation } + R"(","role":")" + role + '"', { { "orientation", orientation } });
    expect(R"("role":"slider")", { { "orientation", nullptr } });
    for (auto const wrong : { "true", "null", R"("undefined")", R"("Vertical")", R"(["vertical"])" })
        expect(R"("role":"slider","orientation":)" + std::string{ wrong }, { { "orientation", nullptr } });
    for (auto const role : { "button", "group", "list", "tab", "progressbar" })
        expect(R"("orientation":"vertical","role":")" + std::string{ role } + '"', { { "orientation", nullptr } });
    for (auto const role : { "radio", "menuitemradio", "switch" })
        expect(R"("checked":"mixed","role":")" + std::string{ role } + '"', { { "checked", false } });
    for (auto const role : { "checkbox", "menuitemcheckbox", "option", "treeitem" })
        expect(R"("checked":"mixed","role":")" + std::string{ role } + '"', { { "checked", "mixed" } });
    return failed;
}

int main(int argc, char* argv[])
{
    if (argc != 3)
        return 2;
    auto updates = std::ifstream{ argv[1] }, messages = std::ifstream{ argv[2] };
    auto const u = json::parse(updates), m = json::parse(messages);
    auto const failed = check_updates(u) + check_messages(m) + check_actions() + check_names() + check_states() + check_lines() + check_frames() + check_keys();
    std::printf("%zu updates, %zu messages, %d failed\n", u.size(), m.size(), failed);
    return failed ? 1 : 0;
}

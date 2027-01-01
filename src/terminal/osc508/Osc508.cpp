// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

#include "Osc508.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <random>
#include <set>
#include <stdexcept>
#include <utility>

#pragma warning(push, 0)
#include <nlohmann/json.hpp>
#pragma warning(pop)

namespace Microsoft::Console::Osc508
{

    using json = nlohmann::json;
    using namespace std::literals;

    /* §13 */
    static constexpr auto k_max_sequence = size_t{ 4096 };
    static constexpr auto k_max_message = size_t{ 1024 * 1024 };
    static constexpr auto k_max_nodes = size_t{ 10000 };
    static constexpr auto k_max_depth = 64;
    static constexpr auto k_max_children = size_t{ 2000 };
    static constexpr auto k_max_text = size_t{ 1024 };
    static constexpr auto k_max_value = size_t{ 16 * 1024 };
    static constexpr auto k_max_custom_actions = size_t{ 16 };
    static constexpr auto k_max_related = size_t{ 16 };

    static constexpr auto k_chunk_gap = uint64_t{ 1000 };
    static constexpr auto k_demand_retry = uint64_t{ 2000 };
    static constexpr auto k_demand_retry_max = uint64_t{ 60000 };
    static constexpr auto k_bad_tree_retry = uint64_t{ 10000 };
    static constexpr auto k_bad_tree_tries = 3;
    static constexpr auto k_max_held = size_t{ 2 * 1024 * 1024 };
    static constexpr auto k_announcements_per_second = 4;

    struct Rejected : std::runtime_error
    {
        using std::runtime_error::runtime_error;
    };

    bool
    Node::is_text_field() const noexcept
    {
        return role == "textbox" || role == "searchbox" ||
               (role == "combobox" && (value || sel) && !readonly);
    }

    bool
    Node::has_lines() const noexcept
    {
        return multiline || role == "document" || role == "code" || role == "log";
    }

    Live
    Node::liveness() const noexcept
    {
        if (live)
            return *live;
        return role == "alert"  ? Live::eASSERTIVE :
               role == "status" ? Live::ePOLITE :
                                  Live::eOFF;
    }

    /* A number without a fraction, however it's written. */
    static std::optional<int64_t>
    integer(json const& v)
    {
        if (v.is_number_unsigned())
        {
            auto const n = v.get<uint64_t>();
            if (n > uint64_t(INT64_MAX))
                return std::nullopt;
            return int64_t(n);
        }
        if (v.is_number_integer())
            return v.get<int64_t>();
        if (v.is_number_float())
        {
            auto const n = v.get<double>();
            if (std::trunc(n) == n && std::abs(n) < double(int64_t{ 1 } << 53))
                return int64_t(n);
        }
        return std::nullopt;
    }

    static std::optional<int64_t>
    ranged(json const& v, int64_t min, int64_t max)
    {
        auto const n = integer(v);
        return n && *n >= min && *n <= max ? n : std::nullopt;
    }

    /* For a number that's known to fit. */
    template<typename T>
    static std::optional<T>
    narrowed(std::optional<int64_t> n)
    {
        return n ? std::optional{ T(*n) } : std::nullopt;
    }

    static std::optional<uint32_t>
    node_id(json const& v)
    {
        return narrowed<uint32_t>(ranged(v, 1, UINT32_MAX));
    }

    static json const&
    field(json const& object, char const* name)
    {
        static auto const null = json{};
        auto const it = object.find(name);
        return it == object.end() ? null : *it;
    }

    /* A field that had another name before draft 0.3.22. Programs that are already
     * out still send the old one. */
    static json const&
    renamed(json const& object, char const* name, char const* old_name)
    {
        auto const& v = field(object, name);
        return v.is_null() ? field(object, old_name) : v;
    }

    /* Something the shape of the tree depends on, so it can't be ignored. */
    static json const&
    required_list(json const& object, char const* name)
    {
        static auto const empty = json::array();
        auto const& v = field(object, name);
        if (v.is_null())
            return empty;
        if (!v.is_array())
            throw Rejected{ "not a list" };
        return v;
    }

    /* Rejects control characters, and replaces each bidirectional override or
 * isolate with a zero width space, so that offsets still line up (§12.1).
 * The parser has checked that it's UTF-8.
 */
    static std::string
    clean(std::string text, size_t max, bool multiline = false)
    {
        if (text.size() > max)
            throw Rejected{ "text too long" };
        for (auto i = size_t{ 0 }; i < text.size(); ++i)
        {
            auto const c = uint8_t(text[i]);
            auto const at = [&](size_t n) { return i + n < text.size() ? uint8_t(text[i + n]) : 0; };
            if ((c < 0x20 && !(multiline && (c == '\n' || c == '\t'))) || c == 0x7f ||
                (c == 0xc2 && at(1) < 0xa0))
                throw Rejected{ "control character" };
            if (c == 0xe2 &&
                ((at(1) == 0x80 && at(2) >= 0xaa && at(2) <= 0xae) ||
                 (at(1) == 0x81 && at(2) >= 0xa6 && at(2) <= 0xa9)))
                text.replace(i, 3, "\xe2\x80\x8b");
        }
        return text;
    }

    static std::optional<std::string>
    text(json const& v)
    {
        if (!v.is_string())
            return std::nullopt;
        return clean(v.get<std::string>(), k_max_text);
    }

    /* The related nodes that count: the first different ones, up to a limit */
    static std::vector<uint32_t>
    ids(json const& v)
    {
        auto result = std::vector<uint32_t>{};
        if (!v.is_array())
            return result;
        for (auto const& item : v)
        {
            auto const id = node_id(item);
            if (!id || std::find(result.begin(), result.end(), *id) != result.end())
                continue;
            result.push_back(*id);
            if (result.size() == k_max_related)
                break;
        }
        return result;
    }

    static std::shared_ptr<Node const>
    parse_node(json const& v)
    {
        if (!v.is_object())
            throw Rejected{ "node isn't an object" };
        auto node = std::make_shared<Node>();

        auto const id = node_id(field(v, "id"));
        if (!id)
            throw Rejected{ "bad id" };
        node->id = *id;
        if (auto const& role = field(v, "role"); role.is_string())
            node->role = clean(role.get<std::string>(), SIZE_MAX);

        auto const& children = required_list(v, "children");
        if (children.size() > k_max_children)
            throw Rejected{ "too many children" };
        for (auto const& child : children)
        {
            auto const child_id = node_id(child);
            if (!child_id)
                throw Rejected{ "bad child" };
            node->children.push_back(*child_id);
        }

        node->label = text(field(v, "label"));
        node->description = text(field(v, "description"));
        node->placeholder = text(field(v, "placeholder"));
        node->lang = text(field(v, "lang"));
        node->labelled_by = ids(field(v, "labelled_by"));
        node->described_by = ids(field(v, "described_by"));
        node->controls = ids(field(v, "controls"));

        if (auto const& actions = field(v, "actions"); actions.is_array())
        {
            static auto const known = std::set<std::string, std::less<>>{
                "click",
                "focus",
                "expand",
                "collapse",
                "increment",
                "decrement",
                "scroll_into_view",
                "scroll_up",
                "scroll_down",
                "show_context_menu",
                "dismiss",
                "set_value",
                "set_selection",
            };
            for (auto const& action : actions)
            {
                if (!action.is_string())
                    continue;
                auto name = clean(action.get<std::string>(), SIZE_MAX);
                if (known.contains(name))
                    node->actions.push_back(std::move(name));
            }
        }
        if (auto const& actions = field(v, "custom_actions"); actions.is_array())
        {
            if (actions.size() > k_max_custom_actions)
                throw Rejected{ "too many custom actions" };
            for (auto const& action : actions)
            {
                if (!action.is_object())
                    continue;
                auto const action_id = ranged(field(action, "id"), 1, 65535);
                auto const& label = field(action, "label");
                if (action_id && label.is_string())
                    node->custom_actions.emplace_back(uint16_t(*action_id), *text(label));
            }
        }

        auto const flag = [&](char const* name) -> std::optional<bool> {
            auto const& f = field(v, name);
            return f.is_boolean() ? std::optional{ f.get<bool>() } : std::nullopt;
        };
        node->selected = flag("selected");
        node->expanded = flag("expanded");
        node->pressed = flag("pressed");
        node->busy = flag("busy").value_or(false);
        node->disabled = flag("disabled").value_or(false);
        node->required = flag("required").value_or(false);
        node->invalid = flag("invalid").value_or(false);
        node->multiline = flag("multiline").value_or(false);
        node->multiselectable = flag("multiselectable").value_or(false);
        node->readonly = flag("readonly").value_or(false);
        /* Any mistake counts as true, so that it can't expose a password. */
        auto const hides = [&](char const* name) { return flag(name).value_or(!field(v, name).is_null()); };
        node->is_protected = hides("secret") || hides("protected");

        if (auto const checked = flag("checked"))
            node->checked = *checked ? Checked::eTRUE : Checked::eFALSE;
        else if (field(v, "checked") == "mixed")
            /* These are either on or off. */
            node->checked = node->role == "radio" || node->role == "menuitemradio" || node->role == "switch" ? Checked::eFALSE : Checked::eMIXED;

        for (auto const& [name, popup] : { std::pair{ "menu", HasPopup::eMENU },
                                           std::pair{ "listbox", HasPopup::eLISTBOX },
                                           std::pair{ "tree", HasPopup::eTREE },
                                           std::pair{ "grid", HasPopup::eGRID },
                                           std::pair{ "dialog", HasPopup::eDIALOG } })
            if (field(v, "has_popup") == name)
                node->has_popup = popup;

        /* On any other role it means nothing. */
        for (auto const role : { "slider", "tablist", "toolbar", "menubar", "separator", "scrollbar", "listbox", "menu", "tree", "radiogroup" })
        {
            if (node->role != role)
                continue;
            if (field(v, "orientation") == "horizontal")
                node->orientation = Orientation::eHORIZONTAL;
            else if (field(v, "orientation") == "vertical")
                node->orientation = Orientation::eVERTICAL;
        }

        auto const number = [&](char const* name) -> std::optional<double> {
            auto const& f = field(v, name);
            if (!f.is_number())
                return std::nullopt;
            auto const n = f.get<double>();
            return std::isfinite(n) ? std::optional{ n } : std::nullopt;
        };
        node->num = number("num");
        node->min = number("min");
        node->max = number("max");
        node->step = number("step");

        auto const count = [&](char const* name, int64_t min) -> std::optional<uint32_t> {
            return narrowed<uint32_t>(ranged(field(v, name), min, UINT32_MAX));
        };
        node->pos = count("pos", 1);
        node->size = count("size", 0);
        node->level = count("level", 1);
        node->rows = count("rows", 0);
        node->cols = count("cols", 0);
        node->row = count("row", 0);
        node->col = count("col", 0);
        node->active = narrowed<uint32_t>(ranged(renamed(v, "active_descendant", "active"), 1, UINT32_MAX));

        if (auto const& live = field(v, "live"); live == "off")
            node->live = Live::eOFF;
        else if (live == "polite")
            node->live = Live::ePOLITE;
        else if (live == "assertive")
            node->live = Live::eASSERTIVE;

        if (auto const& sel = renamed(v, "selection", "sel"); sel.is_object())
        {
            auto const anchor = ranged(field(sel, "anchor"), 0, UINT32_MAX);
            auto const focus = ranged(field(sel, "focus"), 0, UINT32_MAX);
            if (anchor && focus)
                node->sel = { uint32_t(*anchor), uint32_t(*focus) };
        }
        if (auto const& bounds = field(v, "bounds"); bounds.is_array() && bounds.size() == 4)
        {
            auto cells = std::array<int, 4>{};
            auto usable = true;
            for (auto i = 0; i < 4; ++i)
            {
                auto const n = ranged(bounds[i], i < 2 ? -65535 : 0, 65535);
                usable = usable && n;
                cells[i] = int(n.value_or(0));
            }
            if (usable)
                node->bounds = cells;
        }

        /* A protected node must not carry its value (§12.3). */
        if (node->is_protected)
            node->sel.reset();
        else if (auto const& value = field(v, "value"); value.is_string())
            node->value = clean(value.get<std::string>(), k_max_value, node->has_lines());
        return node;
    }

    /* Checks the shape of the tree and drops what the root doesn't reach. */
    static void
    prune(Tree& tree)
    {
        auto seen = std::set<uint32_t>{ tree.root };
        auto todo = std::vector<std::pair<uint32_t, int>>{ { tree.root, 1 } };
        while (!todo.empty())
        {
            auto const [id, depth] = todo.back();
            todo.pop_back();
            auto const node = tree.get(id);
            if (!node)
                throw Rejected{ "missing node" };
            if (depth > k_max_depth)
                throw Rejected{ "too deep" };
            for (auto const child : node->children)
            {
                if (!seen.insert(child).second)
                    throw Rejected{ "two parents" };
                todo.emplace_back(child, depth + 1);
            }
        }
        std::erase_if(tree.nodes, [&](auto const& item) { return !seen.contains(item.first); });
        if (tree.nodes.size() > k_max_nodes)
            throw Rejected{ "too many nodes" };
    }

    /* Null if it isn't a JSON object, or doesn't decode (§3.3). */
    static json
    parse_object(std::string_view str)
    {
        auto v = json::parse(str, nullptr, false);
        return v.is_object() ? v : json{};
    }

    Applied
    apply_update(Tree const* old,
                 std::string_view str)
    {
        auto const update = parse_object(str);
        if (!update.is_object())
            return { Result::eINCOMPLETE };

        auto const full = field(update, "full") == true;
        try
        {
            auto const seq = ranged(field(update, "seq"), 0, (int64_t{ 1 } << 53) - 1);
            if (!seq)
                throw Rejected{ "no seq" };
            if (!full && (!old || uint64_t(*seq) != old->seq + 1))
                throw Rejected{ "out of sequence" };

            auto tree = std::make_shared<Tree>();
            if (!full)
                *tree = *old;
            tree->seq = uint64_t(*seq);

            if (auto const& root = field(update, "root"); !root.is_null())
            {
                auto const id = node_id(root);
                if (!id)
                    throw Rejected{ "bad root" };
                tree->root = *id;
            }
            else if (full)
            {
                throw Rejected{ "no root" };
            }
            if (auto const focus = integer(field(update, "focus")))
                /* One that can't be an id names no node, like 0. */
                tree->focus = *focus > 0 && *focus <= UINT32_MAX ? uint32_t(*focus) : 0;
            else if (full)
                throw Rejected{ "no focus" };
            if (auto name = text(field(update, "name")))
                tree->name = std::move(*name);
            else if (full)
                throw Rejected{ "no name" };

            if (auto const& presentation = field(update, "presentation");
                presentation == "replace" || presentation == "supplement")
                tree->supplement = presentation == "supplement";
            if (auto const it = update.find("region"); it != update.end())
            {
                if (it->is_null())
                {
                    tree->region.reset();
                }
                else if (it->is_object())
                {
                    if (auto const rows = ranged(field(*it, "rows"), 1, 65535))
                    {
                        auto const cursor = ranged(field(*it, "cursor"), 0, *rows - 1);
                        tree->region = { uint32_t(*rows),
                                         uint32_t(cursor.value_or(*rows - 1)) };
                    }
                }
            }

            auto const& nodes = required_list(update, "nodes");
            if (nodes.size() > k_max_nodes)
                throw Rejected{ "too many nodes" };
            auto sent = std::set<uint32_t>{};
            for (auto const& v : nodes)
            {
                auto node = parse_node(v);
                auto const id = node->id;
                if (!sent.insert(id).second)
                    throw Rejected{ "node sent twice" };
                tree->nodes.insert_or_assign(id, std::move(node));
            }
            for (auto const& v : required_list(update, "removed"))
            {
                auto const id = integer(v);
                if (!id)
                    throw Rejected{ "bad removed" };
                if (*id > 0 && *id <= UINT32_MAX)
                    tree->nodes.erase(uint32_t(*id));
            }

            prune(*tree);
            if (!tree->get(tree->focus))
                tree->focus = tree->root;
            return { Result::eAPPLIED, full, std::move(tree) };
        }
        catch (Rejected const&)
        {
            return { Result::eREJECTED, full };
        }
    }

    std::optional<Key>
    Key::random()
    {
        try
        {
            /* This is cryptographically secure in Microsoft's library. */
            auto device = std::random_device{};
            auto key = Key{};
            for (auto& part : key.parts)
                /* An empty parameter counts as 0 (§5), so no part is 0. */
                while (part == 0)
                    part = static_cast<uint16_t>(device());
            return key;
        }
        catch (std::exception const&)
        {
            return std::nullopt;
        }
    }

    std::string
    Key::str(char separator) const
    {
        return std::to_string(parts[0]) + separator + std::to_string(parts[1]) + separator + std::to_string(parts[2]);
    }

    void
    Session::enable(bool alternate_screen,
                    uint64_t now)
    {
        end();
        auto const key = m_new_key();
        if (!key)
            return;
        m_enabled = true;
        m_key = key->str('.');
        m_started_on_alternate = alternate_screen;
        /* Version 1, the limits in KiB, and 7 for both kinds of action and bounds,
         * and the key (§5.1). */
        m_replies += "\x1b[?508;1;1;4;1024;10000;7;" + key->str(';') + "y";
        if (m_wanted)
            demand(k_demand_retry, now, false);
    }

    /* The program isn't told: it has usually gone, and a shell would take a
 * reply for typing (§6.5). */
    void
    Session::end() noexcept
    {
        m_enabled = false;
        m_key.clear();
        m_numeric_actions = false;
        m_text_actions = false;
        m_tree.reset();
        m_partial.reset();
        m_waiting.reset();
        m_held.clear();
        m_held_size = 0;
        m_bad_trees = 0;
        m_replies.clear();
        m_announcements.clear();
    }

    void
    Session::set_mode(int mode,
                      bool set,
                      bool alternate_screen,
                      uint64_t now)
    {
        if (mode == k_mode_session)
            set ? enable(alternate_screen, now) : end();
        else if (m_enabled) /* these belong to a session (§6.2) */
            (mode == k_mode_numeric_actions ? m_numeric_actions : m_text_actions) = set;
    }

    static bool
    is_text_action(std::string_view name) noexcept
    {
        return name == "set_value"sv || name == "set_selection"sv;
    }

    bool
    Session::accepts(Node const& node,
                     std::string_view action) const noexcept
    {
        return !node.disabled && (is_text_action(action) ? m_text_actions : m_numeric_actions) &&
               std::ranges::find(node.actions, action) != node.actions.end();
    }

    static std::string
    encode_base64(std::string_view str)
    {
        static constexpr auto digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"sv;
        auto result = std::string{};
        auto bits = uint32_t{ 0 };
        auto count = 0;
        for (auto const ch : str)
        {
            bits = (bits << 8) | uint8_t(ch);
            count += 8;
            while (count >= 6)
            {
                count -= 6;
                result += digits[(bits >> count) & 63];
            }
        }
        if (count > 0)
            result += digits[(bits << (6 - count)) & 63];
        return result;
    }

    std::string
    Session::action(uint32_t id,
                    std::string_view name,
                    uint16_t custom,
                    std::string_view str) const
    {
        /* The program may have moved on since this was offered. */
        auto const node = m_enabled && m_tree ? m_tree->get(id) : nullptr;
        if (!node)
            return {};
        if (name == "custom"sv)
        {
            if (!m_numeric_actions || node->disabled ||
                std::ranges::find(node->custom_actions, custom, [](auto const& a) { return a.first; }) ==
                    node->custom_actions.end())
                return {};
        }
        else if (!accepts(*node, name))
        {
            return {};
        }
        if (is_text_action(name))
            return "\x1b]508;t=action:node=" + std::to_string(id) + ":do=" + std::string{ name } +
                   ";" + encode_base64(str) + "\x1b\\";

        /* In the order of their codes, from 1 (§9.1). */
        static constexpr auto codes = std::array{
            "click"sv,
            "focus"sv,
            "expand"sv,
            "collapse"sv,
            "increment"sv,
            "decrement"sv,
            "scroll_into_view"sv,
            "scroll_up"sv,
            "scroll_down"sv,
            "show_context_menu"sv,
            "dismiss"sv,
            "custom"sv,
        };
        auto const code = std::ranges::find(codes, name);
        if (code == codes.end())
            return {};
        auto result = "\x1b[?508;4;" + std::to_string(id >> 16) + ";" + std::to_string(id & 0xffff) +
                      ";" + std::to_string(code - codes.begin() + 1);
        if (custom)
            result += ";" + std::to_string(custom);
        return result + "y";
    }

    std::string
    Session::set_value(uint32_t id,
                       std::string_view value) const
    {
        auto const node = m_tree ? m_tree->get(id) : nullptr;
        if (!node)
            return {};
        auto text = std::string{};
        for (auto i = size_t{ 0 }; i < value.size(); ++i)
        {
            auto const ch = uint8_t(value[i]);
            if ((ch < 0x20 && !(node->has_lines() && (ch == '\n' || ch == '\t'))) || ch == 0x7f)
                continue;
            if (ch == 0xc2 && i + 1 < value.size() && uint8_t(value[i + 1]) < 0xa0)
            {
                ++i;
                continue;
            }
            text += char(ch);
        }
        return action(id, "set_value"sv, 0, json::object({ { "value", text } }).dump(-1, ' ', false, json::error_handler_t::replace));
    }

    std::string
    Session::set_value(uint32_t id,
                       double value) const
    {
        /* JSON can't say these. */
        if (!std::isfinite(value))
            return {};
        return action(id, "set_value"sv, 0, json::object({ { "num", value } }).dump());
    }

    std::string
    Session::set_selection(uint32_t id,
                           uint32_t anchor,
                           uint32_t focus) const
    {
        return action(id, "set_selection"sv, 0, json::object({ { "anchor", anchor }, { "focus", focus } }).dump());
    }

    void
    Session::set_wanted(uint64_t now)
    {
        if (std::exchange(m_wanted, true) || !m_enabled)
            return;
        demand(k_demand_retry, now, false);
    }

    void
    Session::screen_changed(bool alternate_screen) noexcept
    {
        if (m_enabled && m_started_on_alternate && !alternate_screen)
            end();
    }

    void
    Session::poll(uint64_t now)
    {
        if (!m_enabled)
            return;
        if (m_waiting && m_waiting->retry_at && now >= *m_waiting->retry_at)
            demand(std::min(m_waiting->delay * 2, k_demand_retry_max), now, m_waiting->resync);
    }

    void
    Session::demand(uint64_t delay,
                    uint64_t now,
                    bool resync)
    {
        m_waiting = Waiting{ now + delay, delay, resync };
        m_replies += resync ? "\x1b[?508;2;1y" : "\x1b[?508;2y";
    }

    /* Part of a full update has come, so it isn't overdue yet. */
    void
    Session::arriving(uint64_t now) noexcept
    {
        if (m_waiting && m_waiting->retry_at)
            m_waiting->retry_at = std::max(*m_waiting->retry_at, now + k_demand_retry);
    }

    std::optional<Session::Params>
    Session::parse_params(std::string_view str)
    {
        auto const digits = [](std::string_view s, uint32_t max) -> std::optional<uint32_t> {
            auto n = uint32_t{};
            auto const [end, err] = std::from_chars(s.data(), s.data() + s.size(), n);
            if (err != std::errc{} || end != s.data() + s.size() || n > max)
                return std::nullopt;
            return n;
        };
        auto params = Params{};
        while (!str.empty())
        {
            auto const pair = str.substr(0, str.find(':'));
            str.remove_prefix(std::min(pair.size() + 1, str.size()));
            if (pair.size() < 2 || pair[1] != '=')
                continue; /* every key we know is one letter */
            auto const value = pair.substr(2);
            switch (pair[0])
            {
            case 't':
                params.kind = value;
                break;
            case 'i':
                params.id = digits(value, INT32_MAX);
                break;
            case 'n':
                params.index = digits(value, UINT32_MAX);
                break;
            case 'm':
                params.more = value == "1";
                break;
            case 'f':
                params.full = value == "1";
                break;
            case 'k':
                params.key = value;
                break;
            default:
                break;
            }
        }
        if (params.kind != "update" && params.kind != "clear" && params.kind != "announce")
            return std::nullopt;
        if (params.kind != "update")
            params.full = false;
        return params;
    }

    /* Base64 with or without padding, but nothing else in it. */
    static std::optional<std::string>
    decode_base64(std::string_view encoded)
    {
        while (encoded.ends_with('='))
            encoded.remove_suffix(1);
        if (std::ranges::any_of(encoded, [](char c) { return !(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') &&
                                                             !(c >= '0' && c <= '9') && c != '+' && c != '/'; }))
            return std::nullopt;
        if (encoded.size() % 4 == 1)
            return std::nullopt;
        auto result = std::string{};
        result.reserve(encoded.size() / 4 * 3 + 2);
        auto bits = uint32_t{ 0 };
        auto count = 0;
        for (auto const ch : encoded)
        {
            auto const v = ch >= 'A' && ch <= 'Z' ? ch - 'A' :
                           ch >= 'a' && ch <= 'z' ? ch - 'a' + 26 :
                           ch >= '0' && ch <= '9' ? ch - '0' + 52 :
                           ch == '+'              ? 62 :
                                                    63;
            bits = (bits << 6) | uint32_t(v);
            count += 6;
            if (count >= 8)
            {
                count -= 8;
                result += char((bits >> count) & 0xff);
            }
        }
        return result.size() <= k_max_message ? std::optional{ std::move(result) } : std::nullopt;
    }

    void
    Session::sequence(std::string_view str,
                      size_t length,
                      uint64_t now)
    {
        if (!m_enabled)
            return;

        auto const semicolon = str.find(';');
        auto const payload = semicolon == str.npos ? ""sv : str.substr(semicolon + 1);
        auto const params = parse_params(str.substr(0, semicolon));
        if (!params)
            return;

        /* Without the key it's text that was only printed, such as a file or a
         * log with a sequence in it. It's as if it wasn't there, so it doesn't
         * interrupt a message in chunks either (§6.2). */
        if (params->key != m_key)
            return;

        /* Anything that doesn't continue an unfinished message discards it,
         * and what's left of that one is then ignored, since its chunks don't
         * have the index 0 (§3.3). */
        if (m_partial &&
            (!params->id || params->id != m_partial->params.id ||
             params->kind != m_partial->params.kind ||
             params->full != m_partial->params.full ||
             params->index != m_partial->next ||
             now - m_partial->last > k_chunk_gap))
            m_partial.reset();
        if (!m_partial && (params->more || params->index) && (!params->id || params->index != 0u))
            return;

        auto const so_far = m_partial ? m_partial->encoded.size() : 0;
        if (length > k_max_sequence || so_far + payload.size() > (k_max_message + 2) / 3 * 4)
        {
            m_partial.reset();
            return;
        }

        if (params->more)
        {
            if (!m_partial)
                m_partial = Partial{ *params };
            m_partial->last = now;
            ++m_partial->next;
            m_partial->encoded += payload;
            if (params->full)
                arriving(now);
            return;
        }

        auto encoded = m_partial ? std::move(m_partial->encoded) : std::string{};
        m_partial.reset();
        encoded += payload;

        auto message = params->kind == "clear" ? std::string{} : decode_base64(encoded);
        if (!message)
            return;
        auto whole = Held{ params->kind, std::move(*message), params->full, now };
        if (!m_synchronized)
        {
            receive(whole);
            return;
        }
        if (whole.full)
            arriving(now);
        m_held_size += whole.message.size();
        m_held.push_back(std::move(whole));
        /* A program that sends more than this in one frame gets it applied early. */
        if (m_held_size > k_max_held)
            release();
    }

    void
    Session::receive(Held const& message)
    {
        if (message.kind == "clear")
        {
            m_tree.reset();
            m_waiting.reset();
        }
        else if (message.kind == "update")
        {
            update(message.message, message.full, message.at);
        }
        else
        {
            announce(message.message, message.at);
        }
    }

    void
    Session::release()
    {
        m_held_size = 0;
        for (auto const& message : std::exchange(m_held, {}))
            receive(message);
    }

    void
    Session::set_synchronized(bool synchronized)
    {
        m_synchronized = synchronized;
        if (!synchronized)
            release();
    }

    void
    Session::update(std::string_view str,
                    bool full,
                    uint64_t now)
    {
        /* Until the full update comes, only a full one can be used. */
        if (!full && m_waiting)
            return;
        auto applied = apply_update(m_tree.get(), str);
        if (applied.result == Result::eINCOMPLETE || applied.full != full)
            return; /* as if it never came */

        if (applied.result == Result::eAPPLIED)
        {
            if (full)
                m_waiting.reset();
            m_tree = std::move(applied.tree);
        }
        else if (full)
        {
            /* It would most likely build the same tree again, so asking
                 * at once would loop forever (§8.4). */
            m_tree.reset();
            auto const again = m_wanted && ++m_bad_trees <= k_bad_tree_tries;
            m_waiting = Waiting{ again ? std::optional{ now + k_bad_tree_retry } : std::nullopt,
                                 k_bad_tree_retry,
                                 true };
        }
        else if (m_wanted)
        {
            demand(k_demand_retry, now, true);
        }
    }

    void
    Session::announce(std::string_view str,
                      uint64_t now)
    {
        auto const message = parse_object(str);
        if (!message.is_object())
            return;
        auto said = std::optional<std::string>{};
        try
        {
            said = text(field(message, "text"));
        }
        catch (Rejected const&)
        {
        }
        if (!said)
            return;

        if (now - m_announce_start >= 1000)
        {
            m_announce_start = now;
            m_announce_count = 0;
        }
        auto announcement = Announcement{ std::move(*said), field(message, "priority") == "assertive" };
        if (m_announce_count >= k_announcements_per_second && !m_announcements.empty())
        {
            /* Too many, so the latest replaces the last one waiting. */
            m_announcements.back() = std::move(announcement);
            return;
        }
        ++m_announce_count;
        m_announcements.push_back(std::move(announcement));
    }

} // namespace Microsoft::Console::Osc508

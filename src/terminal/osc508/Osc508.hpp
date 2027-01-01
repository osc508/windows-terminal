// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* The protocol side of OSC 508: sessions, messages and trees. Nothing here
 * knows about Windows or reads a clock; `now` is in milliseconds on any clock
 * that never goes backwards. Section numbers are those of the specification,
 * https://osc508.github.io/spec/
 */

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Microsoft::Console::Osc508
{

    enum class Live
    {
        eOFF,
        ePOLITE,
        eASSERTIVE
    };
    enum class Checked
    {
        eFALSE,
        eTRUE,
        eMIXED
    };

    enum class HasPopup
    {
        eMENU,
        eLISTBOX,
        eTREE,
        eGRID,
        eDIALOG
    };

    enum class Orientation
    {
        eHORIZONTAL,
        eVERTICAL
    };

    struct Selection
    {
        uint32_t anchor;
        uint32_t focus;
    };

    struct Region
    {
        uint32_t rows;
        uint32_t cursor;
    };

    /* A node (§7.3), without the fields that couldn't be used (§8.6). */
    struct Node
    {
        uint32_t id{ 0 };
        std::string role{ "generic" };
        std::optional<std::string> label, value, description, placeholder, lang;
        std::vector<uint32_t> children, labelled_by, described_by, controls;
        std::vector<std::string> actions;
        std::vector<std::pair<uint16_t, std::string>> custom_actions;
        std::optional<bool> selected, expanded, pressed;
        std::optional<Checked> checked;
        std::optional<HasPopup> has_popup;
        std::optional<Orientation> orientation;
        bool busy{ false }, disabled{ false }, required{ false },
            invalid{ false }, is_protected{ false }, multiline{ false },
            multiselectable{ false }, readonly{ false };
        std::optional<double> num, min, max, step;
        std::optional<uint32_t> pos, size, level, rows, cols, row, col, active;
        std::optional<Live> live;
        std::optional<Selection> sel;
        std::optional<std::array<int, 4>> bounds;

        bool is_text_field() const noexcept;
        /* Whether the value can have newlines and tabs (§12.1). */
        bool has_lines() const noexcept;
        Live liveness() const noexcept;
    };

    /* A program's whole tree. Every node is reachable from the root, has one
 * parent, and lists only children that exist. Nodes never change once
 * stored, so copies of a tree share them.
 */
    struct Tree
    {
        std::string name;
        uint64_t seq{ 0 };
        uint32_t root{ 0 };
        uint32_t focus{ 0 };
        bool supplement{ false };
        std::optional<Region> region;
        std::map<uint32_t, std::shared_ptr<Node const>> nodes;

        Node const* get(uint32_t id) const noexcept
        {
            auto const it = nodes.find(id);
            return it == nodes.end() ? nullptr : it->second.get();
        }
    };

    enum class Result
    {
        eAPPLIED,
        eREJECTED,
        eINCOMPLETE
    };

    struct Applied
    {
        Result result;
        bool full{ false }; /* what the payload says, if it could be read */
        std::shared_ptr<Tree const> tree{};
    };

    /* The tree after an update, given the one before it, or nullptr. */
    Applied apply_update(Tree const* old, std::string_view json);

    struct Announcement
    {
        std::string text;
        bool assertive;
    };

    /* Tells the program that started a session from text that is only printed,
     * such as a file or a log. It's sent to the program with the capabilities,
     * where printed text can't see it, and every sequence has to repeat it
     * (§6.2). Never log it or show it.
     */
    struct Key {
        std::array<uint16_t, 3> parts{};

        /* A new one, or nothing if the system has no randomness to give. */
        static std::optional<Key> random();

        /* The parts in decimal, with @separator between them. */
        std::string str(char separator) const;
    };

    /* One terminal's side of the protocol. */
    class Session
    {
    public:
        static constexpr int k_mode_session = 2508;
        static constexpr int k_mode_numeric_actions = 2509;
        static constexpr int k_mode_text_actions = 2510;

        static constexpr bool is_mode(int mode) noexcept
        {
            return mode >= k_mode_session && mode <= k_mode_text_actions;
        }

        /* The value for DECRPM. */
        int mode_value(int mode) const noexcept
        {
            auto const set = mode == k_mode_session         ? m_enabled :
                             mode == k_mode_numeric_actions ? m_numeric_actions :
                                                              m_text_actions;
            return set ? 1 : 2;
        }

        /* Whether the program can be sent an action the node lists (§9.3). */
        bool accepts(Node const& node, std::string_view action) const noexcept;

        /* What to write to the program to ask for an action, or nothing if
         * it can't be asked. @custom is for custom actions, and @json for
         * those with text. */
        std::string action(uint32_t id, std::string_view name, uint16_t custom = 0, std::string_view json = {}) const;
        std::string set_value(uint32_t id, std::string_view value) const;
        std::string set_value(uint32_t id, double value) const;
        std::string set_selection(uint32_t id, uint32_t anchor, uint32_t focus) const;

        void set_mode(int mode, bool set, bool alternate_screen, uint64_t now);

        /* Where the key of each new session comes from. Tests need known ones. */
        void set_key_source(std::function<std::optional<Key>()> source) { m_new_key = std::move(source); }

        /* Every session gets a new key, also if the mode was already set.
         * Without one there's no session. */
        void enable(bool alternate_screen, uint64_t now);
        void end() noexcept;
        void set_wanted(uint64_t now);
        void screen_changed(bool alternate_screen) noexcept;

        /* Follows DEC mode 2026. While it's set, messages wait, and they're all applied when
         * it's reset, so that they come with their frame (§8.5). */
        void set_synchronized(bool synchronized);
        bool is_synchronized() const noexcept { return m_synchronized; }
        /* Whether any messages are waiting for their frame. */
        bool has_held() const noexcept { return !m_held.empty(); }

        /* Call about once a second while enabled. */
        void poll(uint64_t now);

        /* An OSC 508. @str is what follows "508;", and @length is that of
         * the whole sequence, from ESC to the end of ST. */
        void sequence(std::string_view str, size_t length, uint64_t now);

        bool enabled() const noexcept { return m_enabled; }
        auto const& tree() const noexcept { return m_tree; }
        std::string take_replies() { return std::exchange(m_replies, {}); }
        auto take_announcements() { return std::exchange(m_announcements, {}); }
        bool has_announcements() const noexcept { return !m_announcements.empty(); }

    private:
        struct Params
        {
            std::string kind;
            std::optional<uint32_t> id, index;
            bool more{ false }, full{ false };
            std::string key{};
        };
        struct Partial
        {
            Params params;
            uint32_t next{ 0 };
            uint64_t last{ 0 };
            std::string encoded{};
        };
        /* A whole message that waits for its frame. */
        struct Held
        {
            std::string kind;
            std::string message;
            bool full;
            uint64_t at;
        };
        /* Waiting for a full update; incremental ones are ignored. */
        struct Waiting
        {
            std::optional<uint64_t> retry_at;
            uint64_t delay;
            bool resync;
        };

        static std::optional<Params> parse_params(std::string_view str);
        void demand(uint64_t delay, uint64_t now, bool resync);
        void arriving(uint64_t now) noexcept;
        void receive(Held const& message);
        void release();
        void update(std::string_view json, bool full, uint64_t now);
        void announce(std::string_view json, uint64_t now);

        bool m_enabled{ false };
        bool m_wanted{ false };
        std::function<std::optional<Key>()> m_new_key{ &Key::random };
        std::string m_key{}; /* as sequences have to give it */
        bool m_numeric_actions{ false };
        bool m_text_actions{ false };
        bool m_started_on_alternate{ false };
        std::shared_ptr<Tree const> m_tree{};
        std::optional<Partial> m_partial{};
        std::optional<Waiting> m_waiting{};
        bool m_synchronized{ false };
        std::vector<Held> m_held{};
        size_t m_held_size{ 0 };
        int m_bad_trees{ 0 };
        std::string m_replies{};
        std::vector<Announcement> m_announcements{};
        uint64_t m_announce_start{ 0 };
        int m_announce_count{ 0 };
    };

} // namespace Microsoft::Console::Osc508

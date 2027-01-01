// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

#include "pch.h"
#include "SemanticNodeAutomationPeer.h"

#include "SemanticTextRange.h"
#include "TermControl.h"
#include "../../terminal/osc508/Language.hpp"
#include "../../types/inc/CodepointWidthDetector.hpp"

#include <UIAutomationCoreApi.h> // UIA_E_NOTSUPPORTED
#include <winrt/Windows.ApplicationModel.Resources.Core.h>

using namespace winrt::Windows::Foundation;
using namespace winrt::Windows::UI::Xaml::Automation;
using namespace winrt::Windows::UI::Xaml::Automation::Peers;
using namespace ::Microsoft::Console::Osc508;
using namespace std::literals;

// The Win32 headers have an interface and enumerations with the same names.
using XamlProvider = winrt::Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple;
using XamlScrollAmount = winrt::Windows::UI::Xaml::Automation::ScrollAmount;
using XamlWindowState = winrt::Windows::UI::Xaml::Automation::WindowVisualState;
using XamlInteractionState = winrt::Windows::UI::Xaml::Automation::WindowInteractionState;

namespace winrt::Microsoft::Terminal::Control::implementation
{
    // IValueProvider and IRangeValueProvider both have a Value, of different types, so one object can't
    // be both.
    struct SemanticRangeProvider : winrt::implements<SemanticRangeProvider, winrt::Windows::UI::Xaml::Automation::Provider::IRangeValueProvider>
    {
        explicit SemanticRangeProvider(winrt::com_ptr<SemanticNodeAutomationPeer> peer) :
            _peer{ std::move(peer) } {}

        bool IsReadOnly() const { return _peer->IsNumberReadOnly(); }
        double Value() const { return _get(&Node::num, 0); }
        double Minimum() const { return _get(&Node::min, 0); }
        double Maximum() const { return _get(&Node::max, 100); }
        double SmallChange() const { return _get(&Node::step, 1); }
        double LargeChange() const { return SmallChange(); }
        void SetValue(const double value) const { _peer->SetNumber(value); }

    private:
        double _get(std::optional<double> Node::*field, const double fallback) const
        {
            const auto node = _peer->Current();
            return node ? ((*node).*field).value_or(fallback) : fallback;
        }

        winrt::com_ptr<SemanticNodeAutomationPeer> _peer;
    };

    // Scrolls a page at a time, which is all that the protocol has. The program doesn't say how far it is, so the
    // percentage only tells whether there's more.
    struct SemanticScrollProvider : winrt::implements<SemanticScrollProvider, winrt::Windows::UI::Xaml::Automation::Provider::IScrollProvider>
    {
        explicit SemanticScrollProvider(winrt::com_ptr<SemanticNodeAutomationPeer> peer) :
            _peer{ std::move(peer) } {}

        bool HorizontallyScrollable() const noexcept { return false; }
        double HorizontalScrollPercent() const noexcept { return NoScroll; }
        double HorizontalViewSize() const noexcept { return 100; }
        bool VerticallyScrollable() const noexcept { return true; }
        double VerticalScrollPercent() const { return !_peer->Accepts("scroll_up"sv) ? 0 : _peer->Accepts("scroll_down"sv) ? 50 : 100; }
        double VerticalViewSize() const noexcept { return 50; }

        void Scroll(const XamlScrollAmount across, const XamlScrollAmount down) const
        {
            if (across != XamlScrollAmount::NoAmount)
            {
                throw winrt::hresult_error(UIA_E_INVALIDOPERATION);
            }
            switch (down)
            {
            case XamlScrollAmount::LargeDecrement:
            case XamlScrollAmount::SmallDecrement:
                _peer->Act("scroll_up"sv);
                break;
            case XamlScrollAmount::LargeIncrement:
            case XamlScrollAmount::SmallIncrement:
                _peer->Act("scroll_down"sv);
                break;
            default:
                break;
            }
        }

        void SetScrollPercent(const double across, const double down) const
        {
            if (across != NoScroll || down != NoScroll)
            {
                throw winrt::hresult_error(UIA_E_INVALIDOPERATION);
            }
        }

    private:
        static constexpr double NoScroll = -1; // ScrollPatternIdentifiers::NoScroll()

        winrt::com_ptr<SemanticNodeAutomationPeer> _peer;
    };

    // Windows closes things with this pattern, and it's the only way to ask for it.
    struct SemanticWindowProvider : winrt::implements<SemanticWindowProvider, winrt::Windows::UI::Xaml::Automation::Provider::IWindowProvider>
    {
        explicit SemanticWindowProvider(winrt::com_ptr<SemanticNodeAutomationPeer> peer) :
            _peer{ std::move(peer) } {}

        bool IsModal() const { return _peer->IsDialogCore(); }
        bool IsTopmost() const noexcept { return false; }
        bool Maximizable() const noexcept { return false; }
        bool Minimizable() const noexcept { return false; }
        XamlInteractionState InteractionState() const noexcept { return XamlInteractionState::ReadyForUserInteraction; }
        XamlWindowState VisualState() const noexcept { return XamlWindowState::Normal; }
        void Close() const { _peer->Act("dismiss"sv); }
        void SetVisualState(XamlWindowState /*state*/) const { throw winrt::hresult_error(UIA_E_INVALIDOPERATION); }
        bool WaitForInputIdle(int32_t /*milliseconds*/) const noexcept { return true; }

    private:
        winrt::com_ptr<SemanticNodeAutomationPeer> _peer;
    };

    static AutomationControlType controlType(const std::string& role)
    {
        // These follow the ARIA mappings that browsers use, https://www.w3.org/TR/core-aam/
        static const std::unordered_map<std::string_view, AutomationControlType> types{
            { "alertdialog", AutomationControlType::Pane },
            { "button", AutomationControlType::Button },
            { "cell", AutomationControlType::DataItem },
            { "checkbox", AutomationControlType::CheckBox },
            { "code", AutomationControlType::Text },
            { "columnheader", AutomationControlType::DataItem },
            { "combobox", AutomationControlType::ComboBox },
            { "dialog", AutomationControlType::Pane },
            { "document", AutomationControlType::Document },
            { "grid", AutomationControlType::DataGrid },
            { "gridcell", AutomationControlType::DataItem },
            { "heading", AutomationControlType::Text },
            { "image", AutomationControlType::Image },
            { "link", AutomationControlType::Hyperlink },
            { "list", AutomationControlType::List },
            { "listbox", AutomationControlType::List },
            { "listitem", AutomationControlType::ListItem },
            { "menu", AutomationControlType::Menu },
            { "menubar", AutomationControlType::MenuBar },
            { "menuitem", AutomationControlType::MenuItem },
            { "menuitemcheckbox", AutomationControlType::MenuItem },
            { "menuitemradio", AutomationControlType::MenuItem },
            { "meter", AutomationControlType::ProgressBar },
            { "option", AutomationControlType::ListItem },
            { "paragraph", AutomationControlType::Text },
            { "progressbar", AutomationControlType::ProgressBar },
            { "radio", AutomationControlType::RadioButton },
            { "row", AutomationControlType::DataItem },
            { "rowheader", AutomationControlType::DataItem },
            { "scrollbar", AutomationControlType::ScrollBar },
            { "searchbox", AutomationControlType::Edit },
            { "separator", AutomationControlType::Separator },
            { "slider", AutomationControlType::Slider },
            { "spinbutton", AutomationControlType::Spinner },
            { "status", AutomationControlType::StatusBar },
            { "switch", AutomationControlType::Button },
            { "tab", AutomationControlType::TabItem },
            { "table", AutomationControlType::Table },
            { "tablist", AutomationControlType::Tab },
            // Not a pane, as in browsers, because NVDA leaves out what a pane is called.
            { "tabpanel", AutomationControlType::Group },
            { "terminal", AutomationControlType::Document },
            { "text", AutomationControlType::Text },
            { "textbox", AutomationControlType::Edit },
            { "toolbar", AutomationControlType::ToolBar },
            { "tooltip", AutomationControlType::ToolTip },
            { "tree", AutomationControlType::Tree },
            { "treeitem", AutomationControlType::TreeItem },
        };
        const auto it = types.find(role);
        return it == types.end() ? AutomationControlType::Group : it->second;
    }

    // Whether it's a paragraph that only holds others together, such as a sentence with a link in it.
    static bool isParagraphOfNodes(const Node& node)
    {
        const auto isEmpty = [](const std::optional<std::string>& text) { return !text || text->empty(); };
        return node.role == "paragraph" && !node.children.empty() && isEmpty(node.label) && isEmpty(node.value) && node.labelled_by.empty();
    }

    static AutomationControlType controlType(const Node& node)
    {
        // Text elements inside another one were skipped by Narrator, which only read the links between them.
        // So a paragraph of nodes is a group, as in Chromium. It has no name, so IsControlElementCore leaves
        // it out, and its children are read as if they were next to what's around it. A paragraph with words
        // of its own is still text. As a group, its name could be said whenever the focus comes into it.
        if (isParagraphOfNodes(node))
        {
            return AutomationControlType::Group;
        }
        // A combo box that takes typing is an edit control, as the one inside a native combo box is. NVDA
        // doesn't echo what's typed in anything else.
        return node.role == "combobox" && node.is_text_field() ? AutomationControlType::Edit : controlType(node.role);
    }

    static bool isAnyOf(const std::string_view role, const std::initializer_list<std::string_view> roles)
    {
        return std::ranges::find(roles, role) != roles.end();
    }

    // Whether the terminal's own words are in English. The same as in CommandPaletteItems.h.
    static bool isEnglish()
    {
        static const auto english = [] {
            try
            {
                const auto context{ winrt::Windows::ApplicationModel::Resources::Core::ResourceContext::GetForViewIndependentUse() };
                const auto qualifiers{ context.QualifierValues() };
                if (const auto language{ qualifiers.TryLookup(L"language") })
                {
                    return til::starts_with_insensitive_ascii(*language, L"en-");
                }
            }
            catch (...)
            {
                LOG_CAUGHT_EXCEPTION();
            }
            return false;
        }();
        return english;
    }

    // Whether it's selected, if that's known. A radio button's `checked` is this too, because UI Automation
    // never lets one be toggled: pressing it again doesn't uncheck it.
    static std::optional<bool> selection(const Node& node)
    {
        if (node.role == "radio" && node.checked)
        {
            return *node.checked == Checked::eTRUE;
        }
        return node.selected;
    }

    static bool isToggle(const Node& node)
    {
        return node.role != "radio" && (node.checked || node.pressed);
    }

    static Windows::UI::Xaml::Automation::ToggleState toggleState(const Node& node)
    {
        using State = Windows::UI::Xaml::Automation::ToggleState;
        if (node.checked)
        {
            return *node.checked == Checked::eMIXED ? State::Indeterminate :
                   *node.checked == Checked::eTRUE  ? State::On :
                                                      State::Off;
        }
        return node.pressed.value_or(false) ? State::On : State::Off;
    }

    static Windows::UI::Xaml::Automation::ExpandCollapseState expandState(const Node& node)
    {
        using State = Windows::UI::Xaml::Automation::ExpandCollapseState;
        return !node.expanded ? State::LeafNode : *node.expanded ? State::Expanded :
                                                                    State::Collapsed;
    }

    static int32_t clamped(const std::optional<uint32_t> value)
    {
        // UI Automation counts from 1 too, and -1 is XAML's "not set".
        return value ? static_cast<int32_t>(std::min<uint32_t>(*value, INT32_MAX)) : -1;
    }

    SemanticNodeAutomationPeer::SemanticNodeAutomationPeer(winrt::weak_ref<TermControlAutomationPeer> terminal, const Node& node) :
        _terminal{ std::move(terminal) },
        _id{ node.id },
        _role{ node.role },
        _type{ controlType(node) }
    {
    }

    bool SemanticNodeAutomationPeer::Fits(const Node& node) const
    {
        return _role == node.role && _type == controlType(node);
    }

    XamlProvider SemanticNodeAutomationPeer::Provider() const
    {
        return ProviderFromPeer(*this);
    }

    std::shared_ptr<const Node> SemanticNodeAutomationPeer::Current() const
    {
        if (const auto terminal = _terminal.get())
        {
            if (const auto& tree = terminal->SemanticTree().tree)
            {
                if (const auto it = tree->nodes.find(_id); it != tree->nodes.end())
                {
                    return it->second;
                }
            }
        }
        return nullptr;
    }

    // Whether the program can be asked to do this. The core checks again when it is.
    bool SemanticNodeAutomationPeer::Accepts(const std::string_view action) const
    {
        const auto terminal = _terminal.get();
        const auto node = Current();
        if (!terminal || !node || node->disabled)
        {
            return false;
        }
        const auto& state = terminal->SemanticTree();
        return (action == "set_value"sv || action == "set_selection"sv ? state.textActions : state.numericActions) &&
               std::ranges::find(node->actions, action) != node->actions.end();
    }

    void SemanticNodeAutomationPeer::Act(const std::string_view action, const uint16_t custom) const
    {
        const auto terminal = _terminal.get();
        const auto core = terminal ? terminal->Core() : nullptr;
        if (!core || !core->SemanticTreeAction(_id, action, custom))
        {
            throw winrt::hresult_error(UIA_E_NOTSUPPORTED);
        }
    }

    std::optional<std::string> SemanticNodeAutomationPeer::CustomAction(const uint16_t id) const
    {
        const auto terminal = _terminal.get();
        const auto node = Current();
        if (terminal && node && !node->disabled && terminal->SemanticTree().numericActions)
        {
            for (const auto& [action, label] : node->custom_actions)
            {
                if (action == id)
                {
                    return label;
                }
            }
        }
        return std::nullopt;
    }

    hstring SemanticNodeAutomationPeer::CustomActionId(const uint16_t id) const
    {
        return hstring{ fmt::format(FMT_COMPILE(L"osc508-{}-action-{}"), _id, id) };
    }

    void SemanticNodeAutomationPeer::SetNumber(const double value) const
    {
        const auto terminal = _terminal.get();
        const auto core = terminal ? terminal->Core() : nullptr;
        if (core && core->SemanticTreeSetValue(_id, value))
        {
            return;
        }
        // Most programs can only take a step.
        const auto node = Current();
        const auto now = node ? node->num.value_or(0) : 0;
        if (value != now)
        {
            Act(value > now ? "increment"sv : "decrement"sv);
        }
    }

    RoleWord SemanticNodeAutomationPeer::_roleWord() const
    {
        const auto terminal = _terminal.get();
        const auto node = Current();
        return node ? role_word(_role, !NameOf(*terminal->SemanticTree().tree, *node).value_or("").empty()) : RoleWord::eNONE;
    }

    bool SemanticNodeAutomationPeer::IsNumberReadOnly() const
    {
        return !Accepts("set_value"sv) && !Accepts("increment"sv);
    }

    // What the nodes that another one refers to say. Many nodes can refer to the same long texts, so there's a limit to what each of them copies.
    static constexpr size_t MaxRelatedText = 4096;
    static void appendWords(std::string& all, const std::string& text)
    {
        if (text.empty())
        {
            return;
        }
        if (!all.empty() && all.back() != ' ' && text.front() != ' ')
        {
            all += ' ';
        }
        // Cut between characters.
        auto end = std::min(text.size(), MaxRelatedText - std::min(all.size(), MaxRelatedText));
        while (end > 0 && end < text.size() && (static_cast<uint8_t>(text[end]) & 0xc0) == 0x80)
        {
            --end;
        }
        all.append(text, 0, end);
    }

    static std::string textOf(const Tree& tree, const std::vector<uint32_t>& ids)
    {
        std::string all;
        for (const auto id : ids)
        {
            if (const auto node = tree.get(id))
            {
                const auto inside = node->label ? nullptr : group_text(tree, *node);
                if (const auto& text = inside ? inside->value : node->label ? node->label : node->value)
                {
                    appendWords(all, *text);
                }
            }
            if (all.size() >= MaxRelatedText)
            {
                break;
            }
        }
        return all;
    }

    // The program's own words come before those of the nodes that describe this one, as in browsers.
    static std::string descriptionOf(const Tree& tree, const Node& node)
    {
        return node.description ? *node.description : textOf(tree, node.described_by);
    }

    // Whether it's a list item that doesn't say what it's called, so that what's in it has to.
    static bool isNamedByContents(const Tree& tree, const Node& node)
    {
        const auto isEmpty = [](const std::optional<std::string>& text) { return !text || text->empty(); };
        return node.role == "listitem" && isEmpty(node.label) && isEmpty(node.value) && textOf(tree, node.labelled_by).empty();
    }

    // The names of what's shown in a node, and for what has no name, of what's in that.
    static void appendContents(const Tree& tree, const Node& node, std::string& all)
    {
        for (const auto id : node.children)
        {
            const auto child = tree.get(id);
            if (all.size() >= MaxRelatedText)
            {
                return;
            }
            if (!child)
            {
                continue;
            }
            // An item in a list in this one goes the other way too, so that its words aren't put together twice.
            const auto name = isNamedByContents(tree, *child) ? std::nullopt : SemanticNodeAutomationPeer::NameOf(tree, *child);
            if (name && !name->empty())
            {
                appendWords(all, *name);
            }
            else
            {
                appendContents(tree, *child, all);
            }
        }
    }

    // The name, from the label, the nodes that label this one, or for things that are only text, the text.
    // UI Automation expects a list item to have a name. Without one of its own it's everything in the item, a
    // list in it included, as in Chromium and Firefox.
    static std::optional<std::string> ownNameOf(const Tree& tree, const Node& node)
    {
        if (isNamedByContents(tree, node))
        {
            std::string all;
            appendContents(tree, node, all);
            return all;
        }
        if (node.label)
        {
            return node.label;
        }
        if (auto names = textOf(tree, node.labelled_by); !names.empty())
        {
            return names;
        }
        if (node.liveness() != Live::eOFF || isAnyOf(node.role, { "text"sv, "option"sv, "listitem"sv, "paragraph"sv, "heading"sv, "cell"sv, "gridcell"sv }) ||
            (node.role == "code" && !SemanticNodeAutomationPeer::HasText(node)))
        {
            return node.value;
        }
        return std::nullopt;
    }

    // The root says whose interface this is, so that a program can't pass its own controls off as the terminal's.
    std::optional<std::string> SemanticNodeAutomationPeer::NameOf(const Tree& tree, const Node& node)
    {
        auto name = ownNameOf(tree, node);
        if (node.id != tree.root || tree.name.empty())
        {
            return name;
        }
        return !name || name->empty() || *name == tree.name ? tree.name : tree.name + ", " + *name;
    }

    // UI Automation has no property for something that's still loading or changing. Browsers say it in
    // AriaProperties, which XAML can't give, and screen readers don't say what's in there.
    static hstring statusOf(const Node& node)
    {
        return node.busy && isEnglish() ? hstring{ RS_(L"Busy_ItemStatus") } : hstring{};
    }

    void SemanticNodeAutomationPeer::RaiseNameChange(const std::string& before, const std::string& now)
    {
        RaisePropertyChangedEvent(AutomationElementIdentifiers::NameProperty(), box_value(to_hstring(before)), box_value(to_hstring(now)));
    }

    void SemanticNodeAutomationPeer::RaiseChanges(const Tree& before, const Tree& now)
    {
        const auto was = before.get(_id);
        const auto is = now.get(_id);
        if (!was || !is)
        {
            return;
        }
        const auto changed = [&](const AutomationProperty& property, const auto& a, const auto& b) {
            if (a != b)
            {
                RaisePropertyChangedEvent(property, box_value(a), box_value(b));
            }
        };
        // The description can be another node's text, so it can change when this node doesn't. It isn't the full
        // description as well, because JAWS reads the whole field again whenever that changes.
        changed(AutomationElementIdentifiers::HelpTextProperty(), to_hstring(descriptionOf(before, *was)), to_hstring(descriptionOf(now, *is)));
        if (was == is)
        {
            return;
        }
        changed(AutomationElementIdentifiers::ItemStatusProperty(), statusOf(*was), statusOf(*is));
        changed(AutomationElementIdentifiers::IsEnabledProperty(), !was->disabled, !is->disabled);
        changed(AutomationElementIdentifiers::IsDataValidForFormProperty(), !was->invalid, !is->invalid);
        // NVDA doesn't listen for that. It reads all of the states again when it's told about this one.
        if (was->invalid != is->invalid && was->disabled == is->disabled)
        {
            RaisePropertyChangedEvent(AutomationElementIdentifiers::IsEnabledProperty(), box_value(!is->disabled), box_value(!is->disabled));
        }
        // Not for the number of a spin button, splitter or scroll bar, because Narrator would say it twice, for this and for RangeValue.
        if (was->value && is->value)
        {
            changed(ValuePatternIdentifiers::ValueProperty(), to_hstring(*was->value), to_hstring(*is->value));
        }
        if (HasText(*was) && HasText(*is))
        {
            const auto edited = was->value != is->value;
            if (edited)
            {
                RaiseAutomationEvent(AutomationEvents::TextPatternOnTextChanged);
            }
            if (edited || was->sel->anchor != is->sel->anchor || was->sel->focus != is->sel->focus)
            {
                RaiseAutomationEvent(AutomationEvents::TextPatternOnTextSelectionChanged);
            }
        }
        if (was->num && is->num)
        {
            changed(RangeValuePatternIdentifiers::ValueProperty(), *was->num, *is->num);
        }
        if (isToggle(*was) && isToggle(*is))
        {
            changed(TogglePatternIdentifiers::ToggleStateProperty(), toggleState(*was), toggleState(*is));
        }
        if (was->expanded && is->expanded)
        {
            changed(ExpandCollapsePatternIdentifiers::ExpandCollapseStateProperty(), expandState(*was), expandState(*is));
        }
        const auto wasSelected = selection(*was).value_or(false);
        const auto isSelected = selection(*is).value_or(false);
        // A radio button that's no longer checked waits for RaiseUnchecked.
        if (wasSelected != isSelected && (isSelected || _role != "radio"))
        {
            changed(SelectionItemPatternIdentifiers::IsSelectedProperty(), wasSelected, isSelected);
            if (isSelected)
            {
                RaiseAutomationEvent(AutomationEvents::SelectionItemPatternOnElementSelected);
            }
        }
    }

    // Call this once the focus has moved. Narrator says "non-selected" if it still has the focus.
    void SemanticNodeAutomationPeer::RaiseUnchecked(const Tree& before, const Tree& now)
    {
        const auto was = before.get(_id);
        const auto is = now.get(_id);
        if (_role == "radio" && was && is && selection(*was).value_or(false) && !selection(*is).value_or(false))
        {
            RaisePropertyChangedEvent(SelectionItemPatternIdentifiers::IsSelectedProperty(), box_value(true), box_value(false));
            RaiseAutomationEvent(AutomationEvents::SelectionItemPatternOnElementRemovedFromSelection);
        }
    }

#pragma region AutomationPeer
    Collections::IVector<AutomationPeer> SemanticNodeAutomationPeer::GetChildrenCore() const
    {
        auto children = winrt::single_threaded_vector<AutomationPeer>();
        const auto terminal = _terminal.get();
        const auto node = Current();
        if (terminal && node)
        {
            for (const auto id : node->children)
            {
                if (const auto child = terminal->SemanticNode(id))
                {
                    children.Append(*child);
                }
            }
            decltype(_actions) actions;
            for (const auto& [id, label] : node->custom_actions)
            {
                // Two with the same id would be a mistake, and only the first one counts.
                if (actions.contains(id) || !CustomAction(id))
                {
                    continue;
                }
                const auto it = _actions.find(id);
                auto action = it == _actions.end() ? winrt::make_self<SemanticActionAutomationPeer>(const_cast<SemanticNodeAutomationPeer*>(this)->get_weak(), id) : it->second;
                children.Append(*action);
                actions.emplace(id, std::move(action));
            }
            _actions = std::move(actions);
        }
        return children;
    }

    AutomationControlType SemanticNodeAutomationPeer::GetAutomationControlTypeCore() const
    {
        return _type;
    }

    IInspectable SemanticNodeAutomationPeer::GetPatternCore(const PatternInterface pattern) const
    {
        const auto node = Current();
        if (!node)
        {
            return nullptr;
        }
        auto offered = false;
        switch (pattern)
        {
        case PatternInterface::Invoke:
            // A radio button is selected instead.
            offered = Accepts("click"sv) && !isToggle(*node) && !(_role == "radio" && selection(*node));
            break;
        case PatternInterface::Toggle:
            offered = isToggle(*node);
            break;
        case PatternInterface::SelectionItem:
            // Without this field nobody knows, and a screen reader would say "not selected".
            offered = selection(*node).has_value();
            break;
        case PatternInterface::Selection:
            offered = isAnyOf(_role, { "listbox"sv, "tablist"sv, "tree"sv, "grid"sv, "radiogroup"sv });
            break;
        case PatternInterface::ExpandCollapse:
            offered = node->expanded.has_value();
            break;
        case PatternInterface::ScrollItem:
            offered = Accepts("scroll_into_view"sv);
            break;
        case PatternInterface::Value:
            // JAWS doesn't say the number of a spin button, splitter or scroll bar that only has RangeValue. Chromium gives it both too.
            // A value that's already the name would be said twice.
            offered = node->is_text_field() || is_number_in_field(*node) || (!HasText(*node) && node->value && (node->label || !node->labelled_by.empty() || is_group_with_value(*node)));
            break;
        // Screen readers get the headers of a cell from these.
        case PatternInterface::Grid:
            offered = Table::is_table(_role);
            break;
        case PatternInterface::Table:
        {
            // Only tables with headers have this one.
            const auto table = Table::is_table(_role) ? _table().second : Table{};
            offered = !table.column_headers().empty() || !table.row_headers().empty();
            break;
        }
        case PatternInterface::GridItem:
        case PatternInterface::TableItem:
            offered = Table::is_cell(_role) && _table().second.find(_id);
            break;
        case PatternInterface::Text:
        {
            if (!HasText(*node))
            {
                return nullptr;
            }
            winrt::com_ptr<SemanticNodeAutomationPeer> self;
            self.copy_from(const_cast<SemanticNodeAutomationPeer*>(this));
            return winrt::make<SemanticTextProvider>(std::move(self));
        }
        case PatternInterface::Scroll:
        {
            if (!Accepts("scroll_up"sv) && !Accepts("scroll_down"sv))
            {
                return nullptr;
            }
            winrt::com_ptr<SemanticNodeAutomationPeer> self;
            self.copy_from(const_cast<SemanticNodeAutomationPeer*>(this));
            return winrt::make<SemanticScrollProvider>(std::move(self));
        }
        case PatternInterface::Window:
        {
            if (!Accepts("dismiss"sv))
            {
                return nullptr;
            }
            winrt::com_ptr<SemanticNodeAutomationPeer> self;
            self.copy_from(const_cast<SemanticNodeAutomationPeer*>(this));
            return winrt::make<SemanticWindowProvider>(std::move(self));
        }
        case PatternInterface::RangeValue:
        {
            if (!node->num)
            {
                return nullptr;
            }
            winrt::com_ptr<SemanticNodeAutomationPeer> self;
            self.copy_from(const_cast<SemanticNodeAutomationPeer*>(this));
            return winrt::make<SemanticRangeProvider>(std::move(self));
        }
        default:
            break;
        }
        return offered ? IInspectable{ *this } : nullptr;
    }

    AutomationHeadingLevel SemanticNodeAutomationPeer::GetHeadingLevelCore() const
    {
        const auto node = Current();
        if (!node || _role != "heading")
        {
            return AutomationHeadingLevel::None;
        }
        // Level1 to Level9 are 1 to 9.
        return static_cast<AutomationHeadingLevel>(std::clamp(clamped(node->level), 1, 9));
    }

    AutomationLiveSetting SemanticNodeAutomationPeer::GetLiveSettingCore() const
    {
        const auto node = Current();
        const auto live = !node ? Live::eOFF : is_log_by_default(*node) ? Live::ePOLITE : node->liveness();
        return live == Live::eASSERTIVE ? AutomationLiveSetting::Assertive :
               live == Live::ePOLITE    ? AutomationLiveSetting::Polite :
                                          AutomationLiveSetting::Off;
    }

    Rect SemanticNodeAutomationPeer::GetBoundingRectangleCore() const
    {
        const auto terminal = _terminal.get();
        return terminal ? terminal->SemanticBounds(_id) : Rect{};
    }

    Point SemanticNodeAutomationPeer::GetClickablePointCore() const
    {
        const auto rect = GetBoundingRectangleCore();
        return { rect.X + rect.Width / 2, rect.Y + rect.Height / 2 };
    }

    IInspectable SemanticNodeAutomationPeer::GetFocusedElementCore() const
    {
        if (const auto terminal = _terminal.get())
        {
            if (const auto focused = terminal->SemanticNode(terminal->SemanticFocus()))
            {
                return *focused;
            }
        }
        return *this;
    }

    // Lets tests and other tools find the program's nodes.
    hstring SemanticNodeAutomationPeer::GetAutomationIdCore() const
    {
        return hstring{ fmt::format(FMT_COMPILE(L"osc508-{}"), _id) };
    }

    hstring SemanticNodeAutomationPeer::GetClassNameCore() const
    {
        return L"SemanticNode";
    }

    hstring SemanticNodeAutomationPeer::GetNameCore() const
    {
        const auto terminal = _terminal.get();
        const auto node = Current();
        if (!terminal || !node)
        {
            return {};
        }
        return to_hstring(NameOf(*terminal->SemanticTree().tree, *node).value_or(""));
    }

    hstring SemanticNodeAutomationPeer::GetHelpTextCore() const
    {
        const auto terminal = _terminal.get();
        const auto node = Current();
        if (!terminal || !node)
        {
            return {};
        }
        if (const auto text = descriptionOf(*terminal->SemanticTree().tree, *node); !text.empty() || node->description)
        {
            return to_hstring(text);
        }
        return node->value.value_or("").empty() ? to_hstring(node->placeholder.value_or("")) : hstring{};
    }

    hstring SemanticNodeAutomationPeer::GetItemStatusCore() const
    {
        const auto node = Current();
        return node ? statusOf(*node) : hstring{};
    }

    int32_t SemanticNodeAutomationPeer::Culture() const
    {
        const auto terminal = _terminal.get();
        if (!terminal || !terminal->SemanticTree().tree)
        {
            return 0;
        }
        const auto language = to_hstring(language_of(*terminal->SemanticTree().tree, terminal->SemanticParents(), _id));
        // A language without a country gets the usual one. Without a name it would be no language in particular.
        const auto culture = language.empty() ? 0 : LocaleNameToLCID(language.c_str(), 0);
        return culture == LOCALE_CUSTOM_UNSPECIFIED ? 0 : static_cast<int32_t>(culture);
    }

    // XAML's own version of this fails for a peer without an element, and a client that asks would get that error.
    // 0 is what UI Automation has for no culture.
    int32_t SemanticNodeAutomationPeer::GetCultureCore() const
    {
        return Culture();
    }

    // Such as the list of a search field. Only for fields: Narrator says "suggestions available" for anything that has
    // these, so also for a splitter with the pane that it resizes. Nothing is raised when these change, because
    // Narrator and NVDA take that for new suggestions, which the program already says something about.
    Collections::IVectorView<AutomationPeer> SemanticNodeAutomationPeer::GetControlledPeersCore() const
    {
        const auto terminal = _terminal.get();
        const auto node = Current();
        if (!terminal || !node || node->controls.empty() || !(node->is_text_field() || node->role == "combobox"))
        {
            return nullptr;
        }
        std::vector<AutomationPeer> peers;
        for (const auto id : node->controls)
        {
            if (const auto peer = terminal->SemanticNode(id))
            {
                peers.emplace_back(*peer);
            }
        }
        return peers.empty() ? nullptr : winrt::single_threaded_vector(std::move(peers)).GetView();
    }

    // UI Automation has no property for a field that takes several lines. Browsers say it in AriaProperties,
    // which XAML can't give, and a document would be edited differently. It has no control type for a switch
    // either, so that's a button that can be toggled, with the words that Windows uses for its own switches.
    // Nor does it for the roles in Roles.hpp, or a property for what a button opens. Everything else keeps
    // XAML's words. So do other languages, which would lose their own words, such as the one for a button, to
    // English ones.
    hstring SemanticNodeAutomationPeer::GetLocalizedControlTypeCore() const
    {
        const auto node = Current();
        if (node && node->multiline && _type == AutomationControlType::Edit && isEnglish())
        {
            return RS_(L"MultilineTextField_ControlType");
        }
        if (node && node->role == "switch" && isEnglish())
        {
            return RS_(L"Switch_ControlType");
        }
        if (node && node->role == "button" && node->has_popup && isEnglish())
        {
            switch (*node->has_popup)
            {
            case HasPopup::eMENU:
                return RS_(L"MenuButton_ControlType");
            case HasPopup::eLISTBOX:
                return RS_(L"ListButton_ControlType");
            case HasPopup::eTREE:
                return RS_(L"TreeButton_ControlType");
            case HasPopup::eGRID:
                return RS_(L"GridButton_ControlType");
            case HasPopup::eDIALOG:
                return RS_(L"DialogButton_ControlType");
            }
        }
        if (isEnglish())
        {
            switch (_roleWord())
            {
            case RoleWord::eREGION:
                return RS_(L"Region_ControlType");
            case RoleWord::eALERT:
                return RS_(L"Alert_ControlType");
            case RoleWord::eLOG:
                return RS_(L"Log_ControlType");
            case RoleWord::eTIMER:
                return RS_(L"Timer_ControlType");
            case RoleWord::eNOTE:
                return RS_(L"Note_ControlType");
            case RoleWord::eFIGURE:
                return RS_(L"Figure_ControlType");
            case RoleWord::eCODE:
                return RS_(L"Code_ControlType");
            default:
                break;
            }
        }
        return AutomationPeerT::GetLocalizedControlTypeCore();
    }

    // A region is a place that screen readers can jump to.
    AutomationLandmarkType SemanticNodeAutomationPeer::GetLandmarkTypeCore() const
    {
        return _roleWord() == RoleWord::eREGION ? AutomationLandmarkType::Custom : AutomationLandmarkType::None;
    }

    // A custom landmark needs a word for what it is, and no other language has one of its own to lose.
    hstring SemanticNodeAutomationPeer::GetLocalizedLandmarkTypeCore() const
    {
        return _roleWord() == RoleWord::eREGION ? RS_(L"Region_ControlType") : hstring{};
    }

    int32_t SemanticNodeAutomationPeer::GetPositionInSetCore() const
    {
        const auto node = Current();
        return node ? clamped(node->pos) : -1;
    }

    int32_t SemanticNodeAutomationPeer::GetSizeOfSetCore() const
    {
        const auto node = Current();
        return node ? clamped(node->size) : -1;
    }

    int32_t SemanticNodeAutomationPeer::GetLevelCore() const
    {
        const auto node = Current();
        return node ? clamped(node->level) : -1;
    }

    // Which way it goes. What the program doesn't say is the usual way for the role, because UI Automation has tab
    // controls and scroll bars always say theirs, and browsers do so for the others.
    AutomationOrientation SemanticNodeAutomationPeer::GetOrientationCore() const
    {
        const auto node = Current();
        if (!node)
        {
            return AutomationOrientation::None;
        }
        if (node->orientation)
        {
            return *node->orientation == Orientation::eVERTICAL ? AutomationOrientation::Vertical : AutomationOrientation::Horizontal;
        }
        if (isAnyOf(node->role, { "slider"sv, "tablist"sv, "toolbar"sv, "menubar"sv, "separator"sv }))
        {
            return AutomationOrientation::Horizontal;
        }
        return isAnyOf(node->role, { "scrollbar"sv, "listbox"sv, "menu"sv, "tree"sv }) ? AutomationOrientation::Vertical : AutomationOrientation::None;
    }

    bool SemanticNodeAutomationPeer::HasKeyboardFocusCore() const
    {
        const auto terminal = _terminal.get();
        return terminal && terminal->SemanticFocus() == _id;
    }

    bool SemanticNodeAutomationPeer::IsContentElementCore() const
    {
        return IsControlElementCore();
    }

    bool SemanticNodeAutomationPeer::IsControlElementCore() const
    {
        if (_isInItemName())
        {
            return false;
        }
        // A generic node only holds others together, unless it has something to say. So does a row.
        const auto terminal = _terminal.get();
        const auto node = Current();
        return (_type != AutomationControlType::Group && _role != "row") || !GetNameCore().empty() ||
               (node && (is_group_with_value(*node) || group_text(*terminal->SemanticTree().tree, *node)));
    }

    // Whether it's text that is already in the name of the list item it's in. Browsers leave that out too, or
    // a screen reader would read it twice: as the item, and as the next thing after it.
    bool SemanticNodeAutomationPeer::_isInItemName() const
    {
        const auto terminal = _terminal.get();
        const auto node = Current();
        if (!terminal || !node || !node->children.empty() || !isAnyOf(_role, { "text"sv, "paragraph"sv }))
        {
            return false;
        }
        const auto& tree = *terminal->SemanticTree().tree;
        // What only holds others together doesn't count, nor does a note without a name, or another group that
        // got a text element of its own. Those words are in the item's name too. Anything else around the text,
        // such as a button without a name, still needs it.
        const auto holdsOnly = [&](const SemanticNodeAutomationPeer& peer) {
            const auto group = peer.Current();
            return !peer.IsControlElementCore() || (group && group_text(tree, *group) && peer.GetNameCore().empty());
        };
        auto around = terminal->SemanticParent(_id);
        while (around && holdsOnly(*around))
        {
            around = terminal->SemanticParent(around->_id);
        }
        const auto item = around ? around->Current() : nullptr;
        // A name that got too long may have been cut before this text, at most three bytes short of the limit.
        return item && isNamedByContents(tree, *item) && NameOf(tree, *item).value_or("").size() + 3 < MaxRelatedText;
    }

    bool SemanticNodeAutomationPeer::IsDataValidForFormCore() const
    {
        const auto node = Current();
        return !node || !node->invalid;
    }

    bool SemanticNodeAutomationPeer::IsDialogCore() const
    {
        return _role == "dialog" || _role == "alertdialog";
    }

    bool SemanticNodeAutomationPeer::IsEnabledCore() const
    {
        const auto node = Current();
        return node && !node->disabled;
    }

    bool SemanticNodeAutomationPeer::IsKeyboardFocusableCore() const
    {
        const auto node = Current();
        return node && !node->disabled &&
               (HasKeyboardFocusCore() || !node->actions.empty() || node->is_text_field() || node->selected);
    }

    bool SemanticNodeAutomationPeer::IsOffscreenCore() const
    {
        const auto rect = GetBoundingRectangleCore();
        return rect.Width <= 0 || rect.Height <= 0;
    }

    bool SemanticNodeAutomationPeer::IsPasswordCore() const
    {
        const auto node = Current();
        return node && node->is_protected;
    }

    bool SemanticNodeAutomationPeer::IsRequiredForFormCore() const
    {
        const auto node = Current();
        return node && node->required;
    }

    // UI Automation only calls this when a client asks for the focus. Reading something doesn't.
    void SemanticNodeAutomationPeer::SetFocusCore() const
    {
        if (!HasKeyboardFocusCore())
        {
            Act("focus"sv);
        }
    }

    void SemanticNodeAutomationPeer::ShowContextMenuCore() const
    {
        Act("show_context_menu"sv);
    }
#pragma endregion

#pragma region Text
    // Without a caret there's nothing to follow, and reading the value is all that's left.
    bool SemanticNodeAutomationPeer::HasText(const Node& node) noexcept
    {
        return node.sel && (node.is_text_field() || (node.value && isAnyOf(node.role, { "document"sv, "code"sv, "log"sv })));
    }

    FieldText SemanticNodeAutomationPeer::Text() const
    {
        FieldText field;
        if (const auto node = Current(); node && node->value)
        {
            field.text = std::wstring{ to_hstring(*node->value) };
        }
        for (GraphemeState state; !field.text.empty();)
        {
            const auto more = CodepointWidthDetector::Singleton().GraphemeNext(state, field.text);
            if (state.len > 0)
            {
                field.characters.emplace_back(state.beg - field.text.data());
            }
            if (!more)
            {
                break;
            }
        }
        return field;
    }

    std::optional<TextRange> SemanticNodeAutomationPeer::SelectedText() const
    {
        const auto node = Current();
        if (!node || !node->sel)
        {
            return std::nullopt;
        }
        const auto text = to_hstring(node->value.value_or(""));
        const auto [first, last] = std::minmax(node->sel->anchor, node->sel->focus);
        return TextRange{ utf16_offset(text, first), utf16_offset(text, last) };
    }

    void SemanticNodeAutomationPeer::SelectText(TextRange range) const
    {
        const auto terminal = _terminal.get();
        const auto core = terminal ? terminal->Core() : nullptr;
        const auto field = Text();
        range.clamp(field);
        if (!core || !core->SemanticTreeSetSelection(_id, code_point_offset(field.text, range.start), code_point_offset(field.text, range.end)))
        {
            throw winrt::hresult_error(UIA_E_NOTSUPPORTED);
        }
    }
#pragma endregion

#pragma region Patterns
    void SemanticNodeAutomationPeer::Invoke() const
    {
        Act("click"sv);
    }

    void SemanticNodeAutomationPeer::Toggle() const
    {
        Act("click"sv);
    }

    Windows::UI::Xaml::Automation::ToggleState SemanticNodeAutomationPeer::ToggleState() const
    {
        const auto node = Current();
        return node ? toggleState(*node) : Windows::UI::Xaml::Automation::ToggleState::Off;
    }

    // In a list, moving the program's focus to an item is what selects it. A click would choose it.
    // A click is what checks a radio button, and the focus can be on one that isn't checked.
    void SemanticNodeAutomationPeer::Select() const
    {
        Act(_role == "radio" ? "click"sv : "focus"sv);
    }

    void SemanticNodeAutomationPeer::AddToSelection() const
    {
        if (!IsSelected())
        {
            throw winrt::hresult_error(UIA_E_NOTSUPPORTED);
        }
    }

    void SemanticNodeAutomationPeer::RemoveFromSelection() const
    {
        if (IsSelected())
        {
            throw winrt::hresult_error(UIA_E_NOTSUPPORTED);
        }
    }

    bool SemanticNodeAutomationPeer::IsSelected() const
    {
        const auto node = Current();
        return node && selection(*node).value_or(false);
    }

    XamlProvider SemanticNodeAutomationPeer::SelectionContainer() const
    {
        if (const auto terminal = _terminal.get())
        {
            for (auto parent = terminal->SemanticParent(_id); parent; parent = terminal->SemanticParent(parent->_id))
            {
                // Radio buttons only belong to a radio group, and nothing else does.
                if ((_role == "radio") == (parent->_role == "radiogroup") && parent->GetPatternCore(PatternInterface::Selection))
                {
                    return parent->Provider();
                }
            }
        }
        return nullptr;
    }

    com_array<XamlProvider> SemanticNodeAutomationPeer::GetSelection() const
    {
        std::vector<XamlProvider> selected;
        const auto terminal = _terminal.get();
        const auto node = Current();
        if (terminal && node)
        {
            const auto& tree = *terminal->SemanticTree().tree;
            std::vector<uint32_t> todo{ node->children.rbegin(), node->children.rend() };
            while (!todo.empty())
            {
                const auto id = todo.back();
                todo.pop_back();
                const auto child = terminal->SemanticNode(id);
                if (!child)
                {
                    continue;
                }
                if ((child->_role == "radio") == (_role == "radiogroup") && child->IsSelected())
                {
                    selected.emplace_back(child->Provider());
                }
                const auto& children = tree.get(id)->children;
                todo.insert(todo.end(), children.rbegin(), children.rend());
            }
        }
        return com_array<XamlProvider>{ selected };
    }

    bool SemanticNodeAutomationPeer::CanSelectMultiple() const
    {
        const auto node = Current();
        return node && node->multiselectable;
    }

    bool SemanticNodeAutomationPeer::IsSelectionRequired() const
    {
        return false;
    }

    void SemanticNodeAutomationPeer::Expand() const
    {
        Act("expand"sv);
    }

    void SemanticNodeAutomationPeer::Collapse() const
    {
        Act("collapse"sv);
    }

    Windows::UI::Xaml::Automation::ExpandCollapseState SemanticNodeAutomationPeer::ExpandCollapseState() const
    {
        const auto node = Current();
        return node ? expandState(*node) : Windows::UI::Xaml::Automation::ExpandCollapseState::LeafNode;
    }

    void SemanticNodeAutomationPeer::ScrollIntoView() const
    {
        Act("scroll_into_view"sv);
    }

    // Whether the user can type in it, even if a client can't set the value.
    bool SemanticNodeAutomationPeer::IsReadOnly() const
    {
        const auto node = Current();
        if (node && is_number_in_field(*node))
        {
            return IsNumberReadOnly();
        }
        return !node || node->readonly || !node->is_text_field();
    }

    hstring SemanticNodeAutomationPeer::Value() const
    {
        const auto node = Current();
        return node ? to_hstring(value_text(*node).value_or("")) : hstring{};
    }

    void SemanticNodeAutomationPeer::SetValue(const hstring& value) const
    {
        if (const auto node = Current(); node && is_number_in_field(*node))
        {
            const auto number = parse_number(to_string(value));
            if (!number)
            {
                throw winrt::hresult_invalid_argument();
            }
            return SetNumber(*number);
        }
        const auto terminal = _terminal.get();
        const auto core = terminal ? terminal->Core() : nullptr;
        if (!core || !core->SemanticTreeSetValue(_id, to_string(value)))
        {
            throw winrt::hresult_error(UIA_E_NOTSUPPORTED);
        }
    }

    std::pair<uint32_t, Table> SemanticNodeAutomationPeer::_table() const
    {
        const auto terminal = _terminal.get();
        if (!terminal || !terminal->SemanticTree().tree)
        {
            return {};
        }
        const auto& tree = *terminal->SemanticTree().tree;
        const auto id = Table::is_table(_role) ? _id : Table::around(tree, _id, [&](const uint32_t child) {
            const auto parent = terminal->SemanticParent(child);
            return parent ? parent->_id : 0u;
        });
        return { id, Table{ tree, id } };
    }

    com_array<XamlProvider> SemanticNodeAutomationPeer::_providers(const std::vector<uint32_t>& ids) const
    {
        std::vector<XamlProvider> providers;
        if (const auto terminal = _terminal.get())
        {
            for (const auto id : ids)
            {
                if (const auto node = terminal->SemanticNode(id))
                {
                    providers.emplace_back(node->Provider());
                }
            }
        }
        return com_array<XamlProvider>{ providers };
    }

    static int32_t index(const uint32_t value)
    {
        return static_cast<int32_t>(std::min<uint32_t>(value, INT32_MAX));
    }

    int32_t SemanticNodeAutomationPeer::RowCount() const
    {
        return index(_table().second.rows);
    }

    int32_t SemanticNodeAutomationPeer::ColumnCount() const
    {
        return index(_table().second.cols);
    }

    // Null for a cell that the program hasn't sent, as in a long table that has scrolled.
    XamlProvider SemanticNodeAutomationPeer::GetItem(const int32_t row, const int32_t column) const
    {
        const auto terminal = _terminal.get();
        const auto table = _table().second;
        if (row < 0 || column < 0 || row >= index(table.rows) || column >= index(table.cols))
        {
            throw winrt::hresult_invalid_argument();
        }
        const auto cell = table.at(static_cast<uint32_t>(row), static_cast<uint32_t>(column));
        const auto node = terminal && cell ? terminal->SemanticNode(cell->id) : nullptr;
        return node ? node->Provider() : nullptr;
    }

    Windows::UI::Xaml::Automation::RowOrColumnMajor SemanticNodeAutomationPeer::RowOrColumnMajor() const
    {
        return Windows::UI::Xaml::Automation::RowOrColumnMajor::RowMajor;
    }

    com_array<XamlProvider> SemanticNodeAutomationPeer::GetColumnHeaders() const
    {
        return _providers(_table().second.column_headers());
    }

    com_array<XamlProvider> SemanticNodeAutomationPeer::GetRowHeaders() const
    {
        return _providers(_table().second.row_headers());
    }

    int32_t SemanticNodeAutomationPeer::Row() const
    {
        const auto table = _table().second;
        const auto cell = table.find(_id);
        return cell ? index(cell->row) : 0;
    }

    int32_t SemanticNodeAutomationPeer::Column() const
    {
        const auto table = _table().second;
        const auto cell = table.find(_id);
        return cell ? index(cell->col) : 0;
    }

    // The protocol has no cells that span several.
    int32_t SemanticNodeAutomationPeer::RowSpan() const
    {
        return 1;
    }

    int32_t SemanticNodeAutomationPeer::ColumnSpan() const
    {
        return 1;
    }

    XamlProvider SemanticNodeAutomationPeer::ContainingGrid() const
    {
        const auto terminal = _terminal.get();
        const auto grid = terminal ? terminal->SemanticNode(_table().first) : nullptr;
        return grid ? grid->Provider() : nullptr;
    }

    com_array<XamlProvider> SemanticNodeAutomationPeer::GetColumnHeaderItems() const
    {
        return _providers(_table().second.column_headers(_id));
    }

    com_array<XamlProvider> SemanticNodeAutomationPeer::GetRowHeaderItems() const
    {
        return _providers(_table().second.row_headers(_id));
    }
#pragma endregion

#pragma region SemanticActionAutomationPeer
    SemanticActionAutomationPeer::SemanticActionAutomationPeer(winrt::weak_ref<SemanticNodeAutomationPeer> node, const uint16_t id) :
        _node{ std::move(node) },
        _id{ id }
    {
    }

    AutomationControlType SemanticActionAutomationPeer::GetAutomationControlTypeCore() const
    {
        return AutomationControlType::Button;
    }

    IInspectable SemanticActionAutomationPeer::GetPatternCore(const PatternInterface pattern) const
    {
        return pattern == PatternInterface::Invoke ? IInspectable{ *this } : nullptr;
    }

    // It's nowhere on the screen itself.
    Rect SemanticActionAutomationPeer::GetBoundingRectangleCore() const
    {
        const auto node = _node.get();
        return node ? node->GetBoundingRectangleCore() : Rect{};
    }

    Point SemanticActionAutomationPeer::GetClickablePointCore() const
    {
        const auto node = _node.get();
        return node ? node->GetClickablePointCore() : Point{};
    }

    hstring SemanticActionAutomationPeer::GetAutomationIdCore() const
    {
        const auto node = _node.get();
        return node ? node->CustomActionId(_id) : hstring{};
    }

    hstring SemanticActionAutomationPeer::GetClassNameCore() const
    {
        return L"SemanticNode";
    }

    hstring SemanticActionAutomationPeer::GetNameCore() const
    {
        const auto node = _node.get();
        return node ? to_hstring(node->CustomAction(_id).value_or("")) : hstring{};
    }

    int32_t SemanticActionAutomationPeer::GetCultureCore() const
    {
        const auto node = _node.get();
        return node ? node->Culture() : 0;
    }

    bool SemanticActionAutomationPeer::IsContentElementCore() const
    {
        return true;
    }

    bool SemanticActionAutomationPeer::IsControlElementCore() const
    {
        return true;
    }

    bool SemanticActionAutomationPeer::IsEnabledCore() const
    {
        const auto node = _node.get();
        return node && node->CustomAction(_id);
    }

    // The program doesn't know that there's a button.
    bool SemanticActionAutomationPeer::IsKeyboardFocusableCore() const
    {
        return false;
    }

    bool SemanticActionAutomationPeer::IsOffscreenCore() const
    {
        const auto node = _node.get();
        return !node || node->IsOffscreenCore();
    }

    void SemanticActionAutomationPeer::Invoke() const
    {
        const auto node = _node.get();
        if (!node)
        {
            throw winrt::hresult_error(UIA_E_ELEMENTNOTAVAILABLE);
        }
        node->Act("custom"sv, _id);
    }
#pragma endregion
}

// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

// A node of the tree a program sent with OSC 508 (https://osc508.github.io/spec/), as UI Automation
// sees it. It has no XAML element behind it. The TermControlAutomationPeer owns these and the tree,
// and a node keeps its peer for as long as it stays in the tree with the same role.

#pragma once

#include "TermControlAutomationPeer.h"
#include "../../terminal/osc508/GroupText.hpp"
#include "../../terminal/osc508/Numbers.hpp"
#include "../../terminal/osc508/Roles.hpp"
#include "../../terminal/osc508/Table.hpp"
#include "../../terminal/osc508/TextUnits.hpp"

namespace winrt::Microsoft::Terminal::Control::implementation
{
    struct SemanticActionAutomationPeer;

    struct SemanticNodeAutomationPeer :
        public winrt::Windows::UI::Xaml::Automation::Peers::AutomationPeerT<SemanticNodeAutomationPeer,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::IInvokeProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::IToggleProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::ISelectionItemProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::ISelectionProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::IExpandCollapseProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::IScrollItemProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::IValueProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::IGridProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::ITableProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::IGridItemProvider,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::ITableItemProvider>
    {
        using Tree = ::Microsoft::Console::Osc508::Tree;
        using Node = ::Microsoft::Console::Osc508::Node;

        SemanticNodeAutomationPeer(winrt::weak_ref<TermControlAutomationPeer> terminal, const Node& node);

        // Whether the peer still does for the node. What an element is can't change, so if not it needs a new one.
        bool Fits(const Node& node) const;
        bool IsMenuItem() const noexcept { return _type == Windows::UI::Xaml::Automation::Peers::AutomationControlType::MenuItem; }
        Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple Provider() const;
        // Tells listeners what's different from the last refresh, except for the name.
        void RaiseChanges(const Tree& before, const Tree& now);
        void RaiseUnchecked(const Tree& before, const Tree& now);
        void RaiseNameChange(const std::string& before, const std::string& now);

        static std::optional<std::string> NameOf(const Tree& tree, const Node& node);

#pragma region AutomationPeer
        Windows::Foundation::Collections::IVector<Windows::UI::Xaml::Automation::Peers::AutomationPeer> GetChildrenCore() const;
        Windows::UI::Xaml::Automation::Peers::AutomationControlType GetAutomationControlTypeCore() const;
        Windows::Foundation::IInspectable GetPatternCore(Windows::UI::Xaml::Automation::Peers::PatternInterface pattern) const;
        Windows::UI::Xaml::Automation::Peers::AutomationHeadingLevel GetHeadingLevelCore() const;
        Windows::UI::Xaml::Automation::Peers::AutomationLiveSetting GetLiveSettingCore() const;
        Windows::Foundation::Rect GetBoundingRectangleCore() const;
        Windows::Foundation::Point GetClickablePointCore() const;
        Windows::Foundation::IInspectable GetFocusedElementCore() const;
        hstring GetAutomationIdCore() const;
        hstring GetClassNameCore() const;
        hstring GetNameCore() const;
        hstring GetHelpTextCore() const;
        hstring GetItemStatusCore() const;
        int32_t GetCultureCore() const;
        Windows::Foundation::Collections::IVectorView<Windows::UI::Xaml::Automation::Peers::AutomationPeer> GetControlledPeersCore() const;
        hstring GetLocalizedControlTypeCore() const;
        Windows::UI::Xaml::Automation::Peers::AutomationLandmarkType GetLandmarkTypeCore() const;
        hstring GetLocalizedLandmarkTypeCore() const;
        int32_t GetPositionInSetCore() const;
        int32_t GetSizeOfSetCore() const;
        int32_t GetLevelCore() const;
        Windows::UI::Xaml::Automation::Peers::AutomationOrientation GetOrientationCore() const;
        bool HasKeyboardFocusCore() const;
        bool IsContentElementCore() const;
        bool IsControlElementCore() const;
        bool IsDataValidForFormCore() const;
        bool IsDialogCore() const;
        bool IsEnabledCore() const;
        bool IsKeyboardFocusableCore() const;
        bool IsOffscreenCore() const;
        bool IsPasswordCore() const;
        bool IsRequiredForFormCore() const;
        void SetFocusCore() const;
        void ShowContextMenuCore() const;
#pragma endregion

#pragma region Patterns
        void Invoke() const;
        void Toggle() const;
        Windows::UI::Xaml::Automation::ToggleState ToggleState() const;
        void Select() const;
        void AddToSelection() const;
        void RemoveFromSelection() const;
        bool IsSelected() const;
        Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple SelectionContainer() const;
        com_array<Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple> GetSelection() const;
        bool CanSelectMultiple() const;
        bool IsSelectionRequired() const;
        void Expand() const;
        void Collapse() const;
        Windows::UI::Xaml::Automation::ExpandCollapseState ExpandCollapseState() const;
        void ScrollIntoView() const;
        bool IsReadOnly() const;
        hstring Value() const;
        void SetValue(const hstring& value) const;
        int32_t RowCount() const;
        int32_t ColumnCount() const;
        Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple GetItem(int32_t row, int32_t column) const;
        Windows::UI::Xaml::Automation::RowOrColumnMajor RowOrColumnMajor() const;
        com_array<Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple> GetColumnHeaders() const;
        com_array<Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple> GetRowHeaders() const;
        int32_t Row() const;
        int32_t Column() const;
        int32_t RowSpan() const;
        int32_t ColumnSpan() const;
        Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple ContainingGrid() const;
        com_array<Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple> GetColumnHeaderItems() const;
        com_array<Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple> GetRowHeaderItems() const;
#pragma endregion

        // Null once the node has left the tree, though something may still hold on to the peer.
        std::shared_ptr<const Node> Current() const;
        bool Accepts(std::string_view action) const;
        void Act(std::string_view action, uint16_t custom = 0) const;
        // The name of one of the node's custom actions, or nothing if the program can't be asked to do it.
        std::optional<std::string> CustomAction(uint16_t id) const;
        winrt::hstring CustomActionId(uint16_t id) const;
        // The number that Windows has for the node's language, or 0 if there's none.
        int32_t Culture() const;
        void SetNumber(double value) const;
        bool IsNumberReadOnly() const;

        // Whether the node has text that a screen reader can move through.
        static bool HasText(const Node& node) noexcept;
        ::Microsoft::Console::Osc508::FieldText Text() const;
        std::optional<::Microsoft::Console::Osc508::TextRange> SelectedText() const;
        void SelectText(::Microsoft::Console::Osc508::TextRange range) const;

    private:
        // The table this node is, or the one it's a cell of, and that table's id. It's empty for anything else.
        std::pair<uint32_t, ::Microsoft::Console::Osc508::Table> _table() const;
        // Which word says what it is, if its control type doesn't.
        ::Microsoft::Console::Osc508::RoleWord _roleWord() const;
        com_array<Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple> _providers(const std::vector<uint32_t>& ids) const;
        bool _isInItemName() const;

        winrt::weak_ref<TermControlAutomationPeer> _terminal;
        uint32_t _id;
        std::string _role;
        Windows::UI::Xaml::Automation::Peers::AutomationControlType _type;
        // An action keeps its peer for as long as the node lists it.
        mutable std::unordered_map<uint16_t, winrt::com_ptr<SemanticActionAutomationPeer>> _actions;
    };

    // One of a node's custom actions. Windows has no list of actions, so each of them is a button in the node,
    // after its children.
    struct SemanticActionAutomationPeer :
        public winrt::Windows::UI::Xaml::Automation::Peers::AutomationPeerT<SemanticActionAutomationPeer,
                                                                            winrt::Windows::UI::Xaml::Automation::Provider::IInvokeProvider>
    {
        SemanticActionAutomationPeer(winrt::weak_ref<SemanticNodeAutomationPeer> node, uint16_t id);

        Windows::UI::Xaml::Automation::Peers::AutomationControlType GetAutomationControlTypeCore() const;
        Windows::Foundation::IInspectable GetPatternCore(Windows::UI::Xaml::Automation::Peers::PatternInterface pattern) const;
        Windows::Foundation::Rect GetBoundingRectangleCore() const;
        Windows::Foundation::Point GetClickablePointCore() const;
        hstring GetAutomationIdCore() const;
        hstring GetClassNameCore() const;
        hstring GetNameCore() const;
        int32_t GetCultureCore() const;
        bool IsContentElementCore() const;
        bool IsControlElementCore() const;
        bool IsEnabledCore() const;
        bool IsKeyboardFocusableCore() const;
        bool IsOffscreenCore() const;
        void Invoke() const;

    private:
        winrt::weak_ref<SemanticNodeAutomationPeer> _node;
        uint16_t _id;
    };
}

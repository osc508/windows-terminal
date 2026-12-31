/*++
Copyright (c) Microsoft Corporation
Licensed under the MIT license.

Module Name:
- TermControlAutomationPeer.h

Abstract:
- This module provides UI Automation access to the TermControl
  to support both automation tests and accessibility (screen
  reading) applications. This mainly interacts with ScreenInfoUiaProvider
  to allow for shared code between ConHost and Windows Terminal
  accessibility providers.
- Based on the Custom Automation Peers guide on msdn
  (https://docs.microsoft.com/en-us/windows/uwp/design/accessibility/custom-automation-peers)
- Wraps the UIAutomationCore ITextProvider
  (https://docs.microsoft.com/en-us/windows/win32/api/uiautomationcore/nn-uiautomationcore-itextprovider)
  with a XAML ITextProvider
  (https://docs.microsoft.com/en-us/uwp/api/windows.ui.xaml.automation.provider.itextprovider)

Author(s):
- Carlos Zamora   (CaZamor)    2019
--*/

#pragma once

#include "ControlInteractivity.h"
#include "../../terminal/osc508/Bounds.hpp"
#include "../../terminal/osc508/Moves.hpp"
#include "../../terminal/osc508/TextUnits.hpp"
#include "../types/TermControlUiaProvider.hpp"
#include "../types/IUiaEventDispatcher.h"
#include "../types/IControlAccessibilityInfo.h"

namespace winrt::Microsoft::Terminal::Control::implementation
{
    struct TermControl;
    struct SemanticNodeAutomationPeer;

    struct TermControlAutomationPeer :
        public winrt::Windows::UI::Xaml::Automation::Peers::FrameworkElementAutomationPeerT<TermControlAutomationPeer,
                                                                                            winrt::Windows::UI::Xaml::Automation::Provider::ITextProvider>,
        ::Microsoft::Console::Types::IUiaEventDispatcher,
        ::Microsoft::Console::Types::IControlAccessibilityInfo
    {
    public:
        TermControlAutomationPeer(winrt::com_ptr<Microsoft::Terminal::Control::implementation::TermControl> owner);

        ~TermControlAutomationPeer();

        void RecordKeyEvent(const WORD vkey);
        void Close();

#pragma region OSC 508
        // The tree a program sent, as it was at the last refresh. Only used on the UI thread.
        void RefreshSemanticTree();
        // Keeps the screen's text quiet for so many milliseconds, or until the tree that replaces it is here. Called on any thread.
        void HoldScreenText(uint32_t milliseconds) noexcept;
        // Reports the text that was kept quiet, once it's clear that no tree replaces it. Only used on the UI thread.
        void CatchUpWithScreenText();
        const ::Microsoft::Terminal::Core::Terminal::SemanticTree& SemanticTree() const noexcept { return _semanticTree; }
        // What each of its nodes is in.
        const std::unordered_map<uint32_t, uint32_t>& SemanticParents() const noexcept { return _semanticParents; }
        winrt::com_ptr<SemanticNodeAutomationPeer> SemanticNode(uint32_t id) const;
        winrt::com_ptr<SemanticNodeAutomationPeer> SemanticParent(uint32_t id) const;
        uint32_t SemanticFocus() const noexcept { return _semanticFocus; }
        // The core, or null once the terminal has closed.
        winrt::com_ptr<ControlCore> Core() const;
        Windows::Foundation::Rect SemanticBounds(uint32_t id) const;
#pragma endregion

#pragma region FrameworkElementAutomationPeer
        Windows::Foundation::Collections::IVector<Windows::UI::Xaml::Automation::Peers::AutomationPeer> GetChildrenCore() const;
        Windows::Foundation::IInspectable GetFocusedElementCore() const;
        bool HasKeyboardFocusCore() const;
        hstring GetClassNameCore() const;
        Windows::UI::Xaml::Automation::Peers::AutomationControlType GetAutomationControlTypeCore() const;
        hstring GetLocalizedControlTypeCore() const;
        Windows::Foundation::IInspectable GetPatternCore(Windows::UI::Xaml::Automation::Peers::PatternInterface patternInterface) const;
        Windows::UI::Xaml::Automation::Peers::AutomationOrientation GetOrientationCore() const;
        hstring GetNameCore() const;
        hstring GetHelpTextCore() const;
        Windows::UI::Xaml::Automation::Peers::AutomationLiveSetting GetLiveSettingCore() const;
#pragma endregion

#pragma region IUiaEventDispatcher
        void SignalSelectionChanged() override;
        void SignalTextChanged() override;
        void SignalCursorChanged() override;
        void NotifyNewOutput(std::wstring_view newOutput) override;
#pragma endregion

#pragma region ITextProvider Pattern
        Windows::UI::Xaml::Automation::Provider::ITextRangeProvider RangeFromPoint(Windows::Foundation::Point screenLocation);
        Windows::UI::Xaml::Automation::Provider::ITextRangeProvider RangeFromChild(Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple childElement);
        com_array<Windows::UI::Xaml::Automation::Provider::ITextRangeProvider> GetVisibleRanges();
        com_array<Windows::UI::Xaml::Automation::Provider::ITextRangeProvider> GetSelection();
        Windows::UI::Xaml::Automation::SupportedTextSelection SupportedTextSelection();
        Windows::UI::Xaml::Automation::Provider::ITextRangeProvider DocumentRange();
#pragma endregion

#pragma region IControlAccessibilityInfo Pattern
        // Inherited via IControlAccessibilityInfo
        virtual til::size GetFontSize() const noexcept override;
        virtual til::rect GetBounds() const noexcept override;
        virtual til::rect GetPadding() const noexcept override;
        virtual void ChangeViewport(const til::inclusive_rect& NewWindow) override;
        virtual HRESULT GetHostUiaProvider(IRawElementProviderSimple** provider) override;
#pragma endregion

    private:
        Windows::UI::Xaml::Automation::Provider::ITextRangeProvider _CreateXamlUiaTextRange(::ITextRangeProvider* returnVal) const;
        winrt::com_array<Windows::UI::Xaml::Automation::Provider::ITextRangeProvider> WrapArrayOfTextRangeProviders(SAFEARRAY* textRanges);

        winrt::weak_ref<Microsoft::Terminal::Control::implementation::TermControl> _termControl;
        ::Microsoft::WRL::ComPtr<::Microsoft::Terminal::TermControlUiaProvider> _uiaProvider;

        til::rect _controlPadding{};
        til::shared_mutex<std::deque<wchar_t>> _keyEvents;

        // Something that's said again when it changes, but not too often.
        struct Spoken
        {
            std::string text;
            ::Microsoft::Console::Osc508::Pace pace;
        };

        void _updateSemanticFocus(uint32_t id);
        bool _screenTextIsQuiet() const noexcept;
        bool _missScreenText() noexcept;
        bool _maySay(::Microsoft::Console::Osc508::Pace& pace);
        void _announceNews();
        std::string _takeMove(const ::Microsoft::Console::Osc508::Tree* before);

        ::Microsoft::Terminal::Core::Terminal::SemanticTree _semanticTree;
        std::shared_ptr<const ::Microsoft::Console::Osc508::Tree> _semanticTreeSent; // as the program sent it
        std::unordered_map<uint32_t, winrt::com_ptr<SemanticNodeAutomationPeer>> _semanticNodes; // the ones that are shown
        std::unordered_map<uint32_t, uint32_t> _semanticParents;
        std::unordered_map<uint32_t, Spoken> _semanticLive;
        std::optional<uint32_t> _semanticActive; // the current item of a text field
        Spoken _semanticActiveSaid;
        uint32_t _semanticFocus = 0; // 0 while the terminal itself has the focus, or nothing in it does
        winrt::com_ptr<SemanticNodeAutomationPeer> _semanticFocusPeer; // a node gets a new one with a new role
        Spoken _semanticFocusName;
        winrt::com_ptr<SemanticNodeAutomationPeer> _semanticSpeaker; // for announcements without a tree
        std::vector<std::string> _semanticNews; // what's waiting to be announced
        std::string _semanticNewsItem; // and the current item of a text field, which comes before it
        bool _semanticNewsAssertive = false;
        ::Microsoft::Console::Osc508::Pace _semanticNewsPace;
        ::Microsoft::Console::Osc508::FocusGap _semanticFocusGap;
        uint64_t _semanticKeyAt = 0; // when the user last pressed a key
        uint64_t _semanticQuietUntil = 0; // until when only alerts are announced
        bool _semanticKeyMoves = false; // whether that key moves through a list
        ::Microsoft::Console::Osc508::MoveWatch _semanticMoves; // of the caret in the field with the focus
        std::shared_ptr<const ::Microsoft::Console::Osc508::Tree> _semanticHeldFrom; // what the last events about that field were about, if later ones wait
        uint64_t _semanticSayIn = 0; // milliseconds until something that had to wait can be said, or 0
        // While a program's tree replaces the screen, the terminal's own text isn't exposed. Read on any thread.
        std::atomic<bool> _semanticTreeReplaces{ false };
        std::atomic<uint64_t> _screenTextHeldUntil{ 0 };
        std::atomic<bool> _screenTextMissed{ false };
        til::shared_mutex<std::wstring> _outputMissed;
        SafeDispatcherTimer _semanticTimer;
        SafeDispatcherTimer _semanticSayTimer;
        SafeDispatcherTimer _screenTextTimer;
    };
}

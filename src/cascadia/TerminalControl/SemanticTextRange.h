// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

// The text of a field in a program's OSC 508 tree, for UI Automation's Text pattern. Screen readers need
// it to follow the caret, and to say the character that an arrow key or Backspace went over.

#pragma once

#include "SemanticNodeAutomationPeer.h"
#include "../../terminal/osc508/TextUnits.hpp"

namespace winrt::Microsoft::Terminal::Control::implementation
{
    // Both ITextProvider and ISelectionProvider have a GetSelection, so the peer can't be both.
    struct SemanticTextProvider : winrt::implements<SemanticTextProvider, Windows::UI::Xaml::Automation::Provider::ITextProvider>
    {
        explicit SemanticTextProvider(winrt::com_ptr<SemanticNodeAutomationPeer> peer) noexcept;

        Windows::UI::Xaml::Automation::Provider::ITextRangeProvider DocumentRange() const;
        Windows::UI::Xaml::Automation::SupportedTextSelection SupportedTextSelection() const noexcept;
        com_array<Windows::UI::Xaml::Automation::Provider::ITextRangeProvider> GetSelection() const;
        com_array<Windows::UI::Xaml::Automation::Provider::ITextRangeProvider> GetVisibleRanges() const;
        Windows::UI::Xaml::Automation::Provider::ITextRangeProvider RangeFromChild(const Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple& child) const;
        Windows::UI::Xaml::Automation::Provider::ITextRangeProvider RangeFromPoint(const Windows::Foundation::Point& point) const;

    private:
        winrt::com_ptr<SemanticNodeAutomationPeer> _peer;
    };

    struct SemanticTextRange : winrt::implements<SemanticTextRange, Windows::UI::Xaml::Automation::Provider::ITextRangeProvider>
    {
        using Endpoint = Windows::UI::Xaml::Automation::Text::TextPatternRangeEndpoint;
        using TextUnit = Windows::UI::Xaml::Automation::Text::TextUnit;
        using Range = Windows::UI::Xaml::Automation::Provider::ITextRangeProvider;

        SemanticTextRange(winrt::com_ptr<SemanticNodeAutomationPeer> peer, ::Microsoft::Console::Osc508::TextRange range) noexcept;

        Range Clone() const;
        bool Compare(const Range& other) const;
        int32_t CompareEndpoints(Endpoint endpoint, const Range& other, Endpoint otherEndpoint) const;
        void ExpandToEnclosingUnit(TextUnit unit);
        Range FindAttribute(int32_t attribute, const Windows::Foundation::IInspectable& value, bool backward) const;
        Range FindText(const hstring& text, bool backward, bool ignoreCase) const;
        Windows::Foundation::IInspectable GetAttributeValue(int32_t attribute) const;
        void GetBoundingRectangles(com_array<double>& rects) const;
        Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple GetEnclosingElement() const;
        hstring GetText(int32_t maxLength) const;
        int32_t Move(TextUnit unit, int32_t count);
        int32_t MoveEndpointByUnit(Endpoint endpoint, TextUnit unit, int32_t count);
        void MoveEndpointByRange(Endpoint endpoint, const Range& other, Endpoint otherEndpoint);
        void Select() const;
        void AddToSelection() const;
        void RemoveFromSelection() const;
        void ScrollIntoView(bool alignToTop) const;
        com_array<Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple> GetChildren() const;

    private:
        size_t _at(Endpoint endpoint) const noexcept;

        winrt::com_ptr<SemanticNodeAutomationPeer> _peer;
        ::Microsoft::Console::Osc508::TextRange _range;
    };
}

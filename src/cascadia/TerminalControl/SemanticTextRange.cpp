// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

#include "pch.h"
#include "SemanticTextRange.h"

#include <UIAutomationClient.h> // UIA_IsReadOnlyAttributeId
#include <UIAutomationCoreApi.h> // UIA_E_NOTSUPPORTED

using namespace ::Microsoft::Console::Osc508;
using namespace std::literals;

namespace XamlAutomation
{
    using winrt::Windows::UI::Xaml::Automation::SupportedTextSelection;
    using winrt::Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple;
    using winrt::Windows::UI::Xaml::Automation::Provider::ITextRangeProvider;
}

namespace winrt::Microsoft::Terminal::Control::implementation
{
    static Unit unitFrom(const SemanticTextRange::TextUnit unit) noexcept
    {
        using TextUnit = SemanticTextRange::TextUnit;
        switch (unit)
        {
        case TextUnit::Character:
            return Unit::eCHARACTER;
        case TextUnit::Word:
            return Unit::eWORD;
        case TextUnit::Line:
        case TextUnit::Paragraph:
            return Unit::eLINE;
        default:
            return Unit::eALL;
        }
    }

#pragma region ITextProvider
    SemanticTextProvider::SemanticTextProvider(winrt::com_ptr<SemanticNodeAutomationPeer> peer) noexcept :
        _peer{ std::move(peer) }
    {
    }

    XamlAutomation::ITextRangeProvider SemanticTextProvider::DocumentRange() const
    {
        return winrt::make<SemanticTextRange>(_peer, TextRange{ 0, _peer->Text().text.size() });
    }

    XamlAutomation::SupportedTextSelection SemanticTextProvider::SupportedTextSelection() const noexcept
    {
        return XamlAutomation::SupportedTextSelection::Single;
    }

    // The selection, or an empty range where the caret is.
    com_array<XamlAutomation::ITextRangeProvider> SemanticTextProvider::GetSelection() const
    {
        const auto range = _peer->SelectedText();
        if (!range)
        {
            return {};
        }
        return com_array<XamlAutomation::ITextRangeProvider>{ winrt::make<SemanticTextRange>(_peer, *range) };
    }

    com_array<XamlAutomation::ITextRangeProvider> SemanticTextProvider::GetVisibleRanges() const
    {
        return com_array<XamlAutomation::ITextRangeProvider>{ DocumentRange() };
    }

    XamlAutomation::ITextRangeProvider SemanticTextProvider::RangeFromChild(const XamlAutomation::IRawElementProviderSimple& /*child*/) const
    {
        return DocumentRange();
    }

    // The bounds of a field may include a prompt, so there's no telling which character this is.
    XamlAutomation::ITextRangeProvider SemanticTextProvider::RangeFromPoint(const Windows::Foundation::Point& /*point*/) const
    {
        return winrt::make<SemanticTextRange>(_peer, TextRange{});
    }
#pragma endregion

#pragma region ITextRangeProvider
    SemanticTextRange::SemanticTextRange(winrt::com_ptr<SemanticNodeAutomationPeer> peer, const TextRange range) noexcept :
        _peer{ std::move(peer) },
        _range{ range }
    {
    }

    size_t SemanticTextRange::_at(const Endpoint endpoint) const noexcept
    {
        return endpoint == Endpoint::Start ? _range.start : _range.end;
    }

    XamlAutomation::ITextRangeProvider SemanticTextRange::Clone() const
    {
        return winrt::make<SemanticTextRange>(_peer, _range);
    }

    bool SemanticTextRange::Compare(const Range& other) const
    {
        const auto that = winrt::get_self<SemanticTextRange>(other);
        return _peer == that->_peer && _range == that->_range;
    }

    int32_t SemanticTextRange::CompareEndpoints(const Endpoint endpoint, const Range& other, const Endpoint otherEndpoint) const
    {
        const auto that = winrt::get_self<SemanticTextRange>(other);
        return gsl::narrow_cast<int32_t>(_at(endpoint)) - gsl::narrow_cast<int32_t>(that->_at(otherEndpoint));
    }

    void SemanticTextRange::ExpandToEnclosingUnit(const TextUnit unit)
    {
        _range.expand(_peer->Text(), unitFrom(unit));
    }

    XamlAutomation::ITextRangeProvider SemanticTextRange::FindAttribute(const int32_t /*attribute*/, const Windows::Foundation::IInspectable& /*value*/, const bool /*backward*/) const
    {
        throw winrt::hresult_not_implemented();
    }

    XamlAutomation::ITextRangeProvider SemanticTextRange::FindText(const hstring& text, const bool backward, const bool ignoreCase) const
    {
        if (text.empty())
        {
            return nullptr;
        }
        const std::wstring haystack{ GetText(-1) };
        const auto same = [&](const wchar_t a, const wchar_t b) {
            return a == b || (ignoreCase && towlower(a) == towlower(b));
        };
        const auto found = backward ? std::find_end(haystack.begin(), haystack.end(), text.begin(), text.end(), same) :
                                      std::search(haystack.begin(), haystack.end(), text.begin(), text.end(), same);
        if (found == haystack.end())
        {
            return nullptr;
        }
        const auto start = _range.start + static_cast<size_t>(found - haystack.begin());
        return winrt::make<SemanticTextRange>(_peer, TextRange{ start, start + text.size() });
    }

    Windows::Foundation::IInspectable SemanticTextRange::GetAttributeValue(const int32_t attribute) const
    {
        if (attribute == UIA_IsReadOnlyAttributeId)
        {
            return box_value(_peer->IsReadOnly());
        }
        if (attribute == UIA_CultureAttributeId)
        {
            if (const auto culture = _peer->Culture(); culture != 0)
            {
                return box_value(culture);
            }
        }
        // COR_E_NOTSUPPORTED. See XamlUiaTextRange::GetAttributeValue() for why it has to be this one.
        winrt::throw_hresult(static_cast<HRESULT>(0x80131515L));
    }

    // All of the field, for the same reason as in RangeFromPoint().
    void SemanticTextRange::GetBoundingRectangles(com_array<double>& rects) const
    {
        rects = {};
        if (_range.start != _range.end)
        {
            const auto rect = _peer->GetBoundingRectangle();
            rects = com_array<double>{ rect.X, rect.Y, rect.Width, rect.Height };
        }
    }

    XamlAutomation::IRawElementProviderSimple SemanticTextRange::GetEnclosingElement() const
    {
        return _peer->Provider();
    }

    hstring SemanticTextRange::GetText(const int32_t maxLength) const
    {
        const auto field = _peer->Text();
        auto range = _range;
        range.clamp(field);
        auto text = std::wstring_view{ field.text }.substr(range.start, range.end - range.start);
        if (maxLength >= 0)
        {
            text = text.substr(0, maxLength);
        }
        return hstring{ text };
    }

    int32_t SemanticTextRange::Move(const TextUnit unit, const int32_t count)
    {
        return _range.move(_peer->Text(), unitFrom(unit), count);
    }

    int32_t SemanticTextRange::MoveEndpointByUnit(const Endpoint endpoint, const TextUnit unit, const int32_t count)
    {
        const auto field = _peer->Text();
        return endpoint == Endpoint::Start ? _range.move_start(field, unitFrom(unit), count) :
                                             _range.move_end(field, unitFrom(unit), count);
    }

    void SemanticTextRange::MoveEndpointByRange(const Endpoint endpoint, const Range& other, const Endpoint otherEndpoint)
    {
        const auto to = winrt::get_self<SemanticTextRange>(other)->_at(otherEndpoint);
        if (endpoint == Endpoint::Start)
        {
            _range.start = to;
            _range.end = std::max(_range.end, to);
        }
        else
        {
            _range.end = to;
            _range.start = std::min(_range.start, to);
        }
    }

    void SemanticTextRange::Select() const
    {
        _peer->SelectText(_range);
    }

    void SemanticTextRange::AddToSelection() const
    {
        throw winrt::hresult_error(UIA_E_NOTSUPPORTED);
    }

    void SemanticTextRange::RemoveFromSelection() const
    {
        throw winrt::hresult_error(UIA_E_NOTSUPPORTED);
    }

    void SemanticTextRange::ScrollIntoView(const bool /*alignToTop*/) const
    {
        // The program decides what's visible.
    }

    com_array<XamlAutomation::IRawElementProviderSimple> SemanticTextRange::GetChildren() const
    {
        return {};
    }
#pragma endregion
}

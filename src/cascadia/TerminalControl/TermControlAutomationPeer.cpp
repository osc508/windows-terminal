// Copyright (c) Microsoft Corporation.
// Licensed under the MIT license.

#include "pch.h"
#include <UIAutomationCore.h>
#include "TermControlAutomationPeer.h"
#include "TermControl.h"
#include "SemanticNodeAutomationPeer.h"

#include "XamlUiaTextRange.h"
#include "../types/UiaTracing.h"

using namespace Microsoft::Console::Types;
using namespace winrt::Windows::UI::Xaml::Automation::Peers;
using namespace winrt::Windows::Graphics::Display;

namespace UIA
{
    using ::ITextRangeProvider;
    using ::SupportedTextSelection;
}

namespace XamlAutomation
{
    using winrt::Windows::UI::Xaml::Automation::SupportedTextSelection;
    using winrt::Windows::UI::Xaml::Automation::Provider::IRawElementProviderSimple;
    using winrt::Windows::UI::Xaml::Automation::Provider::ITextRangeProvider;
}

static constexpr wchar_t UNICODE_NEWLINE{ L'\n' };

// Method Description:
// - creates a copy of the provided text with all of the control characters removed
// Arguments:
// - text: the string we're sanitizing
// Return Value:
// - a copy of "sanitized" with all of the control characters removed
static std::wstring Sanitize(std::wstring_view text)
{
    std::wstring sanitized{ text };
    sanitized.erase(std::remove_if(sanitized.begin(), sanitized.end(), [](wchar_t c) {
                        return (c < UNICODE_SPACE && c != UNICODE_NEWLINE) || c == 0x7F /*DEL*/;
                    }),
                    sanitized.end());
    return sanitized;
}

// Method Description:
// - verifies if a given string has text that would be read by a screen reader.
// - a string of control characters, for example, would not be read.
// Arguments:
// - text: the string we're validating
// Return Value:
// - true, if the text is readable; otherwise, false.
static constexpr bool IsReadable(std::wstring_view text)
{
    for (const auto c : text)
    {
        if (c > UNICODE_SPACE)
        {
            return true;
        }
    }
    return false;
}

namespace winrt::Microsoft::Terminal::Control::implementation
{
    TermControlAutomationPeer::TermControlAutomationPeer(winrt::com_ptr<TermControl> owner) :
        FrameworkElementAutomationPeerT(*owner.get()), // pass owner to FrameworkElementAutomationPeer
        _termControl{ owner }
    {
        THROW_IF_FAILED(::Microsoft::WRL::MakeAndInitialize<::Microsoft::Terminal::TermControlUiaProvider>(&_uiaProvider, owner->_core->GetRenderData(), this));

        // XAML makes a peer when something first reads the terminal, which is the sign that programs should
        // send their trees. The tree may be here already, if this isn't the terminal's first peer.
        _semanticTimer.Interval(std::chrono::seconds{ 1 });
        owner->_core->WantSemanticTree();
        owner->_coreSemanticTreeChanged(nullptr, nullptr);
    };

    // What a screen reader makes of a key, or nothing for one that does nothing by itself.
    static std::optional<::Microsoft::Console::Osc508::KeyKind> keyKind(const WORD vkey) noexcept
    {
        using ::Microsoft::Console::Osc508::KeyKind;
        switch (vkey)
        {
        case VK_SHIFT:
        case VK_LSHIFT:
        case VK_RSHIFT:
        case VK_CONTROL:
        case VK_LCONTROL:
        case VK_RCONTROL:
        case VK_MENU:
        case VK_LMENU:
        case VK_RMENU:
        case VK_LWIN:
        case VK_RWIN:
        case VK_CAPITAL:
            return std::nullopt;
        case VK_UP:
        case VK_DOWN:
        case VK_LEFT:
        case VK_RIGHT:
        case VK_PRIOR:
        case VK_NEXT:
        case VK_HOME:
        case VK_END:
        case VK_ESCAPE: // The caret can go back a character as this ends a mode.
            return KeyKind::eMOVES;
        case VK_RETURN:
        case VK_BACK:
        case VK_DELETE:
        case VK_TAB:
            return KeyKind::eEDITS;
        default:
            return KeyKind::eOTHER;
        }
    }

    void TermControlAutomationPeer::RecordKeyEvent(const WORD vkey)
    {
        _semanticKeyAt = GetTickCount64();
        _semanticKeyMoves = vkey == VK_UP || vkey == VK_DOWN || vkey == VK_PRIOR || vkey == VK_NEXT;
        if (const auto key = keyKind(vkey))
        {
            _semanticMoves.key(*key, _semanticKeyAt);
        }
        if (const auto charCode{ MapVirtualKey(vkey, MAPVK_VK_TO_CHAR) })
        {
            if (const auto keyEventChar{ gsl::narrow_cast<wchar_t>(charCode) }; IsReadable({ &keyEventChar, 1 }))
            {
                _keyEvents.lock()->emplace_back(keyEventChar);
            }
        }
    }

    void TermControlAutomationPeer::Close()
    {
        // GH#13978: If the TermControl has already been removed from the UI tree, XAML might run into weird bugs.
        // This will prevent the `dispatcher.RunAsync` calls below from raising UIA events on the main thread.
        _termControl = {};
        _semanticTimer.Destroy();
        _semanticSayTimer.Destroy();
        _screenTextTimer.Destroy();
    }

    // Method Description:
    // - Signals the ui automation client that the terminal's selection has changed and should be updated
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TermControlAutomationPeer::SignalSelectionChanged()
    {
        if (_missScreenText())
        {
            return;
        }
        UiaTracing::Signal::SelectionChanged();
        auto dispatcher{ Dispatcher() };
        if (!dispatcher)
        {
            return;
        }
        dispatcher.RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal, [weakThis{ get_weak() }]() {
            if (auto strongThis{ weakThis.get() })
            {
                if (auto control{ strongThis->_termControl.get() })
                {
                    // The event that is raised when the text selection is modified.
                    strongThis->RaiseAutomationEvent(AutomationEvents::TextPatternOnTextSelectionChanged);
                }
            }
        });
    }

    // Method Description:
    // - Signals the ui automation client that the terminal's output has changed and should be updated
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TermControlAutomationPeer::SignalTextChanged()
    {
        if (_missScreenText())
        {
            return;
        }
        UiaTracing::Signal::TextChanged();
        auto dispatcher{ Dispatcher() };
        if (!dispatcher)
        {
            return;
        }
        dispatcher.RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal, [weakThis{ get_weak() }]() {
            if (auto strongThis{ weakThis.get() })
            {
                if (auto control{ strongThis->_termControl.get() })
                {
                    // The event that is raised when textual content is modified.
                    strongThis->RaiseAutomationEvent(AutomationEvents::TextPatternOnTextChanged);
                }
            }
        });
    }

    // Method Description:
    // - Signals the ui automation client that the cursor's state has changed and should be updated
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TermControlAutomationPeer::SignalCursorChanged()
    {
        if (_missScreenText())
        {
            return;
        }
        UiaTracing::Signal::CursorChanged();
        auto dispatcher{ Dispatcher() };
        if (!dispatcher)
        {
            return;
        }
        dispatcher.RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal, [weakThis{ get_weak() }]() {
            if (auto strongThis{ weakThis.get() })
            {
                if (auto control{ strongThis->_termControl.get() })
                {
                    // The event that is raised when the text was changed in an edit control.
                    // Do NOT fire a TextEditTextChanged. Generally, an app on the other side
                    //    will expect more information. Though you can dispatch that event
                    //    on its own, it may result in a nullptr exception on the other side
                    //    because no additional information was provided. Crashing the screen
                    //    reader.
                    strongThis->RaiseAutomationEvent(AutomationEvents::TextPatternOnTextSelectionChanged);
                }
            }
        });
    }

    void TermControlAutomationPeer::NotifyNewOutput(std::wstring_view newOutput)
    {
        if (_missScreenText())
        {
            _keyEvents.lock()->clear();
            // More than anyone would listen to isn't worth keeping.
            if (const auto missed = _outputMissed.lock(); !_semanticTreeReplaces.load(std::memory_order_relaxed) && missed->size() < 4000)
            {
                missed->append(newOutput);
            }
            return;
        }
        auto sanitized{ Sanitize(newOutput) };
        // Try to suppress any events (or event data)
        // that are just the keypresses that the user made
        {
            auto keyEvents = _keyEvents.lock();
            while (!keyEvents->empty() && IsReadable(sanitized))
            {
                if (til::toupper_ascii(sanitized.front()) == keyEvents->front())
                {
                    // the key event's character (i.e. the "A" key) matches
                    // the output character (i.e. "a" or "A" text).
                    // We can assume that the output character resulted from
                    // the pressed key, so we can ignore it.
                    sanitized = sanitized.substr(1);
                    keyEvents->pop_front();
                }
                else
                {
                    // The output doesn't match,
                    // so clear the input stack and
                    // move on to fire the event.
                    keyEvents->clear();
                    break;
                }
            }
        }

        // Suppress event if the remaining text is not readable
        if (!IsReadable(sanitized))
        {
            return;
        }

        auto dispatcher{ Dispatcher() };
        if (!dispatcher)
        {
            return;
        }

        // IMPORTANT:
        // [1] make sure the scope returns a copy of "sanitized" so that it isn't accidentally deleted
        // [2] AutomationNotificationProcessing::All --> ensures it can be interrupted by keyboard events
        // [3] Do not "RunAsync(...).get()". For whatever reason, this causes NVDA to just not receive "SignalTextChanged()"'s events.
        dispatcher.RunAsync(Windows::UI::Core::CoreDispatcherPriority::Normal, [weakThis{ get_weak() }, sanitizedCopy{ hstring{ sanitized } }]() {
            // A program's tree may have replaced the text in the meantime.
            if (auto strongThis{ weakThis.get() }; strongThis && !strongThis->_screenTextIsQuiet())
            {
                if (auto control{ strongThis->_termControl.get() })
                {
                    try
                    {
                        strongThis->RaiseNotificationEvent(AutomationNotificationKind::ActionCompleted,
                                                           AutomationNotificationProcessing::All,
                                                           sanitizedCopy,
                                                           L"TerminalTextOutput");
                    }
                    CATCH_LOG();
                }
            }
        });
    }

    hstring TermControlAutomationPeer::GetClassNameCore() const
    {
        // IMPORTANT: Do NOT change the name. Screen readers like JAWS may be dependent on this being "TermControl".
        return L"TermControl";
    }

    AutomationControlType TermControlAutomationPeer::GetAutomationControlTypeCore() const
    {
        return AutomationControlType::Text;
    }

    hstring TermControlAutomationPeer::GetLocalizedControlTypeCore() const
    {
        return RS_(L"TerminalControl_ControlType");
    }

    Windows::Foundation::IInspectable TermControlAutomationPeer::GetPatternCore(PatternInterface patternInterface) const
    {
        switch (patternInterface)
        {
        case PatternInterface::Text:
            // The program's tree has the text, and having it here too would say everything twice.
            if (_semanticTreeReplaces.load(std::memory_order_relaxed))
            {
                return nullptr;
            }
            return *this;
            break;
        default:
            return nullptr;
        }
    }

    AutomationOrientation TermControlAutomationPeer::GetOrientationCore() const
    {
        return AutomationOrientation::Vertical;
    }

    hstring TermControlAutomationPeer::GetNameCore() const
    {
        // fall back to title if profile name is empty
        if (auto control{ _termControl.get() })
        {
            const auto originalName = control->GetStartingTitle();
            if (originalName.empty())
            {
                return control->Title();
            }
            else
            {
                return originalName;
            }
        }

        return {};
    }

    hstring TermControlAutomationPeer::GetHelpTextCore() const
    {
        if (const auto control{ _termControl.get() })
        {
            return control->Title();
        }
        return {};
    }

    AutomationLiveSetting TermControlAutomationPeer::GetLiveSettingCore() const
    {
        return AutomationLiveSetting::Polite;
    }

#pragma region ITextProvider
    com_array<XamlAutomation::ITextRangeProvider> TermControlAutomationPeer::GetSelection()
    {
        SAFEARRAY* pReturnVal;
        THROW_IF_FAILED(_uiaProvider->GetSelection(&pReturnVal));
        return WrapArrayOfTextRangeProviders(pReturnVal);
    }

    com_array<XamlAutomation::ITextRangeProvider> TermControlAutomationPeer::GetVisibleRanges()
    {
        SAFEARRAY* pReturnVal;
        THROW_IF_FAILED(_uiaProvider->GetVisibleRanges(&pReturnVal));
        return WrapArrayOfTextRangeProviders(pReturnVal);
    }

    XamlAutomation::ITextRangeProvider TermControlAutomationPeer::RangeFromChild(XamlAutomation::IRawElementProviderSimple /*childElement*/)
    {
        // A program's nodes aren't part of the screen's text. The range below would be an empty one, and
        // Narrator says the text of a list item's range rather than its name. It may ask even while the
        // tree replaces the text, when it got hold of the text pattern before the tree came.
        if (!_semanticNodes.empty())
        {
            throw winrt::hresult_invalid_argument();
        }

        UIA::ITextRangeProvider* returnVal;
        // ScreenInfoUiaProvider doesn't actually use parameter, so just pass in nullptr
        THROW_IF_FAILED(_uiaProvider->RangeFromChild(/* IRawElementProviderSimple */ nullptr,
                                                     &returnVal));
        return _CreateXamlUiaTextRange(returnVal);
    }

    XamlAutomation::ITextRangeProvider TermControlAutomationPeer::RangeFromPoint(Windows::Foundation::Point screenLocation)
    {
        UIA::ITextRangeProvider* returnVal;
        THROW_IF_FAILED(_uiaProvider->RangeFromPoint({ screenLocation.X, screenLocation.Y }, &returnVal));
        return _CreateXamlUiaTextRange(returnVal);
    }

    XamlAutomation::ITextRangeProvider TermControlAutomationPeer::DocumentRange()
    {
        UIA::ITextRangeProvider* returnVal;
        THROW_IF_FAILED(_uiaProvider->get_DocumentRange(&returnVal));
        return _CreateXamlUiaTextRange(returnVal);
    }

    XamlAutomation::SupportedTextSelection TermControlAutomationPeer::SupportedTextSelection()
    {
        UIA::SupportedTextSelection returnVal;
        THROW_IF_FAILED(_uiaProvider->get_SupportedTextSelection(&returnVal));
        return static_cast<XamlAutomation::SupportedTextSelection>(returnVal);
    }

#pragma endregion

#pragma region IControlAccessibilityInfo
    til::size TermControlAutomationPeer::GetFontSize() const noexcept
    {
        if (const auto control{ _termControl.get() })
        {
            return { til::math::rounding, control->_core->FontSize() };
        }
        return {};
    }

    til::rect TermControlAutomationPeer::GetBounds() const noexcept
    {
        return { til::math::rounding, GetBoundingRectangle() };
    }

    HRESULT TermControlAutomationPeer::GetHostUiaProvider(IRawElementProviderSimple** provider)
    {
        RETURN_HR_IF(E_INVALIDARG, provider == nullptr);
        *provider = nullptr;

        return S_OK;
    }

    til::rect TermControlAutomationPeer::GetPadding() const noexcept
    {
        if (const auto control{ _termControl.get() })
        {
            const auto padding{ control->GetPadding() };
            return {
                til::math::rounding,
                padding.Left,
                padding.Top,
                padding.Right,
                padding.Bottom,
            };
        }
        return {};
    }

    void TermControlAutomationPeer::ChangeViewport(const til::inclusive_rect& NewWindow)
    {
        if (const auto control{ _termControl.get() })
        {
            control->_interactivity->ScrollToOffset(static_cast<float>(NewWindow.top));
        }
    }
#pragma endregion

    XamlAutomation::ITextRangeProvider TermControlAutomationPeer::_CreateXamlUiaTextRange(UIA::ITextRangeProvider* returnVal) const
    {
        const auto provider = ProviderFromPeer(*this);
        const auto xutr = winrt::make_self<XamlUiaTextRange>(returnVal, provider);
        return xutr.as<XamlAutomation::ITextRangeProvider>();
    };

    // Method Description:
    // - extracts the UiaTextRanges from the SAFEARRAY and converts them to Xaml ITextRangeProviders
    // Arguments:
    // - SAFEARRAY of UIA::UiaTextRange (ITextRangeProviders)
    // Return Value:
    // - com_array of Xaml Wrapped UiaTextRange (ITextRangeProviders)
    com_array<XamlAutomation::ITextRangeProvider> TermControlAutomationPeer::WrapArrayOfTextRangeProviders(SAFEARRAY* textRanges)
    {
        // transfer ownership of UiaTextRanges to this new vector
        auto providers = SafeArrayToOwningVector<::Microsoft::Terminal::TermControlUiaTextRange>(textRanges);
        const auto len = gsl::narrow<uint32_t>(providers.size());
        com_array<XamlAutomation::ITextRangeProvider> result{ len };

        for (uint32_t i = 0; i < len; ++i)
        {
            if (auto xutr = _CreateXamlUiaTextRange(providers[i].detach()))
            {
                result[i] = std::move(xutr);
            }
        }

        return result;
    }

#pragma region OSC 508
    // Here, because SemanticNodeAutomationPeer is only declared in the header.
    TermControlAutomationPeer::~TermControlAutomationPeer() = default;

    winrt::com_ptr<ControlCore> TermControlAutomationPeer::Core() const
    {
        const auto control{ _termControl.get() };
        return control ? control->_core : nullptr;
    }

    winrt::com_ptr<SemanticNodeAutomationPeer> TermControlAutomationPeer::SemanticNode(const uint32_t id) const
    {
        const auto it = _semanticNodes.find(id);
        return it == _semanticNodes.end() ? nullptr : it->second;
    }

    winrt::com_ptr<SemanticNodeAutomationPeer> TermControlAutomationPeer::SemanticParent(const uint32_t id) const
    {
        const auto it = _semanticParents.find(id);
        return it == _semanticParents.end() ? nullptr : SemanticNode(it->second);
    }

    Windows::Foundation::Collections::IVector<AutomationPeer> TermControlAutomationPeer::GetChildrenCore() const
    {
        auto children = winrt::single_threaded_vector<AutomationPeer>();
        if (_semanticTree.tree)
        {
            if (const auto root = SemanticNode(_semanticTree.tree->root))
            {
                children.Append(*root);
            }
        }
        else if (_semanticSpeaker)
        {
            children.Append(*_semanticSpeaker);
        }
        // The control's own children, such as the scroll bar
        if (const auto own = FrameworkElementAutomationPeerT::GetChildrenCore())
        {
            for (const auto& child : own)
            {
                children.Append(child);
            }
        }
        return children;
    }

    Windows::Foundation::IInspectable TermControlAutomationPeer::GetFocusedElementCore() const
    {
        if (const auto focused = SemanticNode(_semanticFocus))
        {
            return *focused;
        }
        return *this;
    }

    bool TermControlAutomationPeer::HasKeyboardFocusCore() const
    {
        return _semanticFocus == 0 && FrameworkElementAutomationPeerT::HasKeyboardFocusCore();
    }

    // Method Description:
    // - Where a node is on the screen: its own bounds, or else what its children cover, or else the
    //   bounds of the nearest node around it that has any, or else all of the terminal. Bounds are in
    //   cells, from the top left of the program's region.
    Windows::Foundation::Rect TermControlAutomationPeer::SemanticBounds(const uint32_t id) const
    {
        const auto whole = GetBoundingRectangle();
        const auto& tree = _semanticTree.tree;
        const auto control{ _termControl.get() };
        if (!tree || !control)
        {
            return whole;
        }

        // The same sums as TermControlUiaProvider::GetContentOrigin() and the text ranges do.
        const auto padding = control->GetPadding();
        const auto cell = control->_core->FontSize();
        const auto left = whole.X + static_cast<float>(padding.Left);
        const auto top = whole.Y + static_cast<float>(padding.Top) + static_cast<float>(_semanticTree.top) * cell.Height;

        const auto isShown = [&](const uint32_t node) { return _semanticNodes.contains(node); };
        const auto parentOf = [&](const uint32_t node) {
            const auto it = _semanticParents.find(node);
            return it == _semanticParents.end() ? 0 : it->second;
        };
        const auto bounds = ::Microsoft::Console::Osc508::bounds_of(*tree, id, isShown, parentOf);
        if (!bounds)
        {
            return whole;
        }
        const auto col = static_cast<float>((*bounds)[0]);
        const auto row = static_cast<float>((*bounds)[1]);
        const auto cols = static_cast<float>((*bounds)[2]);
        const auto rows = static_cast<float>((*bounds)[3]);
        const auto x0 = std::clamp(left + col * cell.Width, whole.X, whole.X + whole.Width);
        const auto y0 = std::clamp(top + row * cell.Height, whole.Y, whole.Y + whole.Height);
        const auto x1 = std::clamp(left + (col + cols) * cell.Width, whole.X, whole.X + whole.Width);
        const auto y1 = std::clamp(top + (row + rows) * cell.Height, whole.Y, whole.Y + whole.Height);
        return { x0, y0, x1 - x0, y1 - y0 };
    }

    // What a node and everything shown below it says, with or without the live regions below it, which say
    // what changes in them themselves.
    static void appendText(const ::Microsoft::Console::Osc508::Tree& tree, const auto& shown, const ::Microsoft::Console::Osc508::Node& node, std::string& out, const bool skipLive = false)
    {
        for (const auto part : { &node.label, &node.value })
        {
            if (*part && !(*part)->empty())
            {
                out += (out.empty() ? "" : ", ") + **part;
            }
        }
        for (const auto id : node.children)
        {
            if (shown.contains(id) && !(skipLive && tree.get(id)->liveness() != ::Microsoft::Console::Osc508::Live::eOFF))
            {
                appendText(tree, shown, *tree.get(id), out, skipLive);
            }
        }
    }

    // Method Description:
    // - Brings what UI Automation sees up to date with what the program last sent.
    void TermControlAutomationPeer::RefreshSemanticTree()
    try
    {
        using namespace ::Microsoft::Console::Osc508;

        const auto control{ _termControl.get() };
        if (!control)
        {
            return;
        }

        auto next = control->_core->TakeSemanticTree();
        // This also runs when the program hasn't sent anything new. Then the tree has to stay the same one.
        const auto isSame = next.tree == _semanticTreeSent;
        _semanticTreeSent = next.tree;
        next.tree = isSame ? _semanticTree.tree : with_group_text(next.tree);
        const auto before = std::exchange(_semanticTree, std::move(next));
        const auto& tree = _semanticTree.tree;

        // This asks again for a tree that didn't come.
        if (!_semanticTree.enabled)
        {
            _semanticTimer.Stop();
        }
        else if (!_semanticTimer.IsEnabled())
        {
            _semanticTimer.Tick([weakThis{ get_weak() }](auto&&, auto&&) {
                if (const auto self{ weakThis.get() })
                {
                    if (const auto core{ self->Core() })
                    {
                        core->PollSemanticTree();
                    }
                }
            });
            _semanticTimer.Start();
        }

        // The nodes that are shown: all that the root leads to.
        std::unordered_map<uint32_t, winrt::com_ptr<SemanticNodeAutomationPeer>> nodes;
        std::unordered_map<uint32_t, uint32_t> parents;
        std::vector<uint32_t> order; // of reading
        if (tree)
        {
            for (const auto& [id, node] : tree->nodes)
            {
                for (const auto child : node->children)
                {
                    parents.emplace(child, id);
                }
            }
            std::vector<uint32_t> todo{ tree->root };
            while (!todo.empty())
            {
                const auto& node = *tree->get(todo.back());
                todo.pop_back();
                auto peer = SemanticNode(node.id);
                if (!peer || !peer->Fits(node))
                {
                    peer = winrt::make_self<SemanticNodeAutomationPeer>(get_weak(), node);
                }
                nodes.emplace(node.id, std::move(peer));
                order.push_back(node.id);
                todo.insert(todo.end(), node.children.rbegin(), node.children.rend());
            }
        }

        const auto structureChanged = [&]() {
            if (nodes != _semanticNodes)
            {
                return true;
            }
            const auto canAsk = _semanticTree.numericActions;
            const auto couldAsk = before.numericActions;
            return std::ranges::any_of(nodes, [&](const auto& item) {
                const auto& is = *tree->get(item.first);
                const auto& was = *before.tree->get(item.first);
                // Custom actions are elements too, as long as the program can be asked to do them.
                return is.children != was.children || is.custom_actions != was.custom_actions ||
                       (!is.custom_actions.empty() && (is.disabled != was.disabled || canAsk != couldAsk));
            });
        }();
        const auto first = _semanticNodes.empty();
        _semanticNodes = std::move(nodes);
        _semanticParents = std::move(parents);
        _semanticTreeReplaces.store(!_semanticNodes.empty() && !tree->supplement, std::memory_order_relaxed);

        if (structureChanged)
        {
            // XAML learns what a peer's parent is when it's asked for the children. An event from a peer
            // without one wouldn't lead anywhere.
            GetChildren();
            for (const auto& [id, peer] : _semanticNodes)
            {
                peer->GetChildren();
            }
            RaiseStructureChangedEvent(AutomationStructureChangeType::ChildrenInvalidated, *this);
        }
        const auto updated = tree && before.tree && tree != before.tree;
        if (updated)
        {
            for (const auto& [id, peer] : _semanticNodes)
            {
                if (id != _semanticFocus)
                {
                    peer->RaiseChanges(*before.tree, *tree);
                }
            }
        }
        // While a key such as j is held down, the events about the field wait until the caret rests, and then
        // there's one of each. UI Automation clients that ask for the text in the meantime get the new one.
        const auto raiseFocused = [&]() {
            const auto from = _semanticHeldFrom ? std::exchange(_semanticHeldFrom, nullptr) : updated ? before.tree : nullptr;
            if (const auto peer = SemanticNode(_semanticFocus); peer && from && tree)
            {
                peer->RaiseChanges(*from, *tree);
            }
        };

        const auto say = [&](std::string text, const bool assertive) {
            if (!text.empty())
            {
                // Of a flood, the last few are enough.
                if (_semanticNews.size() == 4)
                {
                    _semanticNews.erase(_semanticNews.begin());
                }
                _semanticNews.push_back(std::move(text));
                _semanticNewsAssertive = _semanticNewsAssertive || assertive;
            }
        };
        // The renderer gives up on a frame after this many milliseconds, and nothing says so.
        _semanticSayIn = _semanticTree.waitsForFrame ? 100 : 0;

        if (_semanticNodes.empty())
        {
            _semanticLive.clear();
            _semanticActive.reset();
            _semanticMoves.clear();
            _semanticHeldFrom.reset();
            _updateSemanticFocus(0);
        }
        else
        {
            // The focus is the focused node, or the item that a list which keeps the focus says is
            // current (§7.10, §11.2).
            auto focus = tree->focus;
            const auto& focused = *tree->get(focus);
            const auto active = focused.active && _semanticNodes.contains(*focused.active) ? focused.active : std::nullopt;
            if (active && !focused.is_text_field())
            {
                focus = *active;
            }
            // Ticking an item often changes a count too, and opening something a status. A screen reader says
            // those first, unless they come a little later.
            if (updated && focus == _semanticFocus)
            {
                if (const auto was = before.tree->get(focus); was && (was->checked != tree->get(focus)->checked || was->expanded != tree->get(focus)->expanded))
                {
                    _semanticQuietUntil = std::max(_semanticQuietUntil, GetTickCount64() + 150);
                }
            }
            const auto focusNow = control->_focused ? focus : 0;
            if (focusNow != _semanticFocus || SemanticNode(focusNow) != _semanticFocusPeer)
            {
                raiseFocused(); // before the event about the focus
            }
            const auto focusBefore = _semanticFocus;
            _updateSemanticFocus(focusNow);
            if (_semanticFocus != focusBefore)
            {
                _semanticMoves.clear();
            }
            else
            {
                say(_takeMove(updated ? before.tree.get() : nullptr), false);
                if (!_semanticMoves.holds_events(GetTickCount64()))
                {
                    raiseFocused(); // before the announcement
                }
                else if (!_semanticHeldFrom)
                {
                    _semanticHeldFrom = before.tree;
                }
            }
            if (updated)
            {
                for (const auto& [id, peer] : _semanticNodes)
                {
                    peer->RaiseUnchecked(*before.tree, *tree);
                }
            }

            // Names come after the focus, so that a screen reader doesn't say the new name of something
            // that the user has just left. It does say that of what has the focus, but not all of fifty.
            const auto nameOf = [](const Tree& in, const Node& node) {
                return SemanticNodeAutomationPeer::NameOf(in, node).value_or("");
            };
            for (const auto& [id, peer] : _semanticNodes)
            {
                const auto was = updated && id != _semanticFocus ? before.tree->get(id) : nullptr;
                if (!was)
                {
                    continue;
                }
                const auto old = nameOf(*before.tree, *was);
                if (const auto name = nameOf(*tree, *tree->get(id)); name != old)
                {
                    peer->RaiseNameChange(old, name);
                }
            }
            if (const auto node = tree->get(_semanticFocus))
            {
                if (auto name = nameOf(*tree, *node); name != _semanticFocusName.text && _maySay(_semanticFocusName.pace))
                {
                    _semanticFocusPeer->RaiseNameChange(_semanticFocusName.text, name);
                    _semanticFocusName.text = std::move(name);
                }
            }

            // The focus stays in a text field while the user moves through a list they're filtering, so
            // they wouldn't hear the current item without this.
            if (active && focused.is_text_field())
            {
                std::string text;
                appendText(*tree, _semanticNodes, *tree->get(*active), text);
                if ((_semanticActive != active || _semanticActiveSaid.text != text) && _maySay(_semanticActiveSaid.pace))
                {
                    _semanticNewsItem = text;
                    _semanticActive = active;
                    _semanticActiveSaid.text = std::move(text);
                }
            }
            else
            {
                _semanticActive.reset();
            }

            // Live regions, in the order of reading. What's there when a program appears isn't news.
            std::unordered_map<uint32_t, Spoken> live;
            for (const auto id : order)
            {
                const auto& node = *tree->get(id);
                const auto liveness = node.liveness();
                if (liveness == Live::eOFF)
                {
                    continue;
                }
                const auto old = _semanticLive.find(id);
                const auto isNew = old == _semanticLive.end();
                auto& region = live[id];
                if (!isNew)
                {
                    region = old->second;
                }
                std::string text;
                appendText(*tree, _semanticNodes, node, text, true);
                // A screen reader says by itself what changes about what has the focus, other than text it can edit.
                const auto isHeard = id == _semanticFocus && !SemanticNodeAutomationPeer::HasText(node);
                if (isHeard || (isNew && first))
                {
                    region.text = std::move(text);
                }
                else if (const auto time = GetTickCount64(); text != region.text && !text.empty() && liveness != Live::eASSERTIVE && time < _semanticQuietUntil)
                {
                    const auto wait = _semanticQuietUntil - time;
                    _semanticSayIn = _semanticSayIn == 0 ? wait : std::min(_semanticSayIn, wait);
                }
                else if (text != region.text && (text.empty() || _maySay(region.pace)))
                {
                    say(text, liveness == Live::eASSERTIVE);
                    region.text = std::move(text);
                }
            }
            _semanticLive = std::move(live);
        }

        for (const auto& announcement : _semanticTree.announcements)
        {
            say(announcement.text, announcement.assertive);
        }
        _announceNews();

        // What had to wait is said by another refresh, with whatever is there by then.
        if (_semanticSayIn == 0)
        {
            _semanticSayTimer.Stop();
        }
        else
        {
            _semanticSayTimer.Interval(std::chrono::milliseconds{ _semanticSayIn });
            _semanticSayTimer.Tick([weakThis{ get_weak() }](auto&&, auto&&) {
                if (const auto self{ weakThis.get() })
                {
                    self->_semanticSayTimer.Stop();
                    self->RefreshSemanticTree();
                }
            });
            _semanticSayTimer.Start();
        }
    }
    CATCH_LOG()

    void TermControlAutomationPeer::_updateSemanticFocus(const uint32_t id)
    {
        // A node that got another role has another peer, which is news to a screen reader.
        auto peer = SemanticNode(id);
        const auto old = std::exchange(_semanticFocus, id);
        if (old == id && peer == _semanticFocusPeer)
        {
            return;
        }
        const auto leavesMenu = _semanticFocusPeer && _semanticFocusPeer->IsMenuItem() && !(peer && peer->IsMenuItem());
        _semanticFocusPeer = peer;
        _semanticFocusGap.moved(GetTickCount64(), leavesMenu);
        if (leavesMenu)
        {
            // Live regions are looked at again after the wait, so only what they say by then is said.
            _semanticQuietUntil = std::max(_semanticQuietUntil, _semanticFocusGap.until);
        }
        if (peer)
        {
            const auto& tree = *_semanticTree.tree;
            _semanticFocusName = { .text = SemanticNodeAutomationPeer::NameOf(tree, *tree.get(id)).value_or("") };
            peer->RaiseAutomationEvent(AutomationEvents::AutomationFocusChanged);
        }
        else if (const auto control{ _termControl.get() }; control && control->_focused)
        {
            RaiseAutomationEvent(AutomationEvents::AutomationFocusChanged);
        }
    }

    void TermControlAutomationPeer::HoldScreenText(const uint32_t milliseconds) noexcept
    {
        _screenTextHeldUntil.store(milliseconds ? GetTickCount64() + milliseconds : 0, std::memory_order_relaxed);
    }

    void TermControlAutomationPeer::CatchUpWithScreenText()
    {
        _screenTextTimer.Stop();
        if (_semanticTreeReplaces.load(std::memory_order_relaxed))
        {
            // The program described what it drew, so that isn't news.
            _screenTextMissed.store(false, std::memory_order_relaxed);
            _outputMissed.lock()->clear();
            return;
        }
        const auto until = _screenTextHeldUntil.load(std::memory_order_relaxed);
        if (const auto now = GetTickCount64(); now < until)
        {
            // A little later, for text that is being looked at just as the wait ends
            _screenTextTimer.Interval(std::chrono::milliseconds{ until - now + 20 });
            _screenTextTimer.Tick([weakThis{ get_weak() }](auto&&, auto&&) {
                if (const auto self{ weakThis.get() })
                {
                    self->CatchUpWithScreenText();
                }
            });
            _screenTextTimer.Start();
            return;
        }
        if (_screenTextMissed.exchange(false, std::memory_order_relaxed))
        {
            std::wstring output;
            _outputMissed.lock()->swap(output);
            SignalTextChanged();
            SignalCursorChanged();
            NotifyNewOutput(output);
        }
    }

    bool TermControlAutomationPeer::_screenTextIsQuiet() const noexcept
    {
        return _semanticTreeReplaces.load(std::memory_order_relaxed) || GetTickCount64() < _screenTextHeldUntil.load(std::memory_order_relaxed);
    }

    // Whether the screen's text has to stay quiet. If so, there may be something to catch up with.
    bool TermControlAutomationPeer::_missScreenText() noexcept
    {
        if (!_screenTextIsQuiet())
        {
            return false;
        }
        if (!_semanticTreeReplaces.load(std::memory_order_relaxed))
        {
            _screenTextMissed.store(true, std::memory_order_relaxed);
        }
        return true;
    }

    // Whether it's time to say something again. If it isn't, there will be another refresh when it is.
    bool TermControlAutomationPeer::_maySay(::Microsoft::Console::Osc508::Pace& pace)
    {
        const auto now = GetTickCount64();
        if (const auto wait = pace.wait(now, _semanticKeyAt))
        {
            _semanticSayIn = _semanticSayIn ? std::min(_semanticSayIn, wait) : wait;
            return false;
        }
        pace.said_at = now;
        return true;
    }

    // What's at the caret now, if a key such as j moved it there and it's time to say so. Screen readers read
    // that by themselves after the arrow keys, but not after a letter, which they take for typing.
    // - before: the tree before this one, or nullptr if it's still the same
    std::string TermControlAutomationPeer::_takeMove(const ::Microsoft::Console::Osc508::Tree* before)
    {
        const auto node = _semanticTree.tree->get(_semanticFocus);
        if (!node || !SemanticNodeAutomationPeer::HasText(*node))
        {
            _semanticMoves.clear();
            return {};
        }
        const auto now = GetTickCount64();
        if (const auto was = before ? before->get(_semanticFocus) : nullptr)
        {
            _semanticMoves.changed(*was, *node, now);
        }
        const auto wait = _semanticMoves.wait(now);
        if (!wait)
        {
            return {};
        }
        if (*wait)
        {
            _semanticSayIn = _semanticSayIn ? std::min(_semanticSayIn, *wait) : *wait;
            return {};
        }
        const auto said = _semanticMoves.take(*node, now);
        if (!said)
        {
            return {};
        }
        if (said->text.find_first_not_of(" \t\r") != std::string::npos)
        {
            return said->text;
        }
        const auto isSpace = said->move == ::Microsoft::Console::Osc508::Move::eCHARACTER && said->text == " ";
        return to_string(isSpace ? RS_(L"CaretOnSpace") : RS_(L"CaretOnBlank"));
    }

    // Only the terminal in use gets to speak. It speaks through the node with the focus, or something else
    // that's part of it, because NVDA ignores notifications from a terminal other than for its text.
    void TermControlAutomationPeer::_announceNews()
    {
        const auto control{ _termControl.get() };
        if (!control || !control->_focused)
        {
            _semanticNewsItem.clear();
            _semanticNews.clear();
        }
        if (_semanticNewsItem.empty() && _semanticNews.empty())
        {
            _semanticNewsAssertive = false;
            return;
        }

        // Everything goes in one notification, and not right after another. Of several at the same moment, UI
        // Automation only passes on the first to clients that have it coalesce events, as NVDA does.
        // What comes along with a new focus is held back too.
        const auto now = GetTickCount64();
        if (const auto wait = std::max(_semanticNewsPace.wait(now, now), _semanticFocusGap.wait(now)))
        {
            _semanticSayIn = _semanticSayIn ? std::min(_semanticSayIn, wait) : wait;
            return;
        }
        _semanticNewsPace.said_at = now;

        // NVDA reads a text field's line again after an arrow key, in case the caret moved to another. When the
        // key was for the list, this cuts that short. After typing, it would cut off the echo of the key.
        const auto interrupts = !_semanticNewsItem.empty() && _semanticKeyMoves;
        auto text = std::exchange(_semanticNewsItem, {});
        for (const auto& news : std::exchange(_semanticNews, {}))
        {
            text += (text.empty() ? "" : ", ") + news;
        }
        const auto assertive = std::exchange(_semanticNewsAssertive, false);

        auto speaker = SemanticNode(_semanticFocus);
        if (!speaker)
        {
            if (!_semanticSpeaker)
            {
                // It has to be in the control view. If it isn't, clients are told that the event comes from the
                // nearest element that is, which is the terminal.
                ::Microsoft::Console::Osc508::Node status;
                status.role = "status";
                _semanticSpeaker = winrt::make_self<SemanticNodeAutomationPeer>(get_weak(), status);
            }
            GetChildren(); // or XAML doesn't know that it's part of the terminal
            speaker = _semanticSpeaker;
        }
        using Processing = AutomationNotificationProcessing;
        AutomationPeer{ *speaker }.RaiseNotificationEvent(AutomationNotificationKind::Other,
                                                       interrupts ? (assertive ? Processing::ImportantMostRecent : Processing::MostRecent) :
                                                                    (assertive ? Processing::ImportantAll : Processing::All),
                                                       to_hstring(text),
                                                       L"SemanticTreeAnnouncement");
    }
#pragma endregion
}

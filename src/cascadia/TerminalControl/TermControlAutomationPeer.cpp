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

    void TermControlAutomationPeer::RecordKeyEvent(const WORD vkey)
    {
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
    }

    // Method Description:
    // - Signals the ui automation client that the terminal's selection has changed and should be updated
    // Arguments:
    // - <none>
    // Return Value:
    // - <none>
    void TermControlAutomationPeer::SignalSelectionChanged()
    {
        if (_semanticTreeReplaces.load(std::memory_order_relaxed))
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
        if (_semanticTreeReplaces.load(std::memory_order_relaxed))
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
        if (_semanticTreeReplaces.load(std::memory_order_relaxed))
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
        if (_semanticTreeReplaces.load(std::memory_order_relaxed))
        {
            _keyEvents.lock()->clear();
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
            if (auto strongThis{ weakThis.get() })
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
    // - Where a node is on the screen: its own bounds, or else what its children cover, or else all of
    //   the terminal. Bounds are in cells, from the top left of the program's region.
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

        std::optional<Windows::Foundation::Rect> result;
        std::vector<uint32_t> todo{ id };
        while (!todo.empty())
        {
            const auto node = tree->get(todo.back());
            todo.pop_back();
            if (!node || !_semanticNodes.contains(node->id))
            {
                continue;
            }
            if (!node->bounds)
            {
                todo.insert(todo.end(), node->children.begin(), node->children.end());
                continue;
            }
            const auto col = static_cast<float>((*node->bounds)[0]);
            const auto row = static_cast<float>((*node->bounds)[1]);
            const auto cols = static_cast<float>((*node->bounds)[2]);
            const auto rows = static_cast<float>((*node->bounds)[3]);
            const auto x0 = std::clamp(left + col * cell.Width, whole.X, whole.X + whole.Width);
            const auto y0 = std::clamp(top + row * cell.Height, whole.Y, whole.Y + whole.Height);
            const auto x1 = std::clamp(left + (col + cols) * cell.Width, whole.X, whole.X + whole.Width);
            const auto y1 = std::clamp(top + (row + rows) * cell.Height, whole.Y, whole.Y + whole.Height);
            const Windows::Foundation::Rect rect{ x0, y0, x1 - x0, y1 - y0 };
            result = result ? winrt::Windows::UI::Xaml::RectHelper::Union(*result, rect) : rect;
        }
        return result.value_or(whole);
    }

    // What a node and everything shown below it says.
    static void appendText(const ::Microsoft::Console::Osc508::Tree& tree, const auto& shown, const ::Microsoft::Console::Osc508::Node& node, std::string& out)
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
            if (shown.contains(id))
            {
                appendText(tree, shown, *tree.get(id), out);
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

        const auto before = std::exchange(_semanticTree, control->_core->TakeSemanticTree());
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

        // The nodes that are shown: reachable, and not hidden.
        std::unordered_map<uint32_t, winrt::com_ptr<SemanticNodeAutomationPeer>> nodes;
        std::unordered_map<uint32_t, uint32_t> parents;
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
                if (node.hidden)
                {
                    continue;
                }
                auto peer = SemanticNode(node.id);
                if (!peer || peer->Role() != node.role)
                {
                    peer = winrt::make_self<SemanticNodeAutomationPeer>(get_weak(), node);
                }
                nodes.emplace(node.id, std::move(peer));
                todo.insert(todo.end(), node.children.begin(), node.children.end());
            }
        }

        const auto structureChanged = [&]() {
            if (nodes != _semanticNodes)
            {
                return true;
            }
            return std::ranges::any_of(nodes, [&](const auto& item) {
                return tree->get(item.first)->children != before.tree->get(item.first)->children;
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
        if (tree && before.tree && tree != before.tree)
        {
            for (const auto& [id, peer] : _semanticNodes)
            {
                peer->RaiseChanges(*before.tree, *tree);
            }
        }

        if (_semanticNodes.empty())
        {
            _semanticLive.clear();
            _semanticActiveSaid.reset();
            _updateSemanticFocus(0);
        }
        else
        {
            // The focus is the focused node, or the item that a list which keeps the focus says is
            // current. If it's hidden, it's the nearest node around it that isn't (§7.10, §11.2).
            auto focus = tree->focus;
            const auto usable = _semanticNodes.contains(focus);
            while (focus != tree->root && !_semanticNodes.contains(focus))
            {
                focus = _semanticParents.at(focus);
            }
            const auto& focused = *tree->get(focus);
            const auto active = usable && focused.active && _semanticNodes.contains(*focused.active) ? focused.active : std::nullopt;
            if (active && !focused.is_text_field())
            {
                focus = *active;
            }
            _updateSemanticFocus(control->_focused ? focus : 0);

            // The focus stays in a text field while the user moves through a list they're filtering, so
            // they wouldn't hear the current item without this.
            if (active && focused.is_text_field())
            {
                std::string text;
                appendText(*tree, _semanticNodes, *tree->get(*active), text);
                auto said = std::pair{ *active, std::move(text) };
                if (_semanticActiveSaid != said)
                {
                    _announce(said.second, false);
                    _semanticActiveSaid = std::move(said);
                }
            }
            else
            {
                _semanticActiveSaid.reset();
            }

            // Live regions. What's there when a program appears isn't news, unless it's an alert.
            std::unordered_map<uint32_t, std::string> live;
            for (const auto& [id, peer] : _semanticNodes)
            {
                const auto& node = *tree->get(id);
                const auto liveness = node.liveness();
                if (liveness == Live::eOFF)
                {
                    continue;
                }
                auto& text = live[id];
                appendText(*tree, _semanticNodes, node, text);
                const auto old = _semanticLive.find(id);
                if (old != _semanticLive.end() ? old->second != text : !first || liveness == Live::eASSERTIVE)
                {
                    _announce(text, liveness == Live::eASSERTIVE);
                }
            }
            _semanticLive = std::move(live);
        }

        for (const auto& announcement : _semanticTree.announcements)
        {
            _announce(announcement.text, announcement.assertive);
        }
    }
    CATCH_LOG()

    void TermControlAutomationPeer::_updateSemanticFocus(const uint32_t id)
    {
        if (const auto old = std::exchange(_semanticFocus, id); old == id)
        {
            return;
        }
        if (const auto peer = SemanticNode(id))
        {
            peer->RaiseAutomationEvent(AutomationEvents::AutomationFocusChanged);
        }
        else if (const auto control{ _termControl.get() }; control && control->_focused)
        {
            RaiseAutomationEvent(AutomationEvents::AutomationFocusChanged);
        }
    }

    // Only the terminal in use gets to speak. It speaks through the node with the focus, because NVDA has
    // its own handling for notifications from a terminal.
    void TermControlAutomationPeer::_announce(const std::string_view text, const bool assertive)
    {
        const auto control{ _termControl.get() };
        if (!control || !control->_focused || text.empty())
        {
            return;
        }
        AutomationPeer speaker = *this;
        if (const auto peer = SemanticNode(_semanticFocus))
        {
            speaker = *peer;
        }
        speaker.RaiseNotificationEvent(AutomationNotificationKind::Other,
                                       assertive ? AutomationNotificationProcessing::ImportantAll : AutomationNotificationProcessing::All,
                                       to_hstring(text),
                                       L"SemanticTreeAnnouncement");
    }
#pragma endregion
}

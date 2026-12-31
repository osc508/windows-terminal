// Copyright (c) 2026 Henry Catalini Smith.
// Licensed under the MIT license.

/* Numbers as text, for elements whose number is also their value. Nothing here knows about Windows. */

#pragma once

#include "Osc508.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

namespace Microsoft::Console::Osc508
{
    /* 7 rather than 7.000000 and 0.3 rather than 0.30000000000000004, in any language: 15 digits, without the
     * zeros at the end. */
    inline std::string plain_number(double const number)
    {
        if (number == 0 || !std::isfinite(number))
            return "0";
        auto const decimals = std::clamp(14 - static_cast<int>(std::floor(std::log10(std::abs(number)))), 0, 330);
        // The largest number has 309 digits before the point.
        std::array<char, 700> buffer;
        auto const [end, error] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), number, std::chars_format::fixed, decimals);
        if (error != std::errc{})
            return "0";
        auto text = std::string{ buffer.data(), end };
        if (decimals > 0)
        {
            text.erase(text.find_last_not_of('0') + 1);
            if (text.ends_with('.'))
                text.pop_back();
        }
        return text;
    }

    /* The other way around. Nothing if there's anything else in the text. */
    inline std::optional<double> parse_number(std::string_view const text)
    {
        auto number = 0.0;
        auto const end = text.data() + text.size();
        auto const [rest, error] = std::from_chars(text.data(), end, number);
        return error == std::errc{} && rest == end && std::isfinite(number) ? std::optional{ number } : std::nullopt;
    }

    /* Whether its number is its value in text too. JAWS doesn't say the number of these otherwise. It does for
     * a slider or a progress bar. */
    inline bool is_number_in_field(Node const& node) noexcept
    {
        return (node.role == "spinbutton" || node.role == "separator" || node.role == "scrollbar") && node.num;
    }

    /* What the value is in words. A spin button, splitter or scroll bar has a number, so without words of its own
     * it's the number. */
    inline std::optional<std::string> value_text(Node const& node)
    {
        return !node.value && is_number_in_field(node) ? plain_number(*node.num) : node.value;
    }

} // namespace Microsoft::Console::Osc508

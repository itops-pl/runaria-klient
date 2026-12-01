/*
 * Copyright (c) 2010-2026 OTClient <https://github.com/edubart/otclient>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include "string.h"
#include "exception.h"
#include "types.h"

#ifndef USE_PRECOMPILED_HEADERS
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <ctime>
#include <iterator>
#include <ranges>
#endif

#include <utf8cpp/utf8.h>

#ifdef _MSC_VER
#pragma warning(disable:4267) // '?' : conversion from 'A' to 'B', possible loss of data
#endif

namespace stdext
{
    class string_error : public exception
    {
    public:
        using exception::exception;
    };

    [[nodiscard]] std::string resolve_path(std::string_view filePath, std::string_view sourcePath) {
        if (filePath.starts_with("/"))
            return std::string(filePath);

        auto slashPos = sourcePath.find_last_of('/');
        if (slashPos == std::string::npos)
            throw string_error("Invalid source path '" + std::string(sourcePath) + "' for file '" + std::string(filePath) + "'");

        return std::string(sourcePath.substr(0, slashPos + 1)) + std::string(filePath);
    }

    [[nodiscard]] std::string date_time_string(const char* format) {
        std::time_t tnow = std::time(nullptr);
        std::tm ts{};

        // Platform-specific time handling
#ifdef _WIN32
        localtime_s(&ts, &tnow);
#else
        localtime_r(&tnow, &ts);
#endif

        std::string date(128, '\0');
        const auto length = std::strftime(date.data(), date.size(), format, &ts);
        if (length == 0)
            throw string_error("Failed to format date-time string");

        date.resize(length);
        return date;
    }

    [[nodiscard]] std::string dec_to_hex(uint64_t num) {
        char buffer[17];
        auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer) - 1, num, 16);
        *ptr = '\0';
        return std::string(buffer);
    }

    [[nodiscard]] uint64_t hex_to_dec(std::string_view str) {
        uint64_t num = 0;
        auto [ptr, ec] = std::from_chars(str.data(), str.data() + str.size(), num, 16);
        if (ec != std::errc())
            throw string_error("Invalid hexadecimal input");
        return num;
    }

    [[nodiscard]] bool is_valid_utf8(std::string_view src) {
        return utf8::is_valid(src.begin(), src.end());
    }

    [[nodiscard]] std::string utf8_to_latin1(std::string_view src) {
        std::string out;
        out.reserve(src.size());

        try {
            auto it = src.begin();
            const auto end = src.end();

            while (it != end) {
                const uint32_t codepoint = utf8::next(it, end);

                if (codepoint <= 0xFF) {
                    if ((codepoint >= 32 && codepoint < 128) || codepoint == 0x0d || codepoint == 0x0a || codepoint == 0x09 || codepoint >= 0xA0)
                        out += static_cast<char>(codepoint);
                }
            }
        } catch (const utf8::exception&) {
            return "";
        }

        return out;
    }

    namespace {
        constexpr uint32_t CP1250_HIGH[128] = {
        0x20AC, 0x0000, 0x201A, 0x0000, 0x201E, 0x2026, 0x2020, 0x2021,
        0x0000, 0x2030, 0x0160, 0x2039, 0x015A, 0x0164, 0x017D, 0x0179,
        0x0000, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x0000, 0x2122, 0x0161, 0x203A, 0x015B, 0x0165, 0x017E, 0x017A,
        0x00A0, 0x02C7, 0x02D8, 0x0141, 0x00A4, 0x0104, 0x00A6, 0x00A7,
        0x00A8, 0x00A9, 0x015E, 0x00AB, 0x00AC, 0x00AD, 0x00AE, 0x017B,
        0x00B0, 0x00B1, 0x02DB, 0x0142, 0x00B4, 0x00B5, 0x00B6, 0x00B7,
        0x00B8, 0x0105, 0x015F, 0x00BB, 0x013D, 0x02DD, 0x013E, 0x017C,
        0x0154, 0x00C1, 0x00C2, 0x0102, 0x00C4, 0x0139, 0x0106, 0x00C7,
        0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E,
        0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7,
        0x0158, 0x016E, 0x00DA, 0x0170, 0x00DC, 0x00DD, 0x0162, 0x00DF,
        0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7,
        0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F,
        0x0111, 0x0144, 0x0148, 0x00F3, 0x00F4, 0x0151, 0x00F6, 0x00F7,
        0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
        };
    }

    uint32_t cp1250_to_unicode(const uint8_t c)
    {
        return c < 0x80 ? c : CP1250_HIGH[c - 0x80];
    }

    bool utf8_to_cp1250(std::string_view src, std::string& out)
    {
        if (std::ranges::none_of(src, [](const char c) { return static_cast<uint8_t>(c) >= 0x80; }))
            return false;
        if (!utf8::is_valid(src.begin(), src.end()))
            return false;

        std::string result;
        result.reserve(src.size());
        size_t multibyte = 0;
        size_t unmapped = 0;
        try {
            auto it = src.begin();
            const auto end = src.end();
            while (it != end) {
                const uint32_t codepoint = utf8::next(it, end);
                if (codepoint < 0x80) {
                    result += static_cast<char>(codepoint);
                    continue;
                }
                ++multibyte;
                int found = -1;
                for (int i = 0; i < 128; ++i) {
                    if (CP1250_HIGH[i] == codepoint) {
                        found = i;
                        break;
                    }
                }
                if (found < 0) {
                    ++unmapped;
                    result += '?';
                } else {
                    result += static_cast<char>(0x80 + found);
                }
            }
        } catch (const utf8::exception&) {
            return false;
        }

        // nic się nie dało zamienić: to raczej tekst już w cp1250, który przypadkiem wygląda jak UTF-8
        if (multibyte > 0 && unmapped == multibyte)
            return false;

        out = std::move(result);
        return true;
    }

    void ensure_cp1250(std::string& text)
    {
        std::string converted;
        if (utf8_to_cp1250(text, converted))
            text = std::move(converted);
    }

    void cp1250_toupper(std::string& text)
    {
        for (auto& ch : text) {
            const auto c = static_cast<uint8_t>(ch);
            if (c >= 'a' && c <= 'z')
                ch = static_cast<char>(c - 32);
            else if (c == 0x9A || c == 0x9C || c == 0x9D || c == 0x9E || c == 0x9F)
                ch = static_cast<char>(c - 0x10);
            else if (c == 0xB3)
                ch = static_cast<char>(0xA3);
            else if (c == 0xB9)
                ch = static_cast<char>(0xA5);
            else if (c == 0xBE)
                ch = static_cast<char>(0xBC);
            else if (c == 0xBF)
                ch = static_cast<char>(0xAF);
            else if (c >= 0xE0 && c != 0xF7 && c != 0xFF)
                ch = static_cast<char>(c - 0x20);
        }
    }

    [[nodiscard]] std::string latin1_to_utf8(std::string_view src) {
        std::string out;
        out.reserve(src.size() * 2);

        try {
            for (const unsigned char c : src)
                utf8::append(static_cast<uint32_t>(c), std::back_inserter(out));
        } catch (const utf8::exception&) {
            return "";
        }

        return out;
    }

#ifdef WIN32
    std::wstring utf8_to_utf16(const std::string_view src)
    {
        std::wstring out;

        try {
            utf8::utf8to16(src.begin(), src.end(), std::back_inserter(out));
        } catch (const utf8::exception&) {
            return L"";
        }

        return out;
    }

    std::string utf16_to_utf8(const std::wstring_view src)
    {
        std::string out;

        try {
            utf8::utf16to8(src.begin(), src.end(), std::back_inserter(out));
        } catch (const utf8::exception&) {
            return "";
        }

        return out;
    }

    std::wstring latin1_to_utf16(const std::string_view src) { return utf8_to_utf16(latin1_to_utf8(src)); }

    std::string utf16_to_latin1(const std::wstring_view src) { return utf8_to_latin1(utf16_to_utf8(src)); }
#endif

    void tolower(std::string& str) { std::ranges::transform(str, str.begin(), ::tolower); }

    void toupper(std::string& str) { std::ranges::transform(str, str.begin(), ::toupper); }

    void ltrim(std::string& s) { s.erase(s.begin(), std::ranges::find_if(s, [](unsigned char ch) { return !std::isspace(ch); })); }

    void rtrim(std::string& s) { s.erase(std::ranges::find_if(s | std::views::reverse, [](unsigned char ch) { return !std::isspace(ch); }).base(), s.end()); }

    void trim(std::string& s) { ltrim(s); rtrim(s); }

    void trimSpacesAndNewlines(std::string& s) {
        if (s.empty()) return;

        const unsigned char* data = reinterpret_cast<const unsigned char*>(s.data());
        size_t start = 0;
        size_t end = s.size();

        while (start < end && std::isspace(data[start]))
            ++start;

        while (end > start && std::isspace(data[end - 1]))
            --end;

        if (start > 0 || end < s.size()) {
            const size_t newSize = end - start;
            if (start > 0)
                s.erase(0, start);
            if (newSize < s.size())
                s.resize(newSize);
        }
    }

    void ucwords(std::string& str) {
        bool capitalize = true;
        for (char& c : str) {
            if (std::isspace(static_cast<unsigned char>(c)))
                capitalize = true;
            else if (capitalize) {
                c = std::toupper(static_cast<unsigned char>(c));
                capitalize = false;
            }
        }
    }

    void replace_all(std::string& str, std::string_view search, std::string_view replacement) {
        size_t pos = 0;
        while ((pos = str.find(search, pos)) != std::string::npos) {
            str.replace(pos, search.length(), replacement);
            pos += replacement.length();
        }
    }

    std::string join(const std::vector<std::string>& vec, const std::string& sep) {
        if (vec.empty()) return {};

        size_t total_size = (vec.size() - 1) * sep.size();
        for (const auto& s : vec) total_size += s.size();

        std::string result;
        result.reserve(total_size);

        for (size_t i = 0; i < vec.size(); ++i) {
            if (i > 0) result += sep;
            result += vec[i];
        }
        return result;
    }

    void eraseWhiteSpace(std::string& str) { std::erase_if(str, isspace); }

    [[nodiscard]] std::vector<std::string> split(std::string_view str, std::string_view separators) {
        std::vector<std::string> result;

        const char* begin = str.data();
        const char* end = begin + str.size();
        const char* p = begin;

        while (p < end) {
            const char* token_start = p;

            while (p < end && separators.find(*p) == std::string_view::npos) {
                ++p;
            }

            if (p > token_start) {
                result.emplace_back(token_start, p - token_start);
            }

            while (p < end && separators.find(*p) != std::string_view::npos) {
                ++p;
            }
        }

        return result;
    }

    long long to_number(std::string_view s) {
        const char* p = s.data();
        const char* end = p + s.size();

        long long num = 0;
        bool found = false;
        bool negative = false;
        int frac = 0;
        bool hasFrac = false;

        while (p < end) {
            unsigned char c = static_cast<unsigned char>(*p++);
            if (!found && c == '-') {
                negative = true;
            } else if (c >= '0' && c <= '9') {
                found = true;
                if (!hasFrac) {
                    num = num * 10 + (c - '0');
                } else {
                    if (frac == 0) frac = c - '0';
                }
            } else if (c == '.') {
                hasFrac = true;
            }
        }

        if (!found) return 0;

        if (hasFrac && frac >= 5) {
            num += 1;
        }

        return negative ? -num : num;
    }

    std::vector<long long> extractNumbers(std::string_view s) {
        std::vector<long long> out;
        out.reserve(s.size() / 3);

        const char* p = s.data();
        const char* end = p + s.size();

        long long val = 0;
        bool building = false;
        bool neg = false;

        while (p < end) {
            unsigned char c = static_cast<unsigned char>(*p);

            if (c >= '0' && c <= '9') {
                if (!building) { building = true; val = 0; }
                val = val * 10 + (c - '0');
            } else {
                if (building) {
                    out.emplace_back(neg ? -val : val);
                    building = false;
                    neg = false;
                    val = 0;
                } else {
                    neg = (c == '-');
                }
            }
            ++p;
        }

        if (building) out.emplace_back(neg ? -val : val);
        if (out.empty()) out.emplace_back(0);

        return out;
    }
}

#include <gtest/gtest.h>

#include <string>
#include <framework/stdext/string.h>

namespace {

    TEST(StringEncoding, Utf8Validation)
    {
        EXPECT_TRUE(stdext::is_valid_utf8("Hello World"));
        EXPECT_TRUE(stdext::is_valid_utf8(""));
        EXPECT_TRUE(stdext::is_valid_utf8("ASCII 123"));
        EXPECT_TRUE(stdext::is_valid_utf8("Café"));
        EXPECT_TRUE(stdext::is_valid_utf8("日本語"));
        EXPECT_TRUE(stdext::is_valid_utf8("🎉🎊"));

        EXPECT_FALSE(stdext::is_valid_utf8("\x80"));
        EXPECT_FALSE(stdext::is_valid_utf8("\xFF"));
        EXPECT_FALSE(stdext::is_valid_utf8("\xC0\x80"));
        EXPECT_FALSE(stdext::is_valid_utf8("\xF5\x80\x80\x80"));
        EXPECT_FALSE(stdext::is_valid_utf8("\xC2"));
        EXPECT_FALSE(stdext::is_valid_utf8("\xED\xA0\x80"));
    }

    TEST(StringEncoding, Utf8ToLatin1)
    {
        EXPECT_EQ(stdext::utf8_to_latin1("Hello"), "Hello");
        EXPECT_EQ(stdext::utf8_to_latin1("123"), "123");
        EXPECT_EQ(stdext::utf8_to_latin1("\t\r\n"), "\t\r\n");

        EXPECT_EQ(stdext::utf8_to_latin1("Café"), "Caf\xE9");
        EXPECT_EQ(stdext::utf8_to_latin1("Über"), "\xDC""ber");
        EXPECT_EQ(stdext::utf8_to_latin1("naïve"), "na\xEF""ve");

        EXPECT_EQ(stdext::utf8_to_latin1("Hello 世界"), "Hello ");
        EXPECT_EQ(stdext::utf8_to_latin1("🎉"), "");

        EXPECT_EQ(stdext::utf8_to_latin1("\xFF\xFE"), "");
        EXPECT_EQ(stdext::utf8_to_latin1("\xC0\x80"), "");

        EXPECT_EQ(stdext::utf8_to_latin1("\x01\x02\x03"), "");
        EXPECT_EQ(stdext::utf8_to_latin1("\x1F"), "");
        EXPECT_EQ(stdext::utf8_to_latin1("\x80\x90\x9F"), "");

        EXPECT_EQ(stdext::utf8_to_latin1(""), "");
        EXPECT_EQ(stdext::utf8_to_latin1(std::string("\x00", 1)), "");

        EXPECT_EQ(stdext::utf8_to_latin1(std::string("\xC2\xA0")), "\xA0");
        EXPECT_EQ(stdext::utf8_to_latin1("ÿ"), "\xFF");   // U+00FF
    }

    TEST(StringEncoding, Latin1ToUtf8)
    {
        EXPECT_EQ(stdext::latin1_to_utf8("Hello"), "Hello");
        EXPECT_EQ(stdext::latin1_to_utf8("123"), "123");
        EXPECT_EQ(stdext::latin1_to_utf8("\t\r\n"), "\t\r\n");

        EXPECT_EQ(stdext::latin1_to_utf8("Caf\xE9"), "Café");
        EXPECT_EQ(stdext::latin1_to_utf8("\xDC""ber"), "Über");
        EXPECT_EQ(stdext::latin1_to_utf8("na\xEF""ve"), "naïve");

        std::string latin1All;
        latin1All.reserve(256);
        for (int i = 0; i < 256; ++i) {
            latin1All += static_cast<char>(i);
        }

        const auto utf8Result = stdext::latin1_to_utf8(latin1All);
        EXPECT_FALSE(utf8Result.empty());
        EXPECT_TRUE(stdext::is_valid_utf8(utf8Result));

        EXPECT_EQ(stdext::latin1_to_utf8(""), "");
        EXPECT_TRUE(stdext::is_valid_utf8(stdext::latin1_to_utf8(std::string("\x00", 1))));
    }

    TEST(StringEncoding, Roundtrip)
    {
        const std::string ascii = "Hello World 123!";
        EXPECT_EQ(stdext::latin1_to_utf8(stdext::utf8_to_latin1(ascii)), ascii);

        const std::string latin1 = "Caf\xE9 naïve";
        EXPECT_EQ(stdext::utf8_to_latin1(stdext::latin1_to_utf8(latin1)), latin1);

        EXPECT_EQ(stdext::utf8_to_latin1(stdext::latin1_to_utf8("")), "");
    }

#ifdef WIN32
    TEST(StringEncoding, Utf16Conversions)
    {
        EXPECT_EQ(stdext::utf8_to_utf16("Hello"), L"Hello");
        EXPECT_EQ(stdext::utf16_to_utf8(L"Hello"), "Hello");

        EXPECT_EQ(stdext::utf8_to_utf16("Café"), L"Café");
        EXPECT_EQ(stdext::utf16_to_utf8(L"Café"), "Café");

        EXPECT_EQ(stdext::utf8_to_utf16("🎉"), L"🎉");
        EXPECT_EQ(stdext::utf16_to_utf8(L"🎉"), "🎉");

        EXPECT_TRUE(stdext::utf8_to_utf16("\xFF\xFE").empty());

        const std::wstring invalidSurrogate = L"\xD800";
        EXPECT_TRUE(stdext::utf16_to_utf8(invalidSurrogate).empty());

        EXPECT_EQ(stdext::latin1_to_utf16("Caf\xE9"), L"Café");
        EXPECT_EQ(stdext::utf16_to_latin1(L"Café"), "Caf\xE9");

        EXPECT_EQ(stdext::utf8_to_utf16(""), L"");
        EXPECT_EQ(stdext::utf16_to_utf8(L""), "");
    }
#endif

    // Runaria: polskie znaki rysowane czcionkami w układzie Windows-1250
    TEST(StringEncoding, Utf8ToCp1250Polish)
    {
        std::string out;
        ASSERT_TRUE(stdext::utf8_to_cp1250("B\xC5\x82\xC4\x85""d", out)); // "Błąd"
        EXPECT_EQ(out, "B\xB3\xB9""d");
        ASSERT_TRUE(stdext::utf8_to_cp1250("\xC5\xBB\xC3\x93\xC5\x81\xC4\x86", out)); // "ŻÓŁĆ"
        EXPECT_EQ(out, "\xAF\xD3\xA3\xC6");
    }

    TEST(StringEncoding, Utf8ToCp1250KeepsAsciiAndCp1250)
    {
        std::string out = "unchanged";
        EXPECT_FALSE(stdext::utf8_to_cp1250("plain ascii", out));
        EXPECT_EQ(out, "unchanged");
        // tekst już w cp1250 ("WSPÓŁ") wygląda jak poprawny UTF-8, ale nie daje znaków z cp1250
        EXPECT_FALSE(stdext::utf8_to_cp1250("WSP\xD3\xA3", out));
        EXPECT_FALSE(stdext::utf8_to_cp1250("\xB3\xB9", out));
    }

    TEST(StringEncoding, Cp1250ToUpperPolish)
    {
        std::string text = "\xB3\xB9\xBF\x9C\x9F\xE6\xEA\xF1\xF3" "abc"; // łążśźćęńó
        stdext::cp1250_toupper(text);
        EXPECT_EQ(text, "\xA3\xA5\xAF\x8C\x8F\xC6\xCA\xD1\xD3""ABC");
    }

    TEST(StringEncoding, Cp1250ToUnicode)
    {
        EXPECT_EQ(stdext::cp1250_to_unicode(0xB9), 0x0105u);
        EXPECT_EQ(stdext::cp1250_to_unicode('A'), static_cast<uint32_t>('A'));
        EXPECT_EQ(stdext::cp1250_to_unicode(0x81), 0u);
    }
}

#include "Translation.h"
#include "EmbeddedText.h"
#include "NativeText.h"
#include <array>
#include <cstdio>

namespace Fixture
{
    struct Language
    {
        unsigned reserved = 0;
        const char* text = nullptr;
        unsigned* offsets = nullptr;
    };

    Language* overrideTable = nullptr;
    Language* baseTable = nullptr;
    std::array<const char*, 0x600> builtin{};
}

namespace Hooks
{
    BYTE* address(DWORD rva)
    {
        if (rva == 0x3a0ee0)
            return reinterpret_cast<BYTE*>(&Fixture::overrideTable);
        if (rva == 0x3a0edc)
            return reinterpret_cast<BYTE*>(&Fixture::baseTable);
        if (rva == 0x297708)
            return reinterpret_cast<BYTE*>(Fixture::builtin.data());
        return nullptr;
    }
}

int main()
{
    unsigned failed = 0;
    auto check = [&](bool yes, const char* name) {
        if (!yes)
        {
            ++failed;
            std::printf("FAILED %s\n", name);
        }
    };
    {
        constexpr unsigned id = 0xe;
        std::array<unsigned, 0x600> offsets{};
        offsets[id] = 1;
        Fixture::Language base{0, "_Base language", offsets.data()};
        Fixture::Language override{0, "_Override language", offsets.data()};
        Fixture::builtin[id] = "Builtin";
        check(NativeText::get(id) == "Builtin", "native text falls back to builtin table");
        Fixture::baseTable = &base;
        check(NativeText::get(id) == "Base language", "base language overrides builtin text");
        Fixture::overrideTable = &override;
        const auto copied = NativeText::get(id);
        check(copied == "Override language", "selected override takes priority over base language");
        override.offsets = nullptr;
        check(NativeText::get(id) == "Base language" && copied == "Override language",
            "missing override falls back and existing text owns its copy");
        offsets[id] = 0;
        check(NativeText::get(id) == "Builtin", "missing language entry uses builtin text");
        Fixture::builtin[id] = nullptr;
        check(NativeText::get(id).empty() && NativeText::get(0x600).empty(),
            "missing and out-of-range text returns empty");
        const std::string oversized(1025, 'x');
        Fixture::builtin[id] = oversized.c_str();
        check(NativeText::get(id).empty(), "oversized native text is rejected");
        Fixture::overrideTable = Fixture::baseTable = nullptr;
        Fixture::builtin[id] = nullptr;
    }
    using namespace Translation;
    const auto bundled = parse(EmbeddedText::languages);
    check(bundled.size() == 9, "all shipped languages are embedded in the binary");
    const auto noExternal = withOverrides(bundled, parse(""));
    check(privateGame(noExternal, "Russian") == encode({"Приватная игра"}) &&
              privateGame(noExternal, "Russian", true) == encode({"Приватная"}),
        "missing external file retains full and compact Russian translations");
    check(privateGame(noExternal, "Portuguese") == "Jogo privado" &&
              privateGame(noExternal, "Portuguese", true) == "Privado",
        "Portuguese works without an external language file");
    const auto overridden = withOverrides(bundled, parse("[Russian]\nPrivateGame=Custom full\n"));
    check(privateGame(overridden, "Russian") == "Custom full" &&
              privateGame(overridden, "Russian", true) == encode({"Приватная"}),
        "optional external keys override individually without discarding bundled translations");
    const auto malformed =
        withOverrides(bundled, parse("[Russian]\nPrivateGame=😀\nPrivateGameCompact=😀\n"));
    check(privateGame(malformed, "Russian") == privateGame(noExternal, "Russian") &&
              privateGame(malformed, "Russian", true) == privateGame(noExternal, "Russian", true),
        "invalid external glyphs cannot replace bundled labels");
    check(privateGame(withOverrides(bundled, parse(std::string(65537, 'x'))), "Russian") ==
              privateGame(noExternal, "Russian"),
        "oversized optional file preserves bundled defaults");
    const auto file = parse(
        "\xef\xbb\xbf; UTF-8\r\n[Portuguese]\r\nCodePage=1252\r\nPrivateGame=Jogo privado\r\n"
        "[Russian]\nPrivateGame=Приватная игра\nCodePage=1251\n[English]\nPrivateGame=Private game\n");
    check(privateGame(file, "Portuguese") == "Jogo privado",
        "game language selects Portuguese irrespective of OS locale");
    check(privateGame(file, "RUSSIAN") == "\x89p\x9d\x98"
                                          "a\xa9\xa7"
                                          "a\xb4 \x9d\x99pa",
        "Russian UTF8 becomes W:A glyphs, not CP1251 mojibake");
    check(privateGame(file, "Unknown") == "Private game",
        "unknown custom language falls back to English");
    check(privateGame(parse("[English]\nPrivateGame=Custom label"), "Unknown") == "Custom label",
        "external English fallback is editable");
    const auto compact = parse(
        "[Russian]\nPrivateGame=Приватная игра\nPrivateGameCompact=Приватная\n[English]\nPrivateGame=Private game\nPrivateGameCompact=Private\n");
    check(privateGame(compact, "Russian", true) == encode({"Приватная"}),
        "small Russian button uses native glyph compact label");
    check(privateGame(compact, "English", true) == "Private" &&
              privateGame(compact, "English") == "Private game",
        "compact label does not replace full size text");
    check(privateGame(file, "Portuguese", true) == "Jogo privado",
        "older user catalog retains full translation when compact key is absent");
    check(privateGame(parse("[English]\nPrivateGame=Private game\nPrivateGameCompact=😀"),
              "Unknown", true) == "Private game",
        "invalid compact label falls back to valid full translation");
    check(encode({"Partie privée"}) == "Partie priv\xe9"
                                       "e",
        "Latin accented letters use game font bytes");
    check(encode({"ЁёĞğŞşİıŐőŰű"}) == "\xcb\xeb\xb9\xba\xbb\xbc\xbd\xbe\xb5\xb6\xb7\xb8",
        "native Cyrillic accents and Turkish/Hungarian glyphs");
    check(encode({"АаЕеОоРрСсХх"}) == "AaEeOoPpCcXx",
        "native Cyrillic lookalikes deliberately share Latin glyph bytes");
    check(privateGame(parse("[Russian]\nPrivateGame=😀\n[English]\nPrivateGame=Fallback"),
              "Russian") == "Fallback",
        "unsupported translation uses a readable fallback");
    check(encode({std::string("\xff")}).empty() && encode({"日本語"}).empty() &&
              encode({"😀"}).empty(),
        "invalid UTF8 or unsupported glyphs cannot corrupt the native label");
    check(encode({"bad\nlabel"}).empty(), "native label disallows control characters");
    check(parse(std::string(65537, 'x')).empty(), "external catalog size is bounded");
    for (const auto& pair : bundled)
    {
        check(!encode(pair.second).empty(), pair.first.c_str());
        check(!pair.second.compact.empty() && !privateGame(bundled, pair.first, true).empty(),
            "shipped compact label is readable");
    }
    return failed ? 1 : 0;
}

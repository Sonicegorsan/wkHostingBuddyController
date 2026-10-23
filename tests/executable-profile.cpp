#include "ExecutableProfile.h"
#include <cstdio>
#include <fstream>
#include <iterator>

namespace
{
    constexpr ExecutableProfile::Version version{MAKELONG(8, 3), MAKELONG(0, 1)};

    std::vector<BYTE> fixture(DWORD base = 0x400000)
    {
        std::vector<BYTE> bytes(0x2b0000);
        IMAGE_DOS_HEADER dos{};
        dos.e_magic = IMAGE_DOS_SIGNATURE;
        dos.e_lfanew = 0x80;
        memcpy(bytes.data(), &dos, sizeof(dos));
        IMAGE_NT_HEADERS32 nt{};
        nt.Signature = IMAGE_NT_SIGNATURE;
        nt.FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
        nt.FileHeader.NumberOfSections = 3;
        nt.FileHeader.SizeOfOptionalHeader = sizeof(nt.OptionalHeader);
        nt.FileHeader.Characteristics = IMAGE_FILE_EXECUTABLE_IMAGE;
        nt.OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
        nt.OptionalHeader.ImageBase = base;
        nt.OptionalHeader.SizeOfImage = 0x584000;
        memcpy(bytes.data() + dos.e_lfanew, &nt, sizeof(nt));
        IMAGE_SECTION_HEADER sections[3]{};
        const char* names[]{".text", ".rdata", ".data"};
        const DWORD rvas[]{0x1000, 0x21a000, 0x294000};
        const DWORD sizes[]{0x2184d3, 0x79477, 0x230158};
        const DWORD raw[]{0x219000, 0x7a000, 0x1c000};
        for (unsigned i = 0; i < 3; ++i)
        {
            memcpy(sections[i].Name, names[i], strlen(names[i]));
            sections[i].VirtualAddress = rvas[i];
            sections[i].Misc.VirtualSize = sizes[i];
            sections[i].SizeOfRawData = raw[i];
            sections[i].PointerToRawData = rvas[i];
            sections[i].Characteristics = IMAGE_SCN_MEM_READ | (i == 0      ? IMAGE_SCN_MEM_EXECUTE
                                                                   : i == 2 ? IMAGE_SCN_MEM_WRITE
                                                                            : 0);
        }
        memcpy(bytes.data() + dos.e_lfanew + sizeof(nt), sections, sizeof(sections));
        for (const auto& signature : ExecutableProfile::signatures)
        {
            auto block = signature.bytes;
            for (unsigned i = 0; i < block.size(); ++i)
                if (signature.pointerStarts & (uint32_t{1} << i))
                {
                    DWORD pointer = 0;
                    memcpy(&pointer, block.data() + i, sizeof(pointer));
                    pointer += base;
                    memcpy(block.data() + i, &pointer, sizeof(pointer));
                }
            for (unsigned i = 0; i < block.size(); ++i)
                if (!(signature.ignoredBytes & (uint32_t{1} << i)))
                    bytes[signature.rva + i] = block[i];
        }
        return bytes;
    }

    template <class T> void write(std::vector<BYTE>& bytes, size_t offset, T value)
    {
        memcpy(bytes.data() + offset, &value, sizeof(value));
    }
}

int main(int argc, char** argv)
{
    if (argc > 1)
    {
        // Offline compatibility probe: reads files, never loads or executes the game.
        for (int i = 1; i < argc; ++i)
        {
            std::ifstream stream(argv[i], std::ios::binary);
            if (!stream)
                return 2;
            std::vector<BYTE> bytes{std::istreambuf_iterator<char>(stream), {}};
            const int length = MultiByteToWideChar(CP_ACP, 0, argv[i], -1, nullptr, 0);
            if (length <= 0)
                return 2;
            std::vector<wchar_t> path(length);
            MultiByteToWideChar(CP_ACP, 0, argv[i], -1, path.data(), length);
            auto found = ExecutableProfile::fileVersion(path.data());
            const auto result = ExecutableProfile::check(bytes, found);
            std::printf("%s: version=%u.%u.%u.%u accepted=%d RVA=%08lx %s\n", argv[i],
                HIWORD(found.ms), LOWORD(found.ms), HIWORD(found.ls), LOWORD(found.ls),
                result.accepted, result.rva, result.reason);
            if (!result.accepted)
                return 1;
        }
        return 0;
    }
    unsigned failures = 0;
    const auto expect = [&](bool condition, const char* description) {
        if (!condition)
        {
            ++failures;
            std::printf("FAILED: %s\n", description);
        }
    };
    const auto original = fixture();
    const auto accepts = [&](const std::vector<BYTE>& bytes) {
        return ExecutableProfile::check(bytes, version).accepted;
    };
    expect(accepts(original), "complete 3.8.1 profile accepted");
    expect(accepts(fixture(0x650000)), "relocated image base and vtable operands accepted");
    auto bytes = original;
    write<DWORD>(bytes, 0x80 + 8, 0x12345678);       // PE timestamp.
    write<DWORD>(bytes, 0x80 + 24 + 64, 0x87654321); // Checksum.
    write<WORD>(bytes, 0x80 + 24 + 70, IMAGE_DLLCHARACTERISTICS_DYNAMIC_BASE);
    bytes[0x297702] = 0x7f;               // Observed distribution flag, outside HBC's data.
    bytes.insert(bytes.end(), 100, 0xab); // Overlay/certificate data.
    expect(accepts(bytes), "ASLR, timestamp, checksum, distribution flag and overlay may differ");
    bytes = original;
    bytes[0xbdbe0] ^= 1;
    auto result = ExecutableProfile::check(bytes, version);
    expect(
        !result.accepted && result.rva == 0xbdbe0, "wrong constructor signature reports its RVA");
    bytes = original;
    bytes[0x25c98c] ^= 1;
    expect(!accepts(bytes), "changed Go virtual slot rejected");
    expect(!ExecutableProfile::check(original, {MAKELONG(8, 3), 0}).accepted,
        "3.8.0 cannot reuse the 3.8.1 profile");
    expect(!ExecutableProfile::check(original, {}).accepted, "missing version rejected");
    bytes = original;
    write<WORD>(bytes, 0x80 + 4, IMAGE_FILE_MACHINE_AMD64);
    expect(!accepts(bytes), "x64 image rejected");
    bytes = original;
    write<WORD>(bytes, 0x80 + 22, IMAGE_FILE_EXECUTABLE_IMAGE | IMAGE_FILE_DLL);
    expect(!accepts(bytes), "DLL masquerading as EXE rejected");
    bytes = original;
    const size_t table = 0x80 + sizeof(IMAGE_NT_HEADERS32);
    write<DWORD>(bytes, table + 40 + 12, 0x21b000);
    expect(!accepts(bytes), "shifted rdata layout rejected");
    bytes = original;
    write<DWORD>(bytes, table + 8, 0x21a000);
    expect(!accepts(bytes), "overlapping sections rejected");
    bytes = original;
    write<DWORD>(bytes, table + 20, 0xfffffff0);
    expect(!accepts(bytes), "overflowing raw file offset rejected");
    bytes = original;
    write<LONG>(bytes, offsetof(IMAGE_DOS_HEADER, e_lfanew), -1);
    expect(!accepts(bytes), "negative PE offset rejected");
    bytes = original;
    bytes.resize(0x400);
    expect(!accepts(bytes), "truncated section data rejected");
    expect(!accepts({}), "empty executable rejected");
    return failures ? 1 : 0;
}

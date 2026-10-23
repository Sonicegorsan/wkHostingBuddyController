#pragma once
#include "ExecutableSignatures.h"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace ExecutableProfile
{
    struct Version
    {
        DWORD ms = 0, ls = 0;
    };

    inline Version fileVersion(const wchar_t* path)
    {
        DWORD ignored = 0;
        const DWORD size = GetFileVersionInfoSizeW(path, &ignored);
        if (!size || size > 1024 * 1024)
            return {};
        std::vector<BYTE> data(size);
        if (!GetFileVersionInfoW(path, 0, size, data.data()))
            return {};
        VS_FIXEDFILEINFO* info = nullptr;
        UINT length = 0;
        if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) ||
            length < sizeof(*info) || info->dwSignature != VS_FFI_SIGNATURE)
            return {};
        return {info->dwFileVersionMS, info->dwFileVersionLS};
    }

    struct Result
    {
        bool accepted;
        const char* reason;
        DWORD rva = 0;
    };

    class Image
    {
        const std::vector<BYTE>& bytes;

      public:
        IMAGE_NT_HEADERS32 nt{};
        std::vector<IMAGE_SECTION_HEADER> sections;

        explicit Image(const std::vector<BYTE>& bytes) : bytes(bytes) {}

        bool range(size_t offset, size_t length) const
        {
            return offset <= bytes.size() && length <= bytes.size() - offset;
        }

        bool parse()
        {
            IMAGE_DOS_HEADER dos{};
            if (!range(0, sizeof(dos)))
                return false;
            memcpy(&dos, bytes.data(), sizeof(dos));
            if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < sizeof(dos) ||
                !range(static_cast<size_t>(dos.e_lfanew), sizeof(nt)))
                return false;
            memcpy(&nt, bytes.data() + dos.e_lfanew, sizeof(nt));
            if (nt.Signature != IMAGE_NT_SIGNATURE ||
                nt.FileHeader.Machine != IMAGE_FILE_MACHINE_I386 ||
                nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR32_MAGIC ||
                nt.FileHeader.SizeOfOptionalHeader < sizeof(IMAGE_OPTIONAL_HEADER32) ||
                !nt.FileHeader.NumberOfSections || nt.FileHeader.NumberOfSections > 96 ||
                !(nt.FileHeader.Characteristics & IMAGE_FILE_EXECUTABLE_IMAGE) ||
                (nt.FileHeader.Characteristics & IMAGE_FILE_DLL))
                return false;
            const size_t table =
                static_cast<size_t>(dos.e_lfanew) + 24 + nt.FileHeader.SizeOfOptionalHeader;
            const size_t size = nt.FileHeader.NumberOfSections * sizeof(IMAGE_SECTION_HEADER);
            if (!range(table, size))
                return false;
            sections.resize(nt.FileHeader.NumberOfSections);
            memcpy(sections.data(), bytes.data() + table, size);
            for (size_t i = 0; i < sections.size(); ++i)
            {
                const auto& section = sections[i];
                const auto extent = std::max(section.Misc.VirtualSize, section.SizeOfRawData);
                if (!range(section.PointerToRawData, section.SizeOfRawData) ||
                    section.VirtualAddress > nt.OptionalHeader.SizeOfImage ||
                    extent > nt.OptionalHeader.SizeOfImage - section.VirtualAddress)
                    return false;
                for (size_t j = 0; j < i; ++j)
                {
                    const auto& other = sections[j];
                    const auto otherExtent = std::max(other.Misc.VirtualSize, other.SizeOfRawData);
                    if (section.VirtualAddress < other.VirtualAddress + otherExtent &&
                        other.VirtualAddress < section.VirtualAddress + extent)
                        return false;
                }
            }
            return true;
        }

        const BYTE* at(DWORD rva, size_t length) const
        {
            for (const auto& section : sections)
                if (rva >= section.VirtualAddress)
                {
                    const size_t offset = rva - section.VirtualAddress;
                    if (offset <= section.SizeOfRawData && length <= section.SizeOfRawData - offset)
                        return bytes.data() + section.PointerToRawData + offset;
                }
            return nullptr;
        }
    };

    inline Result check(const std::vector<BYTE>& bytes, Version version)
    {
        if (version.ms != MAKELONG(8, 3) || version.ls != MAKELONG(0, 1))
            return {false, "expected W:A file version 3.8.1.0"};
        Image image(bytes);
        if (!image.parse())
            return {false, "invalid x86 PE image"};

        struct Layout
        {
            const char* name;
            DWORD rva, size, flags;
        };

        constexpr Layout layout[]{
            {".text", 0x1000, 0x2184d3, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE},
            {".rdata", 0x21a000, 0x79477, IMAGE_SCN_MEM_READ},
            {".data", 0x294000, 0x230158, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE}};
        for (const auto& required : layout)
        {
            unsigned found = 0;
            for (const auto& section : image.sections)
                if (!memcmp(section.Name, required.name, strlen(required.name) + 1) &&
                    section.VirtualAddress == required.rva &&
                    section.Misc.VirtualSize >= required.size &&
                    (section.Characteristics & required.flags) == required.flags)
                    ++found;
            if (found != 1)
                return {false, "section layout differs from W:A 3.8.1", required.rva};
        }
        for (const auto& signature : signatures)
        {
            const auto* source = image.at(signature.rva, signature.bytes.size());
            if (!source)
                return {false, "signature RVA is not backed by file data", signature.rva};
            std::array<BYTE, 32> actual{};
            memcpy(actual.data(), source, actual.size());
            for (unsigned i = 0; i < actual.size(); ++i)
            {
                if (signature.pointerStarts & (uint32_t{1} << i))
                {
                    DWORD pointer = 0;
                    memcpy(&pointer, actual.data() + i, sizeof(pointer));
                    pointer -= image.nt.OptionalHeader.ImageBase;
                    memcpy(actual.data() + i, &pointer, sizeof(pointer));
                }
            }
            for (unsigned i = 0; i < actual.size(); ++i)
                if (!(signature.ignoredBytes & (uint32_t{1} << i)) &&
                    actual[i] != signature.bytes[i])
                    return {false, "native code/data signature mismatch", signature.rva + i};
        }
        return {true, "W:A 3.8.1 RVA signatures matched"};
    }
}

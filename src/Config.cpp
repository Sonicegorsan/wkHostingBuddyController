#include "Config.h"
#include "ExecutableProfile.h"
#include <wincrypt.h>
#include <cstdarg>
#include <cstdio>
#include <array>
#include <mutex>

namespace
{
    std::mutex logMutex;
    constexpr LONGLONG logLimit = 4 * 1024 * 1024;
}

namespace Config
{
    bool enabled = true, allowLive = true, autoEnable = true, optimisticUI = true;
    bool logToFile = false;
    std::string dir;

    void read(HMODULE module)
    {
        char path[MAX_PATH];
        GetModuleFileNameA(module, path, sizeof(path));
        dir = std::string(path).substr(0, std::string(path).find_last_of("\\/"));
        auto ini = dir + "\\wkHostingBuddyController.ini";
        enabled = GetPrivateProfileIntA("General", "EnableModule", 1, ini.c_str()) != 0;
        allowLive = GetPrivateProfileIntA("General", "AllowLive", 1, ini.c_str()) != 0;
        autoEnable = GetPrivateProfileIntA("General", "AutoEnable", 1, ini.c_str()) != 0;
        optimisticUI = GetPrivateProfileIntA("General", "OptimisticUI", 1, ini.c_str()) != 0;
        logToFile = GetPrivateProfileIntA("Debug", "LogToFile", 0, ini.c_str()) != 0;
    }

    bool nativeHostButtons()
    {
        return GetPrivateProfileIntA("General", "NativeHostButtons", 0,
                   (dir + "\\wkHostingBuddyController.ini").c_str()) != 0;
    }

    bool nativeSchemeSelector()
    {
        return GetPrivateProfileIntA("General", "NativeSchemeSelector", 1,
                   (dir + "\\wkHostingBuddyController.ini").c_str()) != 0;
    }

    std::string schemesDirectory()
    {
        char exe[MAX_PATH]{};
        GetModuleFileNameA(nullptr, exe, sizeof(exe));
        const auto fallback =
            std::string(exe).substr(0, std::string(exe).find_last_of("\\/")) + "\\User\\Schemes\\";
        char configured[MAX_PATH]{};
        GetPrivateProfileStringA("General", "SchemesDirectory", fallback.c_str(), configured,
            sizeof(configured), (dir + "\\wkHostingBuddyController.ini").c_str());
        std::string directory = configured;
        if (!directory.empty() && directory.back() != '\\' && directory.back() != '/')
            directory += '\\';
        return directory;
    }

    bool ensureDataDirectory()
    {
        const auto path = dir + "\\Data";
        if (CreateDirectoryA(path.c_str(), nullptr))
            return true;
        if (GetLastError() != ERROR_ALREADY_EXISTS)
            return false;
        const auto attributes = GetFileAttributesA(path.c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY);
    }

    void log(const char* format, ...)
    {
        if (!logToFile)
            return;
        char body[1024];
        va_list args;
        va_start(args, format);
        vsnprintf(body, sizeof(body), format, args);
        va_end(args);
        SYSTEMTIME now;
        GetLocalTime(&now);
        char line[1200];
        int size = snprintf(line, sizeof(line),
            "%04u-%02u-%02u %02u:%02u:%02u PID=%lu TID=%lu %s\r\n", now.wYear, now.wMonth, now.wDay,
            now.wHour, now.wMinute, now.wSecond, GetCurrentProcessId(), GetCurrentThreadId(), body);
        if (size <= 0 || size >= static_cast<int>(sizeof(line)))
            return;
        const std::lock_guard<std::mutex> lock(logMutex);
        if (!ensureDataDirectory())
            return;
        const auto path = dir + "\\Data\\hbc.log";
        const auto open = [&]() {
            return CreateFileA(path.c_str(), GENERIC_READ | FILE_APPEND_DATA,
                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_ALWAYS,
                FILE_ATTRIBUTE_NORMAL, nullptr);
        };
        HANDLE f = open();
        if (f == INVALID_HANDLE_VALUE)
            return;
        LARGE_INTEGER length{};
        if (!GetFileSizeEx(f, &length))
        {
            CloseHandle(f);
            return;
        }
        if (length.QuadPart + size > logLimit)
        {
            CloseHandle(f);
            if (!MoveFileExA(path.c_str(), (path + ".1").c_str(), MOVEFILE_REPLACE_EXISTING))
                return;
            f = open();
        }
        if (f != INVALID_HANDLE_VALUE)
        {
            DWORD written;
            WriteFile(f, line, size, &written, nullptr);
            CloseHandle(f);
        }
    }

    bool supportedExecutable()
    {
        wchar_t path[32768]{};
        const auto pathLength = GetModuleFileNameW(nullptr, path, std::size(path));
        if (!pathLength || pathLength >= std::size(path))
        {
            log("executable rejected: cannot read executable path");
            return false;
        }
        HANDLE f =
            CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f == INVALID_HANDLE_VALUE)
        {
            log("executable rejected: cannot open executable error=%lu", GetLastError());
            return false;
        }
        HCRYPTPROV provider = 0;
        HCRYPTHASH hash = 0;
        bool ok = CryptAcquireContextA(
                      &provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT) != 0;
        if (ok)
            ok = CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash) != 0;
        // The full-file hash is diagnostic only. Compatibility depends on the
        // version, section layout and the code/data used by HBC.
        std::vector<BYTE> executable;
        std::array<BYTE, 65536> buffer;
        DWORD count = 0;
        bool readOk = true;
        while (readOk)
        {
            if (!ReadFile(f, buffer.data(), buffer.size(), &count, nullptr))
            {
                readOk = false;
                break;
            }
            if (!count)
                break;
            if (executable.size() + count > 64 * 1024 * 1024)
            {
                readOk = false;
                break;
            }
            executable.insert(executable.end(), buffer.begin(), buffer.begin() + count);
            if (ok)
                ok = CryptHashData(hash, buffer.data(), count, 0) != 0;
        }
        BYTE bytes[32];
        DWORD length = 32;
        ok = ok && readOk;
        if (ok)
            ok = CryptGetHashParam(hash, HP_HASHVAL, bytes, &length, 0) != 0;
        char hex[65] = {};
        if (ok)
            for (unsigned i = 0; i < 32; i++)
                snprintf(hex + i * 2, 3, "%02x", bytes[i]);
        if (hash)
            CryptDestroyHash(hash);
        if (provider)
            CryptReleaseContext(provider, 0);
        const auto version = ExecutableProfile::fileVersion(path);
        CloseHandle(f);
        log("executable SHA256=%s", ok ? hex : "unavailable");
        if (!readOk)
        {
            log("executable rejected: read failed or file exceeds 64 MiB");
            return false;
        }
        const auto result = ExecutableProfile::check(executable, version);
        log("executable version=%u.%u.%u.%u compatible=%d profile=WA-3.8.1 reason=%s RVA=%08lx signatures=%u",
            HIWORD(version.ms), LOWORD(version.ms), HIWORD(version.ls), LOWORD(version.ls),
            result.accepted, result.reason, result.rva,
            static_cast<unsigned>(std::size(ExecutableProfile::signatures)));
        return result.accepted;
    }
}

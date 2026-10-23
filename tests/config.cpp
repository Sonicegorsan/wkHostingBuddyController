#include "Config.h"
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>

namespace
{
    int exercise()
    {
        unsigned failures = 0;
        const auto check = [&](bool ok, const char* message) {
            if (!ok)
            {
                ++failures;
                std::printf("FAIL: %s\n", message);
            }
        };
        Config::read(nullptr);
        const auto ini = Config::dir + "\\wkHostingBuddyController.ini";
        const auto data = Config::dir + "\\Data";
        const auto log = data + "\\hbc.log";
        check(Config::enabled && Config::allowLive && Config::autoEnable && Config::optimisticUI,
            "missing INI uses working defaults");
        check(!Config::logToFile, "file logging defaults to off");
        check(!Config::nativeHostButtons() && Config::nativeSchemeSelector(),
            "missing UI settings retain lamp and scheme picker defaults");
        const auto defaultSchemes = Config::dir + "\\User\\Schemes\\";
        check(Config::schemesDirectory() == defaultSchemes,
            "default schemes directory is relative to the executable");
        const auto moduleDirectory = Config::dir;
        Config::dir += "\\separate-module-directory";
        check(Config::schemesDirectory() == defaultSchemes,
            "module directory does not relocate the game's default schemes directory");
        Config::dir = moduleDirectory;
        check(WritePrivateProfileStringA("General", "NativeHostButtons", "1", ini.c_str()) &&
                  WritePrivateProfileStringA("General", "NativeSchemeSelector", "0", ini.c_str()) &&
                  WritePrivateProfileStringA(
                      "General", "SchemesDirectory", "CustomSchemes", ini.c_str()),
            "write screen settings");
        check(Config::nativeHostButtons() && !Config::nativeSchemeSelector() &&
                  Config::schemesDirectory() == "CustomSchemes\\",
            "screen settings read current INI without reloading startup settings");
        check(WritePrivateProfileStringA("General", "NativeHostButtons", nullptr, ini.c_str()) &&
                  WritePrivateProfileStringA(
                      "General", "NativeSchemeSelector", nullptr, ini.c_str()) &&
                  WritePrivateProfileStringA(
                      "General", "SchemesDirectory", "CustomSchemes/", ini.c_str()),
            "remove UI overrides and keep an existing path separator");
        check(!Config::nativeHostButtons() && Config::nativeSchemeSelector() &&
                  Config::schemesDirectory() == "CustomSchemes/",
            "removed UI overrides restore defaults on the next read");
        Config::log("disabled marker");
        check(GetFileAttributesA(data.c_str()) == INVALID_FILE_ATTRIBUTES,
            "disabled logging creates no data directory");

        HANDLE blocker = CreateFileA(
            data.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        check(blocker != INVALID_HANDLE_VALUE, "create a file at the data directory path");
        if (blocker != INVALID_HANDLE_VALUE)
            CloseHandle(blocker);
        check(!Config::ensureDataDirectory(), "working data directory rejects an existing file");
        check(DeleteFileA(data.c_str()), "remove the blocking file");
        check(Config::ensureDataDirectory() && Config::ensureDataDirectory(),
            "working files can create and reuse their directory with logging disabled");
        Config::log("still disabled");
        check(GetFileAttributesA(log.c_str()) == INVALID_FILE_ATTRIBUTES,
            "working data directory does not enable file logging");

        check(WritePrivateProfileStringA("General", "OptimisticUI", "0", ini.c_str()),
            "write partial configuration");
        Config::read(nullptr);
        check(!Config::optimisticUI && Config::enabled && Config::allowLive && Config::autoEnable,
            "partial INI changes only the specified setting");
        check(WritePrivateProfileStringA("General", "EnableModule", "0", ini.c_str()) &&
                  WritePrivateProfileStringA("General", "AllowLive", "0", ini.c_str()) &&
                  WritePrivateProfileStringA("General", "AutoEnable", "0", ini.c_str()) &&
                  WritePrivateProfileStringA("Debug", "LogToFile", "1", ini.c_str()),
            "write explicit overrides");
        Config::read(nullptr);
        check(!Config::enabled && !Config::allowLive && !Config::autoEnable && Config::logToFile,
            "explicit disable settings and logging override remain supported");
        Config::log("enabled marker");
        const auto contents = [&]() {
            std::ifstream input(log, std::ios::binary);
            return std::string(std::istreambuf_iterator<char>(input), {});
        };
        check(contents().find("enabled marker") != std::string::npos,
            "enabled logging writes a diagnostic line");

        constexpr LONG limit = 4 * 1024 * 1024;
        const auto fill = [&]() {
            HANDLE file = CreateFileA(log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (file == INVALID_HANDLE_VALUE)
                return false;
            const bool ok =
                SetFilePointer(file, limit, nullptr, FILE_BEGIN) == limit && SetEndOfFile(file);
            CloseHandle(file);
            return ok;
        };
        check(fill(), "prepare a full diagnostic log");
        Config::log("first rotation");
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        const auto backup = log + ".1";
        check(GetFileAttributesExA(backup.c_str(), GetFileExInfoStandard, &attributes) &&
                  attributes.nFileSizeHigh == 0 && attributes.nFileSizeLow == limit &&
                  contents().find("first rotation") != std::string::npos,
            "full log rotates to a single backup before appending");
        check(fill(), "prepare another full diagnostic log");
        Config::log("second rotation");
        check(contents().find("second rotation") != std::string::npos &&
                  GetFileAttributesExA(backup.c_str(), GetFileExInfoStandard, &attributes) &&
                  attributes.nFileSizeHigh == 0 && attributes.nFileSizeLow == limit &&
                  GetFileAttributesA((log + ".2").c_str()) == INVALID_FILE_ATTRIBUTES,
            "next rotation replaces the previous backup");
        const auto before = contents();
        check(WritePrivateProfileStringA("Debug", "LogToFile", "0", ini.c_str()),
            "disable logging in configuration");
        Config::read(nullptr);
        Config::log("disabled again");
        check(!Config::logToFile && contents() == before, "disabled logging leaves files intact");
        return failures ? 1 : 0;
    }
}

int main(int argc, char** argv)
{
    if (argc == 2 && std::strcmp(argv[1], "--worker") == 0)
        return exercise();

    char temporary[MAX_PATH]{}, directory[MAX_PATH]{}, executable[MAX_PATH]{};
    if (!GetTempPathA(sizeof(temporary), temporary) ||
        !GetTempFileNameA(temporary, "hbc", 0, directory) || !DeleteFileA(directory) ||
        !CreateDirectoryA(directory, nullptr) ||
        !GetModuleFileNameA(nullptr, executable, sizeof(executable)))
        return 2;
    const std::string root = directory;
    const auto worker = root + "\\hbc-config.exe";
    int result = 2;
    if (CopyFileA(executable, worker.c_str(), TRUE))
    {
        std::string command = "\"" + worker + "\" --worker";
        STARTUPINFOA startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION process{};
        if (CreateProcessA(worker.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                directory, &startup, &process))
        {
            if (WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0)
            {
                DWORD code = 2;
                if (GetExitCodeProcess(process.hProcess, &code))
                    result = static_cast<int>(code);
            }
            else
            {
                TerminateProcess(process.hProcess, 2);
                WaitForSingleObject(process.hProcess, 1000);
            }
            CloseHandle(process.hThread);
            CloseHandle(process.hProcess);
        }
    }
    for (const auto* file : {"\\Data\\hbc.log", "\\Data\\hbc.log.1",
             "\\wkHostingBuddyController.ini", "\\hbc-config.exe"})
        DeleteFileA((root + file).c_str());
    RemoveDirectoryA((root + "\\Data").c_str());
    RemoveDirectoryA(root.c_str());
    return result;
}

#include "Maps.h"
#include "MapPolicy.h"
#include "MapQueue.h"
#include "Lobby.h"
#include "Roster.h"
#include "Hooks.h"
#include "Config.h"
#include "InputModifiers.h"
#include "UiFeedback.h"
#include "MapSave.h"
#include "MapBuffer.h"
#include "MapEditorPolicy.h"
#include "MapImage.h"
#include "MapForecast.h"
#include "MapPreview.h"
#include "Performance.h"
#include "NativeQuery.h"
#include <commctrl.h>
#include <windowsx.h>
#include <cstring>

extern "C" void* hbcMapOriginalSound;
extern "C" void hbcMapSoundHook();
extern "C" void *hbcMapOriginalGenerateFile, *hbcMapOriginalReadFile;
extern "C" void hbcMapGenerateFileHook();
extern "C" void hbcMapReadFileHook();
extern "C" void* hbcMapOriginalGeneratePng;
extern "C" void hbcMapGeneratePngHook();

namespace
{
    using namespace MapPolicy;
    constexpr UINT_PTR tag = 0x48424d;
    constexpr UINT_PTR viewerTag = 0x48424e;
    constexpr UINT applyMessage = WM_APP + 0x34d;
    BYTE *lobby = nullptr, *thumbnail = nullptr, *editor = nullptr;
    HWND lobbyWindow = nullptr, thumbWindow = nullptr, editorWindow = nullptr;
    DWORD thread = 0;
    DWORD savedInput = 0;
    bool savedThumbnailEnabled = false;
    bool opening = false, configured = false, updating = false, pumping = false, dirty = false,
         dragging = false;
    int dragPercent = 0;
    State accepted{};
    MapQueue::Queue transaction;
    bool previewShown = false;
    bool previewFromPng = false;
    bool saving = false;
    bool editorPixelsReady = false;
    bool editorColourReady = false;
    bool placementKnown = false, shapeCompletion = false;
    unsigned placedHoles = 18;
    std::optional<int> placementCapacity;
    std::optional<State> placementCapacityState;
    std::vector<unsigned char> receivedFile;
    std::vector<unsigned char> pngImage;
    void *pngBase = nullptr, *pngPlacement = nullptr;
    unsigned pngPlacementBytes = 0;
    bool rebuildingSound = false, generatedSoundPlayed = false;
    unsigned previewSeed = 0, previewStyle = 0;
    std::optional<State> colourForecast;
    bool forecastRendering = false;
    std::string forecastFile;
    using Ctor = BYTE*(__stdcall*)(BYTE*, void*);
    using Init = int(__fastcall*)(void*, void*);
    using Exit = int(__fastcall*)(void*, void*);
    using Load = int(__stdcall*)(BYTE*, const char*);
    using ShapeClick = int(__fastcall*)(void*, void*, UINT, int, int);
    Ctor originalCtor = nullptr;
    Init originalInit = nullptr;
    Exit originalExit = nullptr;
    Load originalLoad = nullptr;
    ShapeClick originalShapeLeft = nullptr, originalShapeRight = nullptr;

    template <class T> T& field(BYTE* p, unsigned off)
    {
        return *reinterpret_cast<T*>(p + off);
    }

    struct Control
    {
        unsigned id, offset;
        Kind kind;
    };

    constexpr std::array<Control, 15> controls{{{0x516, 0x55e8, Kind::Style},
        {0x517, 0x5498, Kind::Style}, {0x518, 0x5348, Kind::Style}, {0x519, 0x51f8, Kind::Style},
        {0x51a, 0x5b28, Kind::Style}, {0x51b, 0x59d8, Kind::Style}, {0x51c, 0x5888, Kind::Style},
        {0x51d, 0x5738, Kind::Style}, {0x53a, 0xd98, Kind::Texture}, {0x51e, 0x2260, Kind::Water},
        {0x515, 0x868, Kind::Objects}, {0x514, 0xb00, Kind::Bridges}, {0x507, 0x4738, Kind::Border},
        {0x6f4, 0x5c78, Kind::Holes}, {0xc02f, 0x510, Kind::ReseedObject}}};
    constexpr std::array<unsigned, 14> unavailable{{0x506, 0x510, 0x50a, 0x556, 0x513, 0xbfc1,
        0x508, 0x509, 0x50f, 0x50e, 0x50c, 0x239, 0x23a, 0x538}};
    std::array<int, controls.size()> wheels{};
    std::array<bool, controls.size()> hovered{};
    HHOOK lowLevelWheelHook = nullptr;

    bool liveThumbnail()
    {
        return GetCurrentThreadId() == thread && lobby && thumbnail && IsWindow(lobbyWindow) &&
               IsWindow(thumbWindow) &&
               (field<void*>(lobby, 0) == Hooks::address(0x25c810) ||
                   field<void*>(lobby, 0) == Hooks::address(0x25c238)) &&
               field<void*>(thumbnail, 0) == Hooks::address(0x24fc60) &&
               GetParent(thumbWindow) == lobbyWindow && GetDlgCtrlID(thumbWindow) == 0x6ae;
    }

    bool liveEditor()
    {
        return editor && IsWindow(editorWindow) &&
               field<void*>(editor, 0) == Hooks::address(0x2561e0);
    }

    bool receivingMap()
    {
        // Native 4BB1F0 stores total/received bytes here; completion sets received to -1.
        return liveThumbnail() && field<unsigned>(lobby, 0x39c78) < field<unsigned>(lobby, 0x39c74);
    }

    bool wantsColourForecast()
    {
        if (!Config::optimisticUI || !liveEditor() || field<int>(editor, 0x40b0) ||
            !MapForecast::generated(accepted) || transaction.intention(Kind::Random))
            return false;
        const auto placement = transaction.intention(Kind::ReseedObject);
        if (placement && !placement->placementSeed)
            return false;
        const auto shape = transaction.intention(Kind::Style);
        if (shape && !shape->landSeed)
            return false; // A future random seed is unknowable.
        const auto view = transaction.requested(accepted);
        return MapForecast::generated(view) && !MapForecast::same(view, accepted);
    }

    bool validControl(size_t i)
    {
        if (!liveEditor())
            return false;
        auto h = field<HWND>(editor + controls[i].offset, 0x20);
        return IsWindow(h) && GetParent(h) == editorWindow &&
               GetDlgCtrlID(h) == static_cast<int>(controls[i].id);
    }

    State readMap()
    {
        State s;
        if (!liveThumbnail())
            return s;
        s.kind = field<int>(thumbnail, 0x104) ? 0 : field<unsigned>(thumbnail, 0x554);
        s.landSeed = field<unsigned>(thumbnail, 0x520);
        s.objectSeed = field<unsigned>(thumbnail, 0x534);
        s.cavern = field<unsigned>(thumbnail, 0x524);
        s.subtype = field<unsigned>(thumbnail, 0x530);
        s.texture = field<unsigned>(thumbnail, 0x528);
        s.variant = field<int>(thumbnail, 0x544);
        s.water = field<unsigned>(thumbnail, 0x540);
        s.border = field<unsigned>(thumbnail, 0x29618);
        s.objects = field<unsigned>(thumbnail, 0x538);
        s.bridges = field<unsigned>(thumbnail, 0x53c);
        s.holes = field<unsigned>(thumbnail, 0x548);
        s.palette = field<unsigned>(thumbnail, 0x29608);
        s.height = s.kind == 3 ? field<unsigned>(thumbnail, 0x29610) : 696;
        return s;
    }

    void repaintEditor(bool terrain = true)
    {
        if (!liveEditor())
            return;
        auto renderer = editor + 0x74;
        if (field<void*>(renderer, 0) != Hooks::address(0x256348))
            return;
        // 40CAA0 clears the images themselves, including sample bitmaps and the
        // number's girder background. Dirtied draw flags retain those source pixels.
        field<DWORD>(renderer, 0x88) = 0;
        field<DWORD>(renderer, 0x8c) = 0;
        if (auto parent = field<BYTE*>(renderer, 0x94))
        {
            field<DWORD>(parent, 0x88) = 0;
            field<DWORD>(parent, 0x8c) = 0;
        }
        constexpr unsigned offsets[]{0x150, 0x290, 0x3d0, 0x510, 0x868, 0xb00, 0xd98, 0x185c,
            0x199c, 0x1adc, 0x1c1c, 0x1d5c, 0x1e9c, 0x1fdc, 0x211c, 0x2260, 0x23a0, 0x3040, 0x32cc,
            0x3558, 0x37e4, 0x3a70, 0x3cfc, 0x3f88, 0x4214, 0x44a0, 0x4738, 0x49c4, 0x4b04, 0x4c48,
            0x51f8, 0x5348, 0x5498, 0x55e8, 0x5738, 0x5888, 0x59d8, 0x5b28, 0x5c78};
        for (auto off : offsets)
            if (terrain || off != 0x23a0)
            {
                field<DWORD>(editor + off, 0xdc) = 0;
                field<DWORD>(editor + off, 0xe0) = 0;
            }
        InvalidateRect(editorWindow, nullptr, FALSE);
    }

    void captureReceivedFile()
    {
        receivedFile.clear();
        // wkMultiInstance redirects the game's CRT file access. Our own CRT sees
        // the stale unredirected Data/current.thm; never export that as a new map.
        using Open = void*(__cdecl*)(const char*, const char*);
        using Seek = int(__cdecl*)(void*, long, int);
        using Tell = long(__cdecl*)(void*);
        using Read = size_t(__cdecl*)(void*, size_t, size_t, void*);
        using Close = int(__cdecl*)(void*);
        auto file = reinterpret_cast<Open>(Hooks::address(0x1d3271))("data\\current.thm", "rb");
        if (!file)
        {
            Config::log("map received file snapshot open failed kind=%u", accepted.kind);
            return;
        }
        const auto seek = reinterpret_cast<Seek>(Hooks::address(0x1d38a4));
        if (seek(file, 0, SEEK_END) == 0)
        {
            const auto length = reinterpret_cast<Tell>(Hooks::address(0x1d3eb5))(file);
            if (length >= 44 && length <= 64 * 1024 * 1024 && seek(file, 0, SEEK_SET) == 0)
            {
                std::vector<unsigned char> data(static_cast<size_t>(length));
                if (reinterpret_cast<Read>(Hooks::address(0x1d4531))(
                        data.data(), 1, data.size(), file) == data.size() &&
                    MapSave::received(data, accepted))
                    receivedFile = std::move(data);
            }
        }
        reinterpret_cast<Close>(Hooks::address(0x1d399b))(file);
        Config::log("map received file snapshot kind=%u bytes=%u", accepted.kind,
            static_cast<unsigned>(receivedFile.size()));
    }

    std::optional<std::string> saveName()
    {
        if (!liveEditor())
            return {};
        char name[241]{};
        GetWindowTextA(GetDlgItem(editorWindow, 0x511), name, sizeof(name));
        auto filename = MapSave::filename(name, accepted.kind);
        if (!filename)
            return {};
        const char* path = field<const char*>(editor + 0x4c48, 0x424);
        if (!path || strnlen(path, 241) > 240)
            return {};
        const std::string dir(path);
        if (!MapSave::subdirectory(dir) || dir.size() + filename->size() > 240)
            return {};
        return dir + *filename;
    }

    void availability(bool allowed)
    {
        if (!liveEditor())
            return;
        const auto view = Config::optimisticUI ? transaction.inputState(accepted) : accepted;
        const auto enable = [](HWND h, bool yes) {
            if (h && bool(IsWindowEnabled(h)) != yes)
                EnableWindow(h, yes);
        };
        const auto show = [](HWND h, bool yes) {
            if (h && bool(GetWindowLongPtr(h, GWL_STYLE) & WS_VISIBLE) != yes)
                ShowWindow(h, yes ? SW_SHOW : SW_HIDE);
        };
        for (auto id : unavailable)
        {
            auto h = GetDlgItem(editorWindow, id);
            enable(h, false);
            show(h, false);
        }
        const bool idle = allowed && configured && !transaction.busy() && !saving && !dragging;
        enable(GetDlgItem(editorWindow, 0x511), idle);
        enable(GetDlgItem(editorWindow, 0x512),
            idle && !dirty && !receivedFile.empty() && saveName().has_value());
        auto canvas = field<HWND>(editor + 0x23a0, 0x20);
        if (IsWindow(canvas) && GetParent(canvas) == editorWindow)
            enable(canvas, false);
        auto viewer = GetDlgItem(editorWindow, 0x50b);
        if (viewer)
        {
            show(viewer, true);
            enable(viewer,
                allowed && configured && editorPixelsReady && !updating && accepted.kind == 2);
            // Native 4029D0 skips a disabled widget's bitmap unless its render-only
            // override at graphics+102 is set. Input remains disabled independently.
            field<BYTE>(editor + 0x3f88, 0x156) = 1;
        }
        for (size_t i = 0; i < controls.size(); ++i)
            if (validControl(i))
            {
                auto kind = controls[i].kind;
                if (kind == Kind::ReseedObject && view.kind == 3)
                    kind = Kind::ReseedHole;
                const bool changingType =
                    accepted.kind != 2 && transaction.intention(Kind::Style).has_value();
                const bool pngMutation = kind == Kind::Holes || kind == Kind::ReseedHole;
                const bool placementView =
                    (kind != Kind::ReseedObject && kind != Kind::ReseedHole) ||
                    MapEditorPolicy::redistribute(view.kind, field<int>(editor, 0x40b0) != 0,
                        view.palette,
                        Config::optimisticUI && transaction.intention(Kind::Holes)
                            ? transaction.requested(accepted).holes
                        : placementKnown ? placedHoles
                                         : 0);
                const bool enabled = allowed && configured && !saving &&
                                     (kind != Kind::Water || Lobby::mapInputReady()) &&
                                     available(kind, view) && !(changingType && pngMutation) &&
                                     placementView;
                // Native 2A8 also suppresses the decorative girder bitmap. Keep its normal
                // artwork flag; the HWND/subclass determines whether edits are accepted.
                if (controls[i].kind == Kind::Holes)
                    field<BYTE>(editor + controls[i].offset, 0x2a8) = 1;
                enable(field<HWND>(editor + controls[i].offset, 0x20), enabled);
                if (controls[i].kind == Kind::Holes)
                    field<BYTE>(editor + controls[i].offset, 0x156) = 1;
            }
    }

    void saveReceived()
    {
        if (saving || !configured || !liveEditor() || !Lobby::menuAllowed() || transaction.busy() ||
            dirty || dragging)
            return;
        const auto chosen = saveName();
        if (!chosen)
            return;
        auto owner = editor;
        const auto window = editorWindow;
        char executable[MAX_PATH]{};
        if (!GetModuleFileNameA(nullptr, executable, sizeof(executable)))
            return;
        std::string root(executable);
        const auto slash = root.find_last_of('\\');
        if (slash == std::string::npos)
            return;
        root.resize(slash + 1);
        const auto path = root + "User\\SavedLevels\\" + *chosen;
        saving = true;
        const bool replacing = GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
        const bool consent =
            !replacing || NativeQuery::confirm(owner, 0x4d7, 0x4d8, 0x403, *chosen);
        bool success = false;
        if (consent && editor == owner && editorWindow == window && liveEditor() &&
            Lobby::menuAllowed() && !transaction.busy() && !dirty && saveName() == chosen)
        {
            if (auto bytes = MapSave::received(receivedFile, accepted))
            {
                const auto scratch = path + ".hbc-" + std::to_string(GetCurrentProcessId()) + "-" +
                                     std::to_string(GetTickCount64()) + ".tmp";
                HANDLE out = CreateFileA(scratch.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                    FILE_ATTRIBUTE_NORMAL, nullptr);
                if (out != INVALID_HANDLE_VALUE)
                {
                    DWORD written = 0;
                    const bool good = WriteFile(out, bytes->data(),
                                          static_cast<DWORD>(bytes->size()), &written, nullptr) &&
                                      written == bytes->size() && FlushFileBuffers(out);
                    CloseHandle(out);
                    success = good && MoveFileExA(scratch.c_str(), path.c_str(),
                                          MOVEFILE_WRITE_THROUGH |
                                              (replacing ? MOVEFILE_REPLACE_EXISTING : 0));
                    if (!success)
                        DeleteFileA(scratch.c_str());
                }
            }
            Config::log("map local export name=%s kind=%u success=%d", chosen->c_str(),
                accepted.kind, success);
            Lobby::menuNotice(
                success ? "HBC: received map saved in User/SavedLevels; lobby map retained."
                        : "HBC: local map export failed; lobby map retained.");
        }
        saving = false;
        if (liveEditor())
        {
            if (success && editor == owner && editorWindow == window)
            {
                auto object = editor + 0x4c48;
                const auto populate = Hooks::address(0x44150);
                __asm__ volatile("call *%[fn]"
                    : "+S"(object)
                    : [fn] "r"(populate)
                    : "eax", "ecx", "edx", "memory", "cc");
            }
            availability(Lobby::menuAllowed());
        }
    }

    void frame(BYTE* object, int index)
    {
        field<int>(object, 0x148) = index;
        field<int>(object, 0xd0) = index;
        field<int>(object, 0xe0) = 0;
        InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
    }

    void highlight(size_t i, bool yes)
    {
        if (!validControl(i) || hovered[i] == yes)
            return;
        hovered[i] = yes;
        auto object = editor + controls[i].offset;
        if (controls[i].kind == Kind::Style)
        {
            constexpr unsigned outlines[]{
                0x211c, 0x1fdc, 0x1e9c, 0x1d5c, 0x1c1c, 0x1adc, 0x199c, 0x185c};
            auto outline = editor + outlines[i];
            // Native 480800/4808A0: paletteD8 while hovered, D9 otherwise.
            field<DWORD>(outline, 0x124) = yes ? 0xd8 : 0xd9;
            field<int>(outline, 0xdc) = 0;
            field<int>(outline, 0xe0) = 0;
            field<int>(outline, 0x13c) = 0;
            InvalidateRect(field<HWND>(outline, 0x20), nullptr, FALSE);
        }
        else if (field<BYTE**>(object, 0)[0x13c / 4] == Hooks::address(0x2290))
        {
            // Native 402290 is a pure visual-state setter, with no map setter/send.
            field<int>(object, 0x100) = yes ? 2 : 0;
            field<int>(object, 0xdc) = 0;
            field<int>(object, 0xe0) = 0;
        }
        InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
        Config::log("map hover control=%x active=%d", controls[i].id, yes);
    }

    unsigned frames(BYTE* object)
    {
        const auto first = field<DWORD>(object, 0xc4), last = field<DWORD>(object, 0xc8);
        return first && last > first && last - first <= 256 * 4 ? (last - first) / 4 : 0;
    }

    void textureList(bool png, int selected)
    {
        // Native 480320 switches 5FCC and rebuilds Custom/soil.img -> Level/text.img
        // before 43DAB0. Changing the mode flag alone leaves the renderer looking for
        // index.txt in a PNG Custom archive, where the native reader dereferences null.
        field<int>(editor, 0x5fcc) = png;
        auto target = Hooks::address(0x89f30);
        auto object = editor;
        // Native 489F30: editor in EAX, explicit frame on the stack, RET 4.
        __asm__ volatile("push %[selected]; call *%[fn]"
            : "+a"(object)
            : [selected] "r"(selected), [fn] "r"(target)
            : "ecx", "edx", "memory", "cc");
        Config::log("map texture list rebuilt mode=%s frame=%d count=%u", png ? "Custom" : "Level",
            selected, frames(editor + 0xd98));
    }

    // Native LoadLandscape: path in EAX (0 means data/land.dat), three stack args,
    // RET 0Ch. Preserve the game's own allocation/palette/dimension handling.
    bool loadCanvas()
    {
        auto target = Hooks::address(0x3fa70);
        auto canvas = editor + 0x23a0;
        auto pixels = editor + 0x2fe4;
        DWORD result = 0;
        __asm__ volatile("push $0; push %3; push %2; xor %%eax,%%eax; call *%1"
            : "=&a"(result)
            : "r"(target), "r"(canvas), "r"(pixels)
            : "ecx", "edx", "memory", "cc");
        return result != 0;
    }

    void waterPreview(int percent, bool force = false)
    {
        if (!configured || !liveEditor())
            return;
        auto water = editor + 0x2260, canvas = editor + 0x23a0;
        const int height = field<int>(water, 0xbc) - field<int>(water, 0xb4);
        if (height <= 0)
            return;
        percent = std::clamp(percent, 0, 100);
        // Presentation of the held slider draft only; accepted metadata is untouched.
        const int position = height - height * percent / 100;
        const bool changed = field<int>(water, 0x128) != position;
        field<int>(water, 0x128) = position;
        // Native 4EF030 changes the water target/timestamp only. The animated layer
        // already redraws each frame; avoid rebuilding the terrain on every mouse
        // move. 48A130 also scales large PNGs correctly.
        auto object = editor;
        auto target = Hooks::address(0x8a130);
        if (field<int>(editor, 0x40b0))
        {
            if (field<int>(canvas, 0x3f4) != -10)
            {
                object = canvas;
                target = Hooks::address(0x87e70);
                __asm__ volatile("call *%[fn]"
                    : "+a"(object)
                    : [fn] "r"(target)
                    : "ecx", "edx", "memory", "cc");
            }
        }
        else if (force || changed || field<int>(canvas, 0x3f4) == -10)
        {
            __asm__ volatile("call *%[fn]"
                : "+a"(object)
                : [fn] "r"(target)
                : "ecx", "edx", "memory", "cc");
        }
        if (changed)
        {
            field<int>(water, 0xdc) = 0;
            field<int>(water, 0xe0) = 0;
            InvalidateRect(field<HWND>(water, 0x20), nullptr, FALSE);
        }
    }

    bool reserveForecastFile()
    {
        if (forecastRendering || !Config::ensureDataDirectory())
            return false;
        forecastFile = Config::dir + "\\Data\\hbc-preview-" +
                       std::to_string(GetCurrentProcessId()) + "-" +
                       std::to_string(GetTickCount64()) + ".tmp";
        HANDLE out = CreateFileA(forecastFile.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
            FILE_ATTRIBUTE_TEMPORARY, nullptr);
        if (out == INVALID_HANDLE_VALUE)
        {
            forecastFile.clear();
            return false;
        }
        CloseHandle(out);
        return true;
    }

    std::optional<int> measurePlacementCapacity()
    {
        const auto bytes = field<unsigned>(editor, 0x3000);
        if (!field<void*>(editor, 0x2fe4) || !bytes || bytes > 64 * 1024 * 1024 ||
            uint64_t(field<unsigned>(editor, 0x2ff8)) * field<unsigned>(editor, 0x2ffc) != bytes)
            return {};
        std::vector<BYTE> pixels(bytes);
        if (!reserveForecastFile())
            return {};
        PerformanceSpan elapsed("map PNG placement capacity");
        // 48F080 -> 43FA70 clamps 3034 to the generated placement list. Give it a
        // private output buffer/file and restore the received canvas afterwards.
        // EAX=0 at the loader call means it neither frees nor reallocates this buffer.
        const auto previousPixels = field<void*>(editor, 0x2fe8);
        std::array<BYTE, 0x404> palette{};
        std::memcpy(palette.data(), editor + 0x2be0, palette.size());
        constexpr unsigned saved[]{0x14c, 0x247c, 0x2480, 0x2584, 0x3028, 0x3034, 0x3038, 0x5f54};
        std::array<unsigned, std::size(saved)> before{};
        for (size_t i = 0; i < before.size(); ++i)
            before[i] = field<unsigned>(editor, saved[i]);
        const bool previousRebuilding = rebuildingSound, previousPlayed = generatedSoundPlayed;
        field<void*>(editor, 0x2fe8) = pixels.data();
        field<unsigned>(editor, 0x3034) = 255;
        field<unsigned>(editor, 0x2584) = 0;
        forecastRendering = rebuildingSound = generatedSoundPlayed = true;
        using Rebuild = void(__thiscall*)(BYTE*);
        reinterpret_cast<Rebuild>(Hooks::address(0x8f080))(editor);
        const auto capacity = field<unsigned>(editor, 0x3034);
        forecastRendering = false;
        rebuildingSound = previousRebuilding;
        generatedSoundPlayed = previousPlayed;
        field<void*>(editor, 0x2fe8) = previousPixels;
        std::memcpy(editor + 0x2be0, palette.data(), palette.size());
        for (size_t i = 0; i < before.size(); ++i)
            field<unsigned>(editor, saved[i]) = before[i];
        WIN32_FILE_ATTRIBUTE_DATA output{};
        bool valid = capacity <= 255 &&
                     GetFileAttributesExA(forecastFile.c_str(), GetFileExInfoStandard, &output) &&
                     !output.nFileSizeHigh && output.nFileSizeLow > 28 &&
                     output.nFileSizeLow <= 64 * 1024 * 1024;
        // The EAX=0 reader accepts LND1A with the placement count at 1C. Check the
        // private output too: a failed native read would otherwise leave 255 intact.
        std::array<DWORD, 8> header{};
        DWORD read = 0;
        HANDLE input = CreateFileA(forecastFile.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (input != INVALID_HANDLE_VALUE)
        {
            valid = valid && ReadFile(input, header.data(), sizeof(header), &read, nullptr) &&
                    read == sizeof(header) && header[0] == 0x1a444e4c &&
                    header[2] == field<unsigned>(editor, 0x2ff8) &&
                    header[3] == field<unsigned>(editor, 0x2ffc) &&
                    capacity == std::min<DWORD>(255, header[7]);
            CloseHandle(input);
        }
        else
            valid = false;
        DeleteFileA(forecastFile.c_str());
        forecastFile.clear();
        Config::log("map PNG placement capacity=%u valid=%d", capacity, valid);
        return valid ? std::optional<int>{static_cast<int>(capacity)} : std::nullopt;
    }

    bool colourPresentation(const State& view)
    {
        if (!wantsColourForecast() || dragging)
            return false;
        if (colourForecast && MapForecast::same(*colourForecast, view))
            return false;
        if (!field<void*>(editor, 0x2fe4) || field<unsigned>(editor, 0x3000) != 1920 * 696)
            return false;
        const auto previousPixels = field<BYTE*>(editor, 0x2fe4);
        std::vector<BYTE> receivedPixels(previousPixels, previousPixels + 1920 * 696);
        std::array<BYTE, 0x404> previousPalette{};
        std::memcpy(previousPalette.data(), editor + 0x2be0, previousPalette.size());
        constexpr unsigned metadata[]{
            0xc54, 0xc64, 0xc68, 0xc6c, 0xc70, 0xc74, 0xc78, 0xc7c, 0xc88, 0xc98};
        std::array<unsigned, std::size(metadata)> previousMetadata{};
        for (size_t i = 0; i < previousMetadata.size(); ++i)
            previousMetadata[i] = field<unsigned>(editor + 0x23a0, metadata[i]);
        // Reserve an exclusive module-owned scratch file. The two filename hooks
        // affect only this synchronous generation on the owned UI thread. Both the
        // writer and FindFirstFile/fopen reader see this file, never data/land.dat.
        if (!reserveForecastFile())
            return false;
        PerformanceSpan elapsed("map private colour forecast");
        constexpr unsigned savedFields[]{0x14c, 0x2584, 0x3038, 0x5fc8, 0x5fc4};
        std::array<int, std::size(savedFields)> before{};
        for (size_t i = 0; i < before.size(); ++i)
            before[i] = field<int>(editor, savedFields[i]);
        const bool previousRebuilding = rebuildingSound, previousPlayed = generatedSoundPlayed;
        forecastRendering = true;
        rebuildingSound = true;
        generatedSoundPlayed = true;
        field<unsigned>(editor, 0x5fc4) = view.border;
        // Rebuild the private mono mask too; C98 may refer to an earlier draft.
        field<int>(editor + 0x23a0, 0xc98) = 0;
        using Generate = void(__thiscall*)(BYTE*, unsigned, unsigned, unsigned, unsigned);
        reinterpret_cast<Generate>(Hooks::address(0x3dab0))(
            editor + 0x23a0, view.landSeed, view.objectSeed, view.cavern, view.subtype);
        forecastRendering = false;
        rebuildingSound = previousRebuilding;
        generatedSoundPlayed = previousPlayed;
        for (size_t i = 0; i < before.size(); ++i)
            field<int>(editor, savedFields[i]) = before[i];
        WIN32_FILE_ATTRIBUTE_DATA output{};
        const bool rendered =
            GetFileAttributesExA(forecastFile.c_str(), GetFileExInfoStandard, &output) &&
            output.nFileSizeHigh == 0 && output.nFileSizeLow > 1920 * 696 &&
            output.nFileSizeLow <= 64 * 1024 * 1024 && field<void*>(editor, 0x2fe4) &&
            field<unsigned>(editor, 0x3000) == 1920 * 696;
        DeleteFileA(forecastFile.c_str());
        forecastFile.clear();
        if (!rendered && field<void*>(editor, 0x2fe4) &&
            field<unsigned>(editor, 0x3000) == receivedPixels.size())
        {
            std::memcpy(field<void*>(editor, 0x2fe4), receivedPixels.data(), receivedPixels.size());
            std::memcpy(editor + 0x2be0, previousPalette.data(), previousPalette.size());
            for (size_t i = 0; i < previousMetadata.size(); ++i)
                field<unsigned>(editor + 0x23a0, metadata[i]) = previousMetadata[i];
            Config::log("map private colour forecast failed; previous colour pixels restored");
        }
        // This is presentation only. No thumbnail, received file or confirmed state
        // is replaced. Rejection and cancellation rebuild the last received map.
        if (rendered)
        {
            colourForecast = view;
            previewShown = false;
            field<int>(editor + 0x23a0, 0xdc) = 0;
            field<int>(editor + 0x23a0, 0xe0) = 0;
            Config::log(
                "map private colour forecast seed=%u objectseed=%u texture=%u objects=%u bridges=%u water=%u",
                view.landSeed, view.objectSeed, view.texture, view.objects, view.bridges,
                view.water);
        }
        return rendered;
    }

    void intentPresentation()
    {
        const auto view = Config::optimisticUI ? transaction.inputState(accepted) : accepted;
        auto shape = Config::optimisticUI && accepted.kind == 2 ? transaction.intention(Kind::Style)
                                                                : std::optional<Request>{};
        BITMAP previewBitmap{};
        bool previewSafe = false;
        if (shape && shape->landSeed && field<int>(editor, 0x40b0))
        {
            auto bitmap = field<HBITMAP>(editor + 0x23a0, 0xc4c);
            previewSafe =
                editorPixelsReady && field<void*>(editor + 0x23a0, 0xc44) &&
                field<unsigned>(editor + 0x23a0, 0xc60) == 1920 * 696 &&
                GetObject(bitmap, sizeof(previewBitmap), &previewBitmap) == sizeof(previewBitmap) &&
                previewBitmap.bmWidth == 1920 && previewBitmap.bmHeight == 696 &&
                previewBitmap.bmBitsPixel == 1 && previewBitmap.bmWidthBytes == 240 &&
                previewBitmap.bmBits;
        }
        if (shape && shape->landSeed && previewSafe &&
            (!previewShown || previewSeed != *shape->landSeed ||
                previewStyle != static_cast<unsigned>(shape->desired)))
        {
            // Native mono PREVIEW (43E190), not 43DAB0: no predicted land.dat or
            // authoritative thumbnail writes. Its w2.prv scratch path is the same one
            // used by native private previews. Restore its editor/save mode side effects.
            auto canvas = editor + 0x23a0;
            // 43E190 frees/replaces C44 even for its private mono preview. Preserve the
            // received colour pixels so switching views during the request stays safe.
            std::vector<unsigned char> colour;
            if (field<void*>(canvas, 0xc44) && field<unsigned>(canvas, 0xc60) == 1920 * 696)
            {
                const auto pixels = field<unsigned char*>(canvas, 0xc44);
                colour.assign(pixels, pixels + 1920 * 696);
            }
            constexpr unsigned metadata[]{
                0xc54, 0xc58, 0xc5c, 0xc60, 0xc64, 0xc68, 0xc6c, 0xc70, 0xc74, 0xc78, 0xc7c};
            std::array<unsigned, std::size(metadata)> savedMetadata{};
            for (size_t i = 0; i < std::size(metadata); ++i)
                savedMetadata[i] = field<unsigned>(canvas, metadata[i]);
            const int drawn = field<int>(canvas, 0xc98), editing = field<int>(canvas, 0xc88);
            const int mono = field<int>(editor, 0x5fc8), mode = field<int>(editor, 0x14c);
            const unsigned cavern = shape->desired / 4, seed = *shape->landSeed;
            MapPreview::generate(canvas, shape->desired % 4, seed, cavern, Hooks::address(0x3e190));
            if (!colour.empty() && field<void*>(canvas, 0xc44))
            {
                std::memcpy(field<void*>(canvas, 0xc44), colour.data(), colour.size());
                for (size_t i = 0; i < std::size(metadata); ++i)
                    field<unsigned>(canvas, metadata[i]) = savedMetadata[i];
            }
            field<int>(canvas, 0xc98) = drawn;
            field<int>(canvas, 0xc88) = editing;
            field<int>(editor, 0x5fc8) = mono;
            field<int>(editor, 0x14c) = mode;
            field<int>(editor, 0x2584) = 0;
            field<int>(editor, 0x3038) = 0;
            previewShown = true;
            previewSeed = seed;
            previewStyle = shape->desired;
            Config::log("map optimistic central preview seed=%u style=%u", seed, previewStyle);
        }
        // Only widget presentation is predicted. The accepted metadata, network
        // thumbnail, CScheme and received files are never assigned these values.
        auto border = editor + 0x4738;
        if (field<int>(border, 0x128) != static_cast<int>(view.border))
        {
            const int original = field<int>(editor, 0x5fc4);
            field<int>(editor, 0x5fc4) = view.border;
            SendMessage(field<HWND>(border, 0x20), BM_SETCHECK,
                view.border == 1 ? BST_CHECKED : BST_UNCHECKED, 0);
            field<int>(editor, 0x5fc4) = original;
        }
        for (auto item : std::array<std::pair<unsigned, unsigned>, 2>{
                 {{0x868, view.objects}, {0xb00, view.bridges}}})
        {
            auto control = editor + item.first;
            const auto count = frames(control);
            field<int>(control, 0x294) = item.second;
            if (count >= 2)
                frame(
                    control, std::min<unsigned>(count - 1, (item.second * (count - 1) + 50) / 100));
        }
        auto texture = editor + 0xd98;
        const auto count = frames(texture);
        const int selected = textureFrame(view);
        if (count && selected >= 0 && selected < static_cast<int>(count))
            frame(texture, selected);
        // Predict the numeric value using the native PNG capacity. Pixels remain
        // received state until HB sends the updated map.
        const auto placement =
            Config::optimisticUI ? transaction.intention(Kind::Holes) : std::optional<Request>{};
        field<int>(editor + 0x5c78, 0x2dc) =
            placement ? std::min(placement->desired, placementCapacity.value_or(255))
            : accepted.kind == 3 && placementKnown ? placedHoles
                                                   : view.holes;
        waterPreview(dragging ? dragPercent : view.water);
        colourPresentation(view);
    }

    bool pngShapePresentation(bool allowInputs)
    {
        if (!Config::optimisticUI || accepted.kind != 3 || !editorPixelsReady)
            return false;
        const auto shape = transaction.intention(Kind::Style);
        if (!shape || !shape->landSeed)
            return false;
        const bool changed = !previewFromPng || !previewShown || previewSeed != *shape->landSeed ||
                             previewStyle != static_cast<unsigned>(shape->desired);
        updating = true;
        if (changed)
        {
            PerformanceSpan elapsed("map optimistic PNG to mono");
            if (field<int>(editor, 0x5fcc))
                textureList(false, -1);
            using Check = int(__thiscall*)(BYTE*, int, int);
            reinterpret_cast<Check>(Hooks::address(0x37a0))(editor + 0x3f88, 1, 0);
            field<int>(editor, 0x40b0) = 1;
            const bool previousRebuilding = rebuildingSound, previousPlayed = generatedSoundPlayed;
            rebuildingSound = generatedSoundPlayed = true;
            // 43E190 replaces the canvas with a native 1920x696 mono DIB, including
            // when the received PNG has different dimensions. It does not save a map.
            MapPreview::generate(editor + 0x23a0, shape->desired % 4, *shape->landSeed,
                shape->desired / 4, Hooks::address(0x3e190));
            rebuildingSound = previousRebuilding;
            generatedSoundPlayed = previousPlayed;
            field<int>(editor, 0x14c) = 0x28;
            field<int>(editor, 0x2584) = 0;
            field<int>(editor, 0x3038) = 0;
            previewFromPng = previewShown = true;
            previewSeed = *shape->landSeed;
            previewStyle = shape->desired;
            editorColourReady = false;
            // The renderer freed the old base pixels. Cancellation must decode the
            // latest receivedFile/current.thm again, rather than reuse that pointer.
            pngBase = nullptr;
            pngImage.clear();
            Config::log("map optimistic PNG to mono seed=%u style=%u", previewSeed, previewStyle);
        }
        waterPreview(transaction.inputState(accepted).water, changed);
        intentPresentation();
        dirty = false; // Metadata/file receipt is retained; only its presentation is deferred.
        updating = false;
        availability(allowInputs && Lobby::menuAllowed());
        repaintEditor(changed);
        return true;
    }

    void present(bool reloadPixels, bool allowInputs = true, bool audible = true)
    {
        if (!configured || !liveEditor() || updating)
            return;
        // Receive/confirm immediately, but never rebuild full pixels under a held
        // slider. The next presentation after release consumes the latest receipt.
        if (dirty && dragging)
            return;
        if (pngShapePresentation(allowInputs))
            return;
        const bool receivedPixels = reloadPixels || dirty;
        reloadPixels = receivedPixels || previewFromPng;
        previewFromPng = false;
        if (reloadPixels)
            dirty = false;
        PerformanceSpan elapsed("map editor presentation");
        updating = true;
        const bool previousPNG = field<int>(editor, 0x5fcc) != 0;
        const auto shape = Config::optimisticUI && accepted.kind == 2
                               ? transaction.intention(Kind::Style)
                               : std::optional<Request>{};
        // Rejection/cancellation restores the last received terrain even if no new
        // map arrived. A received map always replaces the private preview first.
        reloadPixels = reloadPixels || (previewShown && !shape) ||
                       (colourForecast && !wantsColourForecast()) ||
                       (accepted.kind == 2 && !field<int>(editor, 0x40b0) && !editorColourReady);
        if (reloadPixels)
        {
            previewShown = false;
            colourForecast.reset();
        }
        // Only received-map rebuilds emit completion. Private forecast rendering is
        // silent, and replaying a received PNG must not replay its input sound.
        const bool completion =
            audible && receivedPixels &&
            (accepted.kind == 3 || !field<int>(editor, 0x40b0) || shapeCompletion);
        rebuildingSound = true;
        generatedSoundPlayed = !completion || !reloadPixels;
        bool pixelsLoaded = reloadPixels ? false : editorPixelsReady;
        auto image = reloadPixels && accepted.kind == 3
                         ? MapImage::identity(receivedFile)
                         : std::optional<std::vector<unsigned char>>{};
        const bool sameImage = image && *image == pngImage && previousPNG && editorPixelsReady &&
                               pngBase && pngBase == field<void*>(editor, 0x2fe4);
        if (reloadPixels && accepted.kind == 3)
        {
            pixelsLoaded = sameImage;
            if (!sameImage)
            {
                PerformanceSpan elapsed("map PNG decode and mono conversion");
                // Do not mix our CRT's FILE with the statically linked game CRT.
                using Open = void*(__cdecl*)(const char*, const char*);
                using Seek = int(__cdecl*)(void*, long, int);
                using Png = int(__stdcall*)(BYTE*, void*, void*, BYTE*, char);
                auto file =
                    reinterpret_cast<Open>(Hooks::address(0x1d3271))("data\\current.thm", "rb");
                if (file)
                {
                    reinterpret_cast<Seek>(Hooks::address(0x1d38a4))(file, 4, 0);
                    BYTE metadata[42]{}, extra[8]{};
                    pixelsLoaded = reinterpret_cast<Png>(Hooks::address(0x8e5c0))(
                                       editor, file, metadata, extra, 0) == 0;
                    if (pixelsLoaded)
                    {
                        auto count = field<unsigned>(editor, 0x63d0);
                        if (count <= 256)
                        {
                            memset(editor + 0x2be0, 0, 1024);
                            memcpy(editor + 0x2be0, editor + 0x5fd0, count * 4);
                            field<unsigned>(editor, 0x2fe0) = count;
                            using Rebuild = int(__stdcall*)(BYTE*);
                            reinterpret_cast<Rebuild>(Hooks::address(0x406e0))(editor + 0x23a0);
                        }
                        else
                            pixelsLoaded = false;
                    }
                }
                else
                    pixelsLoaded = false;
            }
        }
        field<unsigned>(editor, 0x3004) = accepted.landSeed;
        field<unsigned>(editor, 0x3008) = accepted.objectSeed;
        field<unsigned>(editor, 0x3018) = accepted.cavern;
        field<unsigned>(editor, 0x301c) = accepted.subtype;
        field<int>(editor, 0x303c) = accepted.variant;
        field<unsigned>(editor, 0x3034) =
            accepted.kind == 3 && !reloadPixels && placementKnown ? placedHoles : accepted.holes;
        field<unsigned>(editor, 0x5f54) = accepted.holes;
        field<int>(editor, 0x5fc8) = accepted.kind != 2;
        const bool png = accepted.kind == 3;
        if (png && field<int>(editor + 0x3f88, 0x128) != 0)
        {
            // Preserve its icon/animation as well as the view bit, without the derived
            // setter 48C680 which would convert the PNG into an unsent mono landscape.
            using Check = int(__thiscall*)(BYTE*, int, int);
            reinterpret_cast<Check>(Hooks::address(0x37a0))(editor + 0x3f88, 0, 0);
        }
        if (png)
            field<int>(editor, 0x40b0) = 0;
        else if (previousPNG)
        {
            // Native 480320 checks the edit-mode button when a small preview
            // replaces a PNG. Use its base setter without converting received pixels.
            using Check = int(__thiscall*)(BYTE*, int, int);
            reinterpret_cast<Check>(Hooks::address(0x37a0))(editor + 0x3f88, 1, 0);
            field<int>(editor, 0x40b0) = 1;
        }
        if (previousPNG != png)
            textureList(png, textureFrame(accepted));
        else
            field<int>(editor, 0x5fcc) = png;
        field<int>(editor, 0x5fc4) = accepted.border;
        auto border = editor + 0x4738;
        const auto shownBorder =
            (Config::optimisticUI ? transaction.requested(accepted) : accepted).border;
        if (field<int>(border, 0x128) != static_cast<int>(shownBorder))
        {
            // Native border subclass 48D140 delegates to the ten-frame 4037A0 animation.
            // Frame 0 is a tick (borders), frame 9 a cross (no borders), not frame 0/1.
            // Parent 5FC4 already matches the received state, so this causes no save.
            // Reconcile directly to the visible intention. Rendering the received old
            // border first would restart both transition animations on every density click.
            field<int>(editor, 0x5fc4) = shownBorder;
            SendMessage(field<HWND>(border, 0x20), BM_SETCHECK,
                shownBorder == 1 ? BST_CHECKED : BST_UNCHECKED, 0);
            field<int>(editor, 0x5fc4) = accepted.border;
        }
        for (auto item : std::array<std::pair<unsigned, unsigned>, 2>{
                 {{0x868, accepted.objects}, {0xb00, accepted.bridges}}})
        {
            auto object = editor + item.first;
            const auto count = frames(object);
            field<int>(object, 0x294) = item.second;
            if (count >= 2)
                frame(
                    object, std::min<unsigned>(count - 1, (item.second * (count - 1) + 50) / 100));
        }
        auto texture = editor + 0xd98;
        const auto count = frames(texture);
        // Only the PNG Custom list inserts a theme at 26; generated Level list does not.
        int selected = textureFrame(accepted);
        if (count && selected >= 0 && selected < static_cast<int>(count))
            frame(texture, selected);
        field<int>(editor + 0x5c78, 0x2dc) = accepted.holes;
        // Accepted pixels/presentation never turn into an editor save on Exit.
        field<int>(editor, 0x14c) = 0x28;
        field<int>(editor, 0x2584) = 0;
        field<int>(editor, 0x3038) = 0;
        if (reloadPixels && accepted.kind == 2)
        {
            const bool mono = field<int>(editor, 0x40b0) != 0;
            Config::log(
                "central map regeneration from received seed=%u objectseed=%u style=%u/%u mono=%d",
                accepted.landSeed, accepted.objectSeed, accepted.cavern, accepted.subtype, mono);
            if (mono)
            {
                // Native 480320 uses only 43E190 in edit mode. Defer the full colour
                // generator and its land.dat round trip until Preview mode is opened.
                MapPreview::generate(editor + 0x23a0, accepted.subtype, accepted.landSeed,
                    accepted.cavern, Hooks::address(0x3e190));
                field<unsigned>(editor, 0x3008) = accepted.objectSeed;
            }
            else
            {
                using Generate = void(__thiscall*)(BYTE*, unsigned, unsigned, unsigned, unsigned);
                // 43DAB0 may play sample 38 twice; the rebuild sound filter keeps one.
                reinterpret_cast<Generate>(Hooks::address(0x3dab0))(editor + 0x23a0,
                    accepted.landSeed, accepted.objectSeed, accepted.cavern, accepted.subtype);
            }
            // Neither renderer has a bool return contract.
            const auto length = field<unsigned>(editor, 0x3000);
            pixelsLoaded = field<void*>(editor, 0x2fe4) && length && length <= 64 * 1024 * 1024;
            editorColourReady = pixelsLoaded && !mono;
        }
        else if (reloadPixels && accepted.kind == 1)
            pixelsLoaded = loadCanvas();
        if (reloadPixels && accepted.kind == 3 && pixelsLoaded && accepted.holes &&
            accepted.palette <= 97)
        {
            PerformanceSpan elapsed("map PNG native placements");
            using Allocate = void*(__cdecl*)(size_t);
            using Release = void(__cdecl*)(void*);
            const auto bytes = field<unsigned>(editor, 0x3000);
            const auto width = field<unsigned>(editor, 0x2ff8),
                       height = field<unsigned>(editor, 0x2ffc);
            // Native Init 489E33/48A4F4 allocates the placement buffer at 2FE8 before
            // 48F080. Allocate it here too: the preceding 48E5C0 call does not.
            pixelsLoaded = width && height && uint64_t(width) * height == bytes;
            if (pixelsLoaded)
            {
                if (sameImage && pngPlacement && pngPlacement == field<void*>(editor, 0x2fe8) &&
                    pngPlacementBytes == bytes)
                    std::memcpy(pngPlacement, field<void*>(editor, 0x2fe4), bytes);
                else
                    pixelsLoaded = MapBuffer::prepare(field<void*>(editor, 0x2fe8),
                        field<void*>(editor, 0x2fe4), bytes,
                        reinterpret_cast<Allocate>(Hooks::address(0x1c0ae3)),
                        reinterpret_cast<Release>(Hooks::address(0x1c0ae8)));
                if (pixelsLoaded)
                {
                    pngPlacement = field<void*>(editor, 0x2fe8);
                    pngPlacementBytes = bytes;
                }
                else
                {
                    pngPlacement = nullptr;
                    pngPlacementBytes = 0;
                }
            }
            if (pixelsLoaded)
            {
                using Rebuild = int(__thiscall*)(BYTE*);
                reinterpret_cast<Rebuild>(Hooks::address(0x8f080))(editor);
            }
            else
                field<unsigned>(editor, 0x3034) =
                    0; // Draw the received base pixels, never an undersized old placement buffer.
        }
        if (reloadPixels && accepted.kind == 3 && pixelsLoaded && !accepted.holes)
        {
            // Native 48A5A0 -> 43DA70 restores the PNG palette when placements reach zero.
            const auto count = field<unsigned>(editor, 0x63d0);
            if (count <= 256)
            {
                memset(editor + 0x2be0, 0, 1024);
                memcpy(editor + 0x2be0, editor + 0x5fd0, count * 4);
                field<unsigned>(editor, 0x2fe0) = count;
            }
        }
        field<int>(editor, 0x14c) = 0x28;
        field<int>(editor, 0x2584) = 0;
        if (reloadPixels)
        {
            if (accepted.kind != 2)
                editorColourReady = pixelsLoaded;
            placementKnown = accepted.kind == 3 && pixelsLoaded && accepted.palette <= 97;
            placedHoles = placementKnown ? field<unsigned>(editor, 0x3034) : accepted.holes;
            if (!sameImage || !placementKnown || !placementCapacityState ||
                !MapForecast::same(*placementCapacityState, accepted))
            {
                placementCapacity = placementKnown ? measurePlacementCapacity() : std::nullopt;
                placementCapacityState =
                    placementCapacity ? std::optional<State>{accepted} : std::nullopt;
            }
            if (accepted.kind == 3 && pixelsLoaded && image)
            {
                pngImage = std::move(*image);
                pngBase = field<void*>(editor, 0x2fe4);
            }
            else
            {
                pngImage.clear();
                pngBase = nullptr;
                pngPlacement = nullptr;
                pngPlacementBytes = 0;
            }
        }
        const auto previousForecast = colourForecast;
        intentPresentation();
        const bool predictedPixels =
            colourForecast &&
            (!previousForecast || !MapForecast::same(*previousForecast, *colourForecast));
        if (reloadPixels)
            waterPreview(dragging ? dragPercent
                                  : (Config::optimisticUI ? transaction.requested(accepted).water
                                                          : accepted.water),
                true);
        if (reloadPixels && completion && pixelsLoaded && !generatedSoundPlayed)
            UiFeedback::mapGenerated();
        if (reloadPixels)
            shapeCompletion = false;
        rebuildingSound = false;
        editorPixelsReady = pixelsLoaded;
        for (size_t i = 0; i < controls.size(); ++i)
            if (validControl(i))
                InvalidateRect(field<HWND>(editor + controls[i].offset, 0x20), nullptr, FALSE);
        InvalidateRect(field<HWND>(editor + 0x23a0, 0x20), nullptr, FALSE);
        InvalidateRect(editorWindow, nullptr, FALSE);
        updating = false;
        availability(pixelsLoaded && allowInputs && Lobby::menuAllowed());
        // A queued click updates widgets, not terrain. Keep its cached PNG bitmap
        // until a received map actually changes placements/pixels.
        repaintEditor(reloadPixels || predictedPixels);
        Config::log(
            "map editor received presentation kind=%u style=%u/%u texture=%u water=%u objects=%u bridges=%u border_raw=%u holes=%u pixels=%d png_reused=%d",
            accepted.kind, accepted.cavern, accepted.subtype, accepted.texture, accepted.water,
            accepted.objects, accepted.bridges, accepted.border, accepted.holes, pixelsLoaded,
            sameImage);
    }

    void onAccepted()
    {
        if (!liveThumbnail() || !Lobby::menuAllowed())
            return;
        shapeCompletion = transaction.intention(Kind::Style).has_value();
        accepted = readMap();
        captureReceivedFile();
        dirty = true;
        const bool randomGenerated = transaction.randomMapPending();
        const bool matched = transaction.received(accepted) == MapQueue::Event::Confirmed;
        if (matched && randomGenerated && !liveEditor())
            UiFeedback::mapGenerated();
        Config::log(
            "received map kind=%u seed=%u objectseed=%u style=%u/%u texture=%u water=%u objects=%u bridges=%u border_raw=%u holes=%u confirmed=%d pending=%d",
            accepted.kind, accepted.landSeed, accepted.objectSeed, accepted.cavern,
            accepted.subtype, accepted.texture, accepted.water, accepted.objects, accepted.bridges,
            accepted.border, accepted.holes, matched, transaction.busy());
        if (matched)
            Lobby::menuNotice("HBC: map confirmed by the received map data.");
        if (liveEditor())
            PostMessage(editorWindow, applyMessage, 0, 0);
    }

    void advance()
    {
        const auto now = GetTickCount64();
        if (liveThumbnail())
        {
            const auto received = field<unsigned>(lobby, 0x39c78);
            const bool awaitingAcceptance =
                received == ~0u && field<void*>(lobby, 0x39c80) && field<void*>(thumbnail, 0x29614);
            if (receivingMap() || awaitingAcceptance)
                transaction.transferProgress(now, received, awaitingAcceptance);
        }
        const auto event = transaction.tick(
            now, accepted, [](const std::string& command) { return Lobby::mapSend(command); },
            !Lobby::mapDispatchReady());
        if (event == MapQueue::Event::Sent)
            Config::log("map queue sent phase=%u command=%s",
                static_cast<unsigned>(transaction.phase()), transaction.command().c_str());
        else if (event == MapQueue::Event::Timeout || event == MapQueue::Event::SendFailed ||
                 event == MapQueue::Event::Incompatible)
        {
            Roster::cancelNewMatch();
            Config::log("map queue stopped event=%u command=%s", static_cast<unsigned>(event),
                transaction.command().c_str());
            Lobby::menuNotice(
                event == MapQueue::Event::Timeout
                    ? "HBC: map update unconfirmed; queued changes cancelled, received map retained."
                : event == MapQueue::Event::Incompatible
                    ? "HBC: received map type changed; incompatible queued changes cancelled."
                    : "HBC: map command could not be sent; queued changes cancelled.");
            present(false);
        }
    }

    bool request(Kind kind, int desired, bool silent = false, bool right = false,
        std::optional<unsigned> seed = {})
    {
        if (!liveThumbnail() || !Lobby::mapReady())
            return false;
        if (kind == Kind::Random && (transaction.busy() || receivingMap()))
            return false;
        if (accepted.kind != 2 && transaction.intention(Kind::Style) &&
            (kind == Kind::Type || kind == Kind::Holes || kind == Kind::ReseedHole))
        {
            Lobby::menuNotice("HBC: wait for the generated map before changing PNG-only settings.");
            return false;
        }
        auto action = MapPolicy::request(kind, desired, transaction.inputState(accepted));
        if (!action)
        {
            Lobby::menuNotice("HBC: this map operation is unavailable for the received map.");
            return false;
        }
        std::optional<unsigned> placement;
        if (kind == Kind::ReseedObject)
        {
            // Choosing the seed locally makes the native preview deterministic before
            // HB replies. The explicit object selector applies that same seed.
            using Entropy = BOOLEAN(WINAPI*)(void*, ULONG);
            const auto random = reinterpret_cast<Entropy>(
                GetProcAddress(GetModuleHandleA("advapi32.dll"), "SystemFunction036"));
            unsigned value = GetTickCount() ^ GetCurrentProcessId();
            if (random)
                random(&value, sizeof(value));
            const auto previous = transaction.requested(accepted).objectSeed;
            placement = value == previous ? value + 1 : value;
        }
        if (!transaction.enqueue(kind, desired, accepted, GetTickCount64(), seed, placement))
        {
            Lobby::menuNotice(
                "HBC: wait for the cancelled map command's reply before another map change.");
            return false;
        }
        Config::log("map request command=%s kind=%u desired=%d received_seed=%u",
            action->command.c_str(), static_cast<unsigned>(kind), desired, accepted.landSeed);
        if (!silent)
        {
            if (kind == Kind::Random)
                UiFeedback::randomMap();
            else if (kind == Kind::Border)
                // Native 48D190 chooses the sound before the checkbox changes state.
                UiFeedback::sample(desired ? 2 : 5);
            else if (kind == Kind::Texture)
            {
                UiFeedback::sample(8); // Native 48BF40.
                if (liveEditor() && !field<int>(editor, 0x40b0))
                    UiFeedback::sample(0x14); // 48BF40 then 48F080 in preview mode.
            }
            else if (kind == Kind::Objects || kind == Kind::Bridges)
            {
                // Native 48C3E0/48C430 play the click before 48C350 refreshes the preview.
                UiFeedback::click(right);
                if (liveEditor() && !field<int>(editor, 0x40b0))
                    UiFeedback::sample(0x14);
            }
            else if (kind == Kind::Holes)
            {
                UiFeedback::click(right);
                // Native 48A5A0 uses a distinct sound when removing all placements.
                UiFeedback::sample(desired ? 0x14 : 0xe);
            }
            else if (kind == Kind::Style || kind == Kind::ReseedObject || kind == Kind::ReseedHole)
                UiFeedback::sample(0x14);
            else
                UiFeedback::click(right);
        }
        present(false);
        advance();
        return true;
    }

    void tick(bool editorTimer)
    {
        // Lobby timers must not drain a gameplay stream. The stock lobby already
        // pumps normally; only the visible modal editor needs our extra packet pump.
        if (editorTimer)
        {
            if (!liveEditor() || !IsWindowVisible(editorWindow) || !IsWindowEnabled(editorWindow))
                return;
        }
        else if (!liveThumbnail() || !IsWindowVisible(lobbyWindow) || !IsWindowEnabled(lobbyWindow))
            return;
        if (!Lobby::menuAllowed())
        {
            Maps::disable();
            return;
        }
        // Native settings refresh can disable the client thumbnail. HBC owns both
        // input paths: RMB opens a received-map view even during a scheme import;
        // LMB mutations still go through mapReady()/the sequential command queue.
        if (!opening && liveThumbnail())
            EnableWindow(thumbWindow, TRUE);
        if (editorTimer && !pumping)
        {
            pumping = true;
            Lobby::menuPump();
            pumping = false;
        }
        if (!liveThumbnail() || !Lobby::menuAllowed())
            return;
        advance();
        if (dirty && liveEditor() && !dragging)
            present(true);
        // Scheme completion may arrive without new map pixels. Reconcile input
        // availability here, keeping pure Preview independent of those commands.
        if (editorTimer && !updating)
            availability(editorPixelsReady && Lobby::menuAllowed());
    }

    LRESULT CALLBACK thumbProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(h, thumbProc, tag);
            thumbWindow = nullptr;
            return DefSubclassProc(h, msg, wp, lp);
        }
        if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK || msg == WM_RBUTTONDOWN ||
            msg == WM_RBUTTONDBLCLK)
        {
            if (!Lobby::menuAllowed())
                return DefSubclassProc(h, msg, wp, lp);
            if (msg == WM_LBUTTONDBLCLK)
                return 0;
            if (msg == WM_LBUTTONDOWN)
            {
                if (receivingMap())
                    return 0;
                // Native 4481B0 clears this prompt and notifies the client to accept
                // the downloaded map. Do not replace that click with another !map.
                if (field<void*>(thumbnail, 0x29614))
                    return DefSubclassProc(h, msg, wp, lp);
                if (InputModifiers::fine(static_cast<UINT>(wp)))
                {
                    Lobby::menuNotice("HBC: previous random map has no verified HB command.");
                    return 0;
                }
                request(Kind::Random, 0);
                return 0;
            }
            if (opening || liveEditor())
                return 0;
            if (!accepted.kind)
            {
                Lobby::menuNotice("HBC: this intrinsic map has no supported editor metadata.");
                return 0;
            }
            opening = true;
            using Open = int(__stdcall*)(BYTE*);
            reinterpret_cast<Open>(Hooks::address(0x4b250))(thumbnail);
            opening = false;
            configured = false;
            editor = nullptr;
            editorWindow = nullptr;
            return 0;
        }
        return DefSubclassProc(h, msg, wp, lp);
    }

    LRESULT CALLBACK childProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR index)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(h, childProc, tag);
            return DefSubclassProc(h, msg, wp, lp);
        }
        if (index >= controls.size() || !configured || !validControl(index))
            return DefSubclassProc(h, msg, wp, lp);
        const auto& spec = controls[index];
        auto object = editor + spec.offset;
        const auto intended = transaction.inputState(accepted);
        if (msg == WM_MOUSEMOVE || msg == WM_MOUSELEAVE)
        {
            const bool yes = msg == WM_MOUSEMOVE && IsWindowEnabled(h) && Lobby::menuAllowed();
            highlight(index, yes);
            if (yes)
            {
                TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, h, 0};
                TrackMouseEvent(&track);
            }
        }
        const bool left = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
        const bool right = msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK;
        const bool wheel = msg == WM_MOUSEWHEEL;
        // The two native shape handlers below separate private preview generation
        // from applying its exact style/seed through HB. Never call the native apply.
        if (spec.kind == Kind::Style && (left || right || wheel))
            return DefSubclassProc(h, msg, wp, lp);
        if (spec.kind == Kind::Water)
        {
            if (right && Lobby::menuAllowed() && !updating)
            {
                if (!dropPercent(intended))
                {
                    Lobby::menuNotice("HBC: this map height cannot use native water drops.");
                    return 0;
                }
                if (request(Kind::Water, waterDrops, true))
                {
                    auto samples = *reinterpret_cast<void***>(Hooks::address(0x2ac748));
                    if (samples)
                        UiFeedback::play(samples[0x1d]);
                    if (!field<int>(editor, 0x40b0))
                        UiFeedback::sample(0x14);
                }
                return 0;
            }
            if (left && Lobby::menuAllowed())
            {
                if (!Lobby::mapReady())
                    return 0;
                RECT rect{};
                GetClientRect(h, &rect);
                dragging = true;
                SetCapture(h);
                field<int>(object, 0x124) = 1;
                dragPercent = std::clamp<int>(rect.bottom - GET_Y_LPARAM(lp), 0, 100);
                waterPreview(dragPercent);
                auto samples = *reinterpret_cast<void***>(Hooks::address(0x2ac748));
                if (samples)
                    UiFeedback::play(samples[0x1d]); // Native CWaterLevel 4EEF80.
                Config::log("water drag started draft=%d received=%u", dragPercent, accepted.water);
                return 0;
            }
            if (msg == WM_MOUSEMOVE && dragging)
            {
                RECT rect{};
                GetClientRect(h, &rect);
                dragPercent = std::clamp<int>(rect.bottom - GET_Y_LPARAM(lp), 0, 100);
                waterPreview(dragPercent);
                return 0;
            }
            if (msg == WM_LBUTTONUP && dragging)
            {
                RECT rect{};
                GetClientRect(h, &rect);
                const int desired = std::clamp<int>(rect.bottom - GET_Y_LPARAM(lp), 0, 100);
                dragging = false;
                field<int>(object, 0x124) = 0;
                ReleaseCapture();
                waterPreview(Config::optimisticUI ? intended.water : accepted.water);
                Config::log("water drag released draft=%d received=%u", desired, accepted.water);
                if (desired != static_cast<int>(intended.water))
                    if (request(Kind::Water, desired, true) && !field<int>(editor, 0x40b0))
                        UiFeedback::sample(0x14);
                return 0;
            }
            if (msg == WM_CAPTURECHANGED && dragging)
            {
                dragging = false;
                field<int>(object, 0x124) = 0;
                waterPreview(Config::optimisticUI ? intended.water : accepted.water);
            }
            if (right || wheel)
                return 0;
        }
        if (left || right || wheel)
        {
            if (!Lobby::menuAllowed() || updating)
                return 0;
            int steps = right ? -1 : 1;
            if (wheel)
            {
                auto& remainder = wheels[index];
                remainder += GET_WHEEL_DELTA_WPARAM(wp);
                steps = (spec.kind == Kind::Texture ? -1 : 1) * remainder / WHEEL_DELTA;
                remainder %= WHEEL_DELTA;
                if (!steps)
                    return 0;
            }
            int desired = 0;
            if (spec.kind == Kind::Style)
            {
                if (wheel)
                    return 0;
                desired =
                    field<unsigned>(object, 0x134) + 4 * (field<unsigned>(object, 0x140) != 0);
            }
            else if (spec.kind == Kind::Border)
            {
                if (wheel)
                    return 0;
                if (right)
                {
                    if (intended.border == 0)
                        Lobby::menuNotice("HBC: disable the full border before changing the roof.");
                    else if (intended.kind == 3)
                        request(Kind::Type, intended.cavern ? 0 : 1, false, true);
                    else
                        Lobby::menuNotice(
                            "HBC: this roof click edits map pixels; HB has no verified equivalent command.");
                    return 0;
                }
                desired = intended.border ? 0 : 1;
            }
            else if (spec.kind == Kind::Objects || spec.kind == Kind::Bridges)
            {
                desired = spec.kind == Kind::Objects ? intended.objects : intended.bridges;
                for (int j = 0; j < std::abs(steps); ++j)
                {
                    auto next = densityStep(desired, frames(object), steps > 0 ? 1 : -1, !wheel);
                    if (!next)
                        return 0;
                    desired = *next;
                }
            }
            else if (spec.kind == Kind::Texture)
            {
                if (!wheel && (LOWORD(wp) & MK_CONTROL))
                {
                    Lobby::menuNotice(
                        "HBC: texture thinning has no verified HostingBuddy command.");
                    return 0;
                }
                // Preserve the native texture list and retro/modern index distinction.
                int selected = textureFrame(intended);
                const int count = frames(object);
                selected += steps;
                if (count < 2)
                    return 0;
                if (wheel)
                    selected = std::clamp(selected, 0, count - 1);
                else
                    selected = (selected % count + count) % count;
                desired = textureIndex(selected, intended);
                if (desired < 0)
                {
                    selected += steps > 0 ? 1 : -1;
                    desired = textureIndex(selected, intended);
                }
                if (desired == static_cast<int>(intended.texture))
                    return 0;
            }
            else if (spec.kind == Kind::Holes)
            {
                if (!placementKnown || placedHoles > 255)
                    return 0;
                // Native 4DF080/4DF400/4DF560: coarse presets; Shift moves one.
                const auto placement = transaction.intention(Kind::Holes);
                const int capacity =
                    placementCapacity.value_or(accepted.holes > placedHoles ? placedHoles : 255);
                desired = std::min<int>(placement ? placement->desired : placedHoles, capacity);
                for (int j = 0; j < std::abs(steps); ++j)
                {
                    const auto next = MapEditorPolicy::placementStep(desired, capacity,
                        steps > 0 ? 1 : -1, InputModifiers::fine(LOWORD(wp)), !wheel);
                    if (!next)
                    {
                        if (!wheel)
                            UiFeedback::click(right);
                        // The numeric wheel does not notify at its own zero endpoint.
                        // An attempted increase clipped by PNG geometry does notify.
                        if (!wheel || desired || steps > 0)
                        {
                            UiFeedback::sample(0x53);
                            if (!desired)
                                UiFeedback::sample(0xe);
                        }
                        if (!j)
                            return 0;
                        break;
                    }
                    desired = *next;
                }
            }
            else if (spec.kind == Kind::ReseedObject)
            {
                if (wheel || right || InputModifiers::fine(LOWORD(wp)))
                    return 0;
                if (!MapEditorPolicy::redistribute(intended.kind, field<int>(editor, 0x40b0) != 0,
                        intended.palette, placementKnown ? placedHoles : 0))
                    return 0;
                request(intended.kind == 3 ? Kind::ReseedHole : Kind::ReseedObject, 0);
                return 0;
            }
            if ((spec.kind == Kind::Objects && desired == static_cast<int>(intended.objects)) ||
                (spec.kind == Kind::Bridges && desired == static_cast<int>(intended.bridges)) ||
                (spec.kind == Kind::Holes && desired == static_cast<int>(intended.holes)))
            {
                // Native 48C490 gives boundary feedback only in colour preview.
                if (wheel && !field<int>(editor, 0x40b0) && accepted.kind != 3)
                    UiFeedback::sample(0x53);
                return 0;
            }
            const bool previewWheel = wheel && !field<int>(editor, 0x40b0) &&
                                      (spec.kind == Kind::Objects || spec.kind == Kind::Bridges ||
                                          spec.kind == Kind::Holes);
            if (previewWheel)
            {
                if (request(spec.kind, desired, true, right))
                    UiFeedback::sample(spec.kind == Kind::Holes && !desired ? 0xe : 0x14);
            }
            else
                request(spec.kind, desired, wheel && spec.kind != Kind::Texture, right);
            return 0;
        }
        // Consume alternate mutation paths. Hover, paint and text remain native.
        if (msg == WM_KEYDOWN || msg == WM_CHAR || msg == BM_CLICK || msg == WM_LBUTTONUP ||
            msg == WM_RBUTTONUP)
            return 0;
        return DefSubclassProc(h, msg, wp, lp);
    }

    LRESULT CALLBACK viewerProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(h, viewerProc, viewerTag);
            return DefSubclassProc(h, msg, wp, lp);
        }
        const bool left = msg == WM_LBUTTONDOWN || msg == WM_LBUTTONDBLCLK;
        const bool key = msg == WM_KEYDOWN && (wp == VK_SPACE || wp == VK_RETURN);
        if (left || key)
        {
            if (!configured || !liveEditor() || !Lobby::menuAllowed() || updating ||
                !editorPixelsReady || accepted.kind != 2 || !IsWindowEnabled(h))
                return 0;
            if (key && (lp & (1L << 30)))
                return 0;
            const bool mono = field<int>(editor + 0x3f88, 0x128) == 0;
            // Call the pure base-checkbox presentation setter. The map subclass 48C680
            // turns a PNG into a local mono landscape, which cannot be applied to HB.
            using Check = int(__thiscall*)(BYTE*, int, int);
            reinterpret_cast<Check>(Hooks::address(0x37a0))(editor + 0x3f88, mono ? 1 : 0, 0);
            // Base 4037A0 changes the icon only; native DDX normally synchronizes 40B0.
            // Our consumed WM_COMMAND bypasses DDX, so synchronize this view bit here.
            field<int>(editor, 0x40b0) = mono ? 1 : 0;
            auto samples = *reinterpret_cast<void***>(Hooks::address(0x2ac748));
            if (samples)
                UiFeedback::play(samples[mono ? 0xb : 0xe]);
            present(false, true, false);
            field<int>(editor + 0x23a0, 0xdc) = 0;
            field<int>(editor + 0x23a0, 0xe0) = 0;
            InvalidateRect(field<HWND>(editor + 0x23a0, 0x20), nullptr, FALSE);
            availability(editorPixelsReady && Lobby::menuAllowed());
            Config::log("map pure preview toggled mono=%d received_kind=%u", mono, accepted.kind);
            return 0;
        }
        if (msg == WM_RBUTTONDOWN || msg == WM_RBUTTONDBLCLK || msg == WM_RBUTTONUP ||
            msg == WM_LBUTTONUP || msg == BM_CLICK || msg == BM_SETCHECK || msg == WM_CHAR)
            return 0;
        return DefSubclassProc(h, msg, wp, lp);
    }

    HWND wheelTarget(POINT point)
    {
        if (!configured || !liveEditor() || !IsWindowVisible(editorWindow) ||
            !IsWindowEnabled(editorWindow) || !Lobby::menuAllowed())
            return nullptr;
        DWORD foregroundProcess = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foregroundProcess);
        if (foregroundProcess != GetCurrentProcessId())
            return nullptr;
        for (size_t i = 0; i < controls.size(); ++i)
        {
            const auto kind = controls[i].kind;
            if (kind != Kind::Objects && kind != Kind::Bridges && kind != Kind::Texture &&
                kind != Kind::Holes)
                continue;
            if (!validControl(i))
                continue;
            const HWND child = field<HWND>(editor + controls[i].offset, 0x20);
            RECT bounds{};
            if (IsWindowVisible(child) && IsWindowEnabled(child) && GetWindowRect(child, &bounds) &&
                PtInRect(&bounds, point))
                return child;
        }
        return nullptr;
    }

    LRESULT CALLBACK lowLevelWheelProc(int code, WPARAM wp, LPARAM lp)
    {
        if (code == HC_ACTION && wp == WM_MOUSEWHEEL && lp && GetCurrentThreadId() == thread)
        {
            const auto& event = *reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
            const HWND target = wheelTarget(event.pt);
            if (target && WindowFromPoint(event.pt) == target)
            {
                const short delta = static_cast<short>(HIWORD(event.mouseData));
                const WORD keys = ((GetAsyncKeyState(VK_SHIFT) & 0x8000) ? MK_SHIFT : 0) |
                                  ((GetAsyncKeyState(VK_CONTROL) & 0x8000) ? MK_CONTROL : 0);
                const WPARAM wheel = MAKEWPARAM(keys, static_cast<WORD>(delta));
                const LPARAM point = MAKELPARAM(event.pt.x, event.pt.y);
                // Suppress the original event only after queueing its replacement.
                if (PostMessageW(target, WM_MOUSEWHEEL, wheel, point))
                    return 1;
            }
        }
        return CallNextHookEx(lowLevelWheelHook, code, wp, lp);
    }

    LRESULT CALLBACK editorProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            if (lowLevelWheelHook)
            {
                UnhookWindowsHookEx(lowLevelWheelHook);
                lowLevelWheelHook = nullptr;
            }
            KillTimer(h, tag);
            RemoveWindowSubclass(h, editorProc, tag);
            configured = false;
            editorPixelsReady = false;
            editorColourReady = false;
            placementKnown = false;
            placementCapacity.reset();
            placementCapacityState.reset();
            editorWindow = nullptr;
            editor = nullptr;
            dragging = false;
            previewShown = false;
            previewFromPng = false;
            colourForecast.reset();
            pngImage.clear();
            pngBase = pngPlacement = nullptr;
            pngPlacementBytes = 0;
            wheels = {};
            hovered = {};
        }
        else if (msg == WM_TIMER && wp == tag)
        {
            tick(true);
            return 0;
        }
        else if (msg == applyMessage)
        {
            if (dirty && !dragging)
                present(true);
            return 0;
        }
        else if (msg == WM_KEYDOWN && wp == 'F')
            return 0; // Native shortcut toggles hidden pixel fill.
        else if (msg == WM_NOTIFY && lp)
        {
            const auto& hdr = *reinterpret_cast<NMHDR*>(lp);
            if ((hdr.idFrom == 0x507 || hdr.idFrom == 0x50b) && hdr.code == static_cast<UINT>(-5))
                return 0;
            if (hdr.idFrom == 0x6f4 && static_cast<unsigned short>(hdr.code) == 0xd8f0)
                return 0;
            if (hdr.idFrom == 0x511 && hdr.code == 0x300)
            {
                // Name edits only update the native filename cache/buttons. They do not
                // load a file; reapply our availability after the native button toggles.
                const auto result = DefSubclassProc(h, msg, wp, lp);
                availability(Lobby::menuAllowed());
                return result;
            }
        }
        else if (msg == WM_COMMAND)
        {
            auto id = LOWORD(wp);
            if (id == 0x512)
            {
                saveReceived();
                return 0;
            }
            if (id == 0x50b)
            {
                return 0; // viewerProc owns the pure view toggle; no native pixel conversion.
            }
            if (id != 0xbf68 && id != IDCANCEL)
                return 0;
        }
        return DefSubclassProc(h, msg, wp, lp);
    }

    LRESULT CALLBACK lobbyProc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            KillTimer(h, tag);
            RemoveWindowSubclass(h, lobbyProc, tag);
            Maps::reset();
        }
        else if (msg == WM_TIMER && wp == tag)
        {
            tick(false);
            return 0;
        }
        return DefSubclassProc(h, msg, wp, lp);
    }

    BYTE* __stdcall ctorHook(BYTE* object, void* parent)
    {
        auto result = originalCtor(object, parent);
        // The modal wrapper keeps opening=true until the user closes its dialog.
        // PNG reloads also construct a temporary native editor with a null parent.
        // Never replace the primary dialog's binding with that parsing helper.
        if (opening && !editor && parent == lobby && Lobby::menuAllowed(parent))
        {
            editor = result;
            configured = false;
            Config::log("owned map editor constructed object=%p", result);
        }
        return result;
    }

    void __fastcall fileChoiceOnly(void*, void*)
    {
        // The native filename browser's double-click callback normally calls 48F2D0
        // directly, bypassing WM_COMMAND. In HB it chooses an export name only.
    }

    int __fastcall initHook(void* object, void* edx)
    {
        int result = originalInit(object, edx);
        if (object != editor)
            return result;
        editorWindow = field<HWND>(editor, 0x20);
        if (!liveEditor() || !SetWindowSubclass(editorWindow, editorProc, tag, 0))
            return result;
        if (field<void*>(editor + 0x4c48, 0x458) == Hooks::address(0x8f2d0))
            field<void*>(editor + 0x4c48, 0x458) = reinterpret_cast<void*>(fileChoiceOnly);
        unsigned count = 0;
        for (size_t i = 0; i < controls.size(); ++i)
            if (validControl(i) && SetWindowSubclass(field<HWND>(editor + controls[i].offset, 0x20),
                                       childProc, tag, i))
                ++count;
        const auto viewer = GetDlgItem(editorWindow, 0x50b);
        const bool viewBound = viewer && SetWindowSubclass(viewer, viewerProc, viewerTag, 0);
        configured = count == controls.size() && viewBound;
        if (lowLevelWheelHook)
        {
            UnhookWindowsHookEx(lowLevelWheelHook);
            lowLevelWheelHook = nullptr;
        }
        HMODULE module = nullptr;
        if (configured && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                                 GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                              reinterpret_cast<LPCWSTR>(&lowLevelWheelProc), &module))
            lowLevelWheelHook = SetWindowsHookExW(WH_MOUSE_LL, lowLevelWheelProc, module, 0);
        accepted = readMap();
        // Native 488F03 selects edit mode for non-PNG maps on every opening.
        // Our consumed WM_COMMAND bypasses its DDX, so synchronize both values.
        const int mono = accepted.kind == 3 ? 0 : 1;
        using Check = int(__thiscall*)(BYTE*, int, int);
        reinterpret_cast<Check>(Hooks::address(0x37a0))(editor + 0x3f88, mono, 0);
        field<int>(editor, 0x40b0) = mono;
        captureReceivedFile();
        dirty = false;
        previewShown = false;
        // Native init prepares the mono draft, not always a colour bitmap. Build the
        // received map before the first view toggle; opening adds no completion sound.
        present(true, true, false);
        availability(configured && Lobby::menuAllowed());
        SetTimer(editorWindow, tag, 100, nullptr);
        Config::log("map editor initialized controls=%u/%u HWND=%p wheel_hook=%d", count,
            static_cast<unsigned>(controls.size()), editorWindow, lowLevelWheelHook != nullptr);
        return result;
    }

    int __fastcall exitHook(void* object, void* edx)
    {
        if (object != editor)
            return originalExit(object, edx);
        // Keep the closing editor's artwork until its HWND/render tree is destroyed.
        // Clearing 156 before EndDialog would hide the girder in the last frame.
        field<int>(editor, 0x14c) = 0x28;
        field<int>(editor, 0x2584) = 0;
        auto target = Hooks::address(0x47a20);
        auto nativeObject = editor;
        __asm__ volatile("push $0x28; call *%1"
            : "+S"(nativeObject)
            : "r"(target)
            : "eax", "ecx", "edx", "memory", "cc");
        Config::log("map editor exit: no local map save");
        return 0;
    }

    int __stdcall loadHook(BYTE* object, const char* filename)
    {
        int result = originalLoad(object, filename);
        if (result && object == thumbnail && filename && !strcmp(filename, "data\\current.thm"))
            onAccepted();
        return result;
    }

    int shapeInput(void* object, UINT flags, bool right)
    {
        if (!configured || !liveEditor())
            return -1;
        for (size_t i = 0; i < 8; ++i)
            if (object == editor + controls[i].offset)
            {
                Config::log("map shape handler control=%x index=%u flags=%x right=%d",
                    controls[i].id, static_cast<unsigned>(i), flags, right);
                if (Lobby::menuAllowed() && right)
                    request(Kind::Style, static_cast<int>(i), false, true,
                        field<unsigned>(static_cast<BYTE*>(object), 0x138));
                return 0;
            }
        return -1;
    }

    int __fastcall shapeLeftHook(void* object, void* edx, UINT flags, int x, int y)
    {
        if (shapeInput(object, flags, false) >= 0)
        {
            if (!Lobby::menuAllowed())
                return 0;
            // 4801A0 only generates the small preview unless MK_RBUTTON is set.
            // Keep that local preview, suppress the native call to 480320, then use HB.
            auto preview = static_cast<BYTE*>(object);
            const auto beforeSeed = field<unsigned>(preview, 0x138),
                       beforePixels = MapPreview::pixels(preview);
            const auto busy = field<unsigned>(Hooks::address(0x4ace28), 0);
            const bool prepared =
                !busy && MapPreview::prepareClick(preview, [](BYTE* state, unsigned seed) {
                    MapPreview::initialize(state, seed, Hooks::address(0x47dd0));
                });
            const int result = originalShapeLeft(object, edx, flags & ~MK_RBUTTON, x, y);
            present(false);
            Config::log(
                "map private preview seed=%u->%u pixels=%08x->%08x cache_ready=%d busy=%u index=%u",
                beforeSeed, field<unsigned>(preview, 0x138), beforePixels,
                MapPreview::pixels(preview), prepared, busy, field<unsigned>(preview, 0x120));
            if (flags & MK_RBUTTON)
                shapeInput(object, flags, true);
            return result;
        }
        return originalShapeLeft(object, edx, flags, x, y);
    }

    int __fastcall shapeRightHook(void* object, void* edx, UINT flags, int x, int y)
    {
        if (shapeInput(object, flags, true) >= 0)
            return 0;
        return originalShapeRight(object, edx, flags, x, y);
    }
}

extern "C"
{
    void* hbcMapOriginalSound = nullptr;
    void *hbcMapOriginalGenerateFile = nullptr, *hbcMapOriginalReadFile = nullptr;
    void* hbcMapOriginalGeneratePng = nullptr;

    __attribute__((force_align_arg_pointer)) const char* hbcMapForecastPath(const char* original)
    {
        if (forecastRendering && GetCurrentThreadId() == thread && !forecastFile.empty() &&
            MapForecast::landscapePath(original))
            return forecastFile.c_str();
        return original;
    }

    __attribute__((force_align_arg_pointer)) bool hbcMapFilterSound(void* sample, DWORD* result)
    {
        if (!rebuildingSound || GetCurrentThreadId() != thread)
            return false;
        const auto samples = *reinterpret_cast<void***>(Hooks::address(0x2ac748));
        if (!samples)
            return false;
        if (sample == samples[0x38])
        {
            if (!generatedSoundPlayed)
            {
                generatedSoundPlayed = true;
                return false;
            }
        }
        else if (sample != samples[0x14] && sample != samples[8])
            return false;
        // Same result as native 5996E0 with DirectSound disabled. Do not run its
        // SetCurrentPosition/Play path again, and preserve its EDI output contract.
        *result = *reinterpret_cast<DWORD*>(Hooks::address(0x4ac8a0));
        return true;
    }

    __attribute__((naked)) void hbcMapSoundHook()
    {
        __asm__ volatile(
            "pushfl; pushal; push %edi; push 44(%esp); call _hbcMapFilterSound; add $8,%esp; test %al,%al; jnz 1f;"
            "popal; popfl; jmp *_hbcMapOriginalSound;"
            "1: popal; popfl; mov %edi,%eax; ret $8;");
    }
}

void Maps::install()
{
    Hooks::prepare(
        0x88130, reinterpret_cast<void*>(ctorHook), reinterpret_cast<void**>(&originalCtor));
    Hooks::prepare(
        0x88cc0, reinterpret_cast<void*>(initHook), reinterpret_cast<void**>(&originalInit));
    Hooks::prepare(
        0x8dab0, reinterpret_cast<void*>(exitHook), reinterpret_cast<void**>(&originalExit));
    Hooks::prepare(
        0x4bc50, reinterpret_cast<void*>(loadHook), reinterpret_cast<void**>(&originalLoad));
    Hooks::prepare(0x801a0, reinterpret_cast<void*>(shapeLeftHook),
        reinterpret_cast<void**>(&originalShapeLeft));
    Hooks::prepare(0x80320, reinterpret_cast<void*>(shapeRightHook),
        reinterpret_cast<void**>(&originalShapeRight));
    Hooks::prepare(0x1996e0, reinterpret_cast<void*>(hbcMapSoundHook), &hbcMapOriginalSound);
    Hooks::prepare(
        0x179580, reinterpret_cast<void*>(hbcMapGenerateFileHook), &hbcMapOriginalGenerateFile);
    Hooks::prepare(
        0x1791f0, reinterpret_cast<void*>(hbcMapGeneratePngHook), &hbcMapOriginalGeneratePng);
    Hooks::prepare(0xdfa70, reinterpret_cast<void*>(hbcMapReadFileHook), &hbcMapOriginalReadFile);
}

void Maps::bind(BYTE* object)
{
    if (!Lobby::menuAllowed(object))
    {
        disable();
        return;
    }
    if (lobby && lobby != object)
        reset();
    if (lobby == object && liveThumbnail())
    {
        field<DWORD>(thumbnail, 0x29620) = 1;
        availability(Lobby::menuAllowed());
        return;
    }
    lobby = object;
    thumbnail = object + 0x10538;
    lobbyWindow = field<HWND>(object, 0x20);
    thumbWindow = field<HWND>(thumbnail, 0x20);
    thread = GetCurrentThreadId();
    if (!liveThumbnail() || !SetWindowSubclass(thumbWindow, thumbProc, tag, 0) ||
        !SetWindowSubclass(lobbyWindow, lobbyProc, tag, 0))
    {
        reset();
        return;
    }
    savedInput = field<DWORD>(thumbnail, 0x29620);
    field<DWORD>(thumbnail, 0x29620) = 1;
    savedThumbnailEnabled = IsWindowEnabled(thumbWindow) != FALSE;
    EnableWindow(thumbWindow, TRUE);
    // random generation remains disabled; our subclass consumes the input.
    accepted = readMap();
    captureReceivedFile();
    SetTimer(lobbyWindow, tag, 100, nullptr);
    Config::log("map thumbnail bound HWND=%p kind=%u random=%u", thumbWindow, accepted.kind,
        field<BYTE>(thumbnail, 0x29604));
}

void Maps::disable()
{
    transaction.reset();
    if (dragging)
    {
        dragging = false;
        if (liveEditor())
            field<int>(editor + 0x2260, 0x124) = 0;
        ReleaseCapture();
    }
    present(false, false);
    availability(false);
    if (liveThumbnail())
    {
        field<DWORD>(thumbnail, 0x29620) = savedInput;
        EnableWindow(thumbWindow, savedThumbnailEnabled);
    }
}

void Maps::reset()
{
    disable();
    if (lowLevelWheelHook)
    {
        UnhookWindowsHookEx(lowLevelWheelHook);
        lowLevelWheelHook = nullptr;
    }
    if (IsWindow(thumbWindow))
        RemoveWindowSubclass(thumbWindow, thumbProc, tag);
    if (IsWindow(lobbyWindow))
    {
        KillTimer(lobbyWindow, tag);
        RemoveWindowSubclass(lobbyWindow, lobbyProc, tag);
    }
    lobby = nullptr;
    thumbnail = nullptr;
    lobbyWindow = nullptr;
    thumbWindow = nullptr;
    thread = 0;
    accepted = {};
    receivedFile.clear();
    dirty = false;
}

bool Maps::busy()
{
    return transaction.busy();
}

bool Maps::awaitingReply()
{
    return transaction.awaitingReply();
}

bool Maps::blocksCommands()
{
    return transaction.blocksCommands();
}

void Maps::chat(std::string_view envelope)
{
    const auto before = transaction.phase();
    const bool awaiting = transaction.awaitingReply();
    auto result = transaction.chat(envelope);
    if (before != transaction.phase() || awaiting != transaction.awaitingReply())
        Config::log("map queue reply phase=%u->%u text=%.*s", static_cast<unsigned>(before),
            static_cast<unsigned>(transaction.phase()), static_cast<int>(envelope.size()),
            envelope.data());
    if (result == MapQueue::Event::Rejected)
    {
        Roster::cancelNewMatch();
        Config::log("map request rejected by server: %.*s", static_cast<int>(envelope.size()),
            envelope.data());
        Lobby::menuNotice(
            "HBC: bot rejected the map request; queued changes cancelled, received map retained.");
        present(false);
    }
}

void Maps::cancel()
{
    Roster::cancelNewMatch();
    transaction.cancel();
    present(false);
}

void Maps::intrinsicReceived()
{
    onAccepted();
}

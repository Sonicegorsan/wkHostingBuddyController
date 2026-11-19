#include "Lobby.h"
#include "Maps.h"
#include "Hooks.h"
#include "Config.h"
#include "Selection.h"
#include "Settings.h"
#include "Ownership.h"
#include "Options.h"
#include "Weapons.h"
#include "Cheats.h"
#include "UiFeedback.h"
#include "Extended.h"
#include "Teams.h"
#include "InputModifiers.h"
#include "SchemeImport.h"
#include "Schemes.h"
#include "Roster.h"
#include "AgainButton.h"
#include "FrontendMetrics.h"
#include "Performance.h"
#include "TeardownGuard.h"
#include "RosterPolicy.h"
#include "Hosting.h"
#include "LobbyExit.h"
#include <commctrl.h>
#include <cstring>
#include <string>
#include <array>
#include <stdexcept>

extern "C" void hbcLobbyLeaveHook();

// Profile: W:A 3.8.1, version/layout/RVA signatures checked before installing hooks.
// Addresses are RVAs relative to the loaded executable.
namespace
{
    constexpr DWORD clientVtable = 0x25c810, numericVtable = 0x255d80, cycleVtable = 0x25fc40;
    constexpr DWORD modifiable = 0x2a8, value = 0x2dc;
    constexpr UINT chatId = 1002;
    constexpr UINT_PTR subclassId = 0x484243;

    struct Control
    {
        Settings::Kind kind;
        const char* name;
        DWORD offset;
        UINT id;
        DWORD table;
        unsigned count;
        const char* inactive;
        const char* enabled;
        int hostX, hostY;
    };

    constexpr std::array<Control, 6> controls{
        {{Settings::Kind::TurnTime, "turntime", 0x3b92c, 1550, 0x2a965c, 9,
             "graphics\\hostjoinscreen\\turntime\\%s.bmp",
             "graphics\\hostjoinscreen\\turntime\\%s_btn.bmp", 2, 18},
            {Settings::Kind::RoundTime, "roundtime", 0x3b630, 1549, 0x2a96a8, 14,
                "graphics\\hostjoinscreen\\roundtime\\%s.bmp",
                "graphics\\hostjoinscreen\\roundtime\\%s_btn.bmp", 2, 14},
            {Settings::Kind::Energy, "energy", 0x3b334, 1546, 0x2a96e0, 9,
                "graphics\\hostjoinscreen\\wormenergy\\%s.bmp",
                "graphics\\hostjoinscreen\\wormenergy\\%s_btn.bmp", 7, 6},
            {Settings::Kind::Wins, "wins", 0x3bedc, 1548, 0, 0,
                "graphics\\hostjoinscreen\\winsrequired\\%s.bmp",
                "graphics\\hostjoinscreen\\winsrequired\\%s_btn.bmp", 0, 0},
            {Settings::Kind::WormSelect, "wormselect", 0x3bc28, 1555, 0, 0,
                "graphics\\hostjoinscreen\\WormSelect%s.bmp",
                "graphics\\hostjoinscreen\\WormSelect%s_btn.bmp", 0, 0},
            {Settings::Kind::Teleport, "teleport", 0x3c190, 7020, 0, 0,
                "graphics\\hostjoinscreen\\Teleport\\teleportin%s.bmp",
                "graphics\\hostjoinscreen\\Teleport\\teleportin%s_btn.bmp", 0, 0}}};

    struct ControlState
    {
        int wheel = 0;
        std::array<char, 256> sprite{};
        bool changed = false;
        int transparency = 0, x = 0, y = 0;
        DWORD transparentBlit = 1;
    };

    std::array<ControlState, controls.size()> states{};
    enum class Mode
    {
        Off,
        Draft,
        Live
    };
    void begin(BYTE* object, Mode requested);
    Mode mode = Mode::Off;
    BYTE* screen = nullptr;
    HWND dialog = nullptr;
    DWORD uiThread = 0;
    CommandQueue::Queue queue;
    uint64_t transportSentAt = 0;
    bool transportSent = false;

    bool transportReady()
    {
        const auto now = GetTickCount64();
        return !transportSent || (now >= transportSentAt && now - transportSentAt >= 500);
    }

    bool presenting = false, dispatching = false, presentationDirty = false;
    bool tearingDown = false;
    bool leaving = false;
    constexpr UINT_PTR queueTimer = 0x484251;
    constexpr std::array<DWORD, 6> controlRvas{
        0x48daf6, 0x48daf7, 0x48daf5, 0x48daf8, 0x48dae9, 0x48daf4};
    void refreshPresentation();
    void presentRoot();
    void dispatch();
    void queueEvent(CommandQueue::Event event, const CommandQueue::Request& r);
    bool send(const std::string& command);
    void finishedControls();
    bool finishedCommand(WPARAM wp, LPARAM lp);
    bool finishedPending = false;
    ULONGLONG finishedSince = 0;
    SchemeImport::Bytes sentScheme{};
    SchemeImport::RoundBaseline roundScheme;
    bool hasSentScheme = false;
    Ownership::Gate ownership;
    Ownership::Gate roundOwnership;
    bool roundTicket = false, returningEntry = false, roundSuppressed = false;
    volatile LONG gameRunning = 0;
    bool autoSuppressed = false;
    BYTE* entering = nullptr;
    ULONGLONG enteredSince = 0;
    volatile LONG lobbyPresent = 0;

    template <class T> T& field(BYTE* object, DWORD offset)
    {
        return *reinterpret_cast<T*>(object + offset);
    }

    using Commands = int(__fastcall*)(void*, void*, char**, char**);
    Commands originalCommands = nullptr;
    using Click = LRESULT(__fastcall*)(void*, void*, UINT, int, int);
    Click originalLeft = nullptr, originalRight = nullptr;
    Click originalCycleLeft = nullptr, originalCycleRight = nullptr;
    using Wheel = LRESULT(__fastcall*)(void*, void*, UINT, int, int, int);
    Wheel originalWheel = nullptr;
    Wheel originalCycleWheel = nullptr;
    using Destroy = void*(__fastcall*)(void*, void*, char);
    Destroy originalDestroy = nullptr;
    using Construct = BYTE*(__stdcall*)(BYTE*, int);
    Construct originalConstruct = nullptr;
    using Init = int(__fastcall*)(void*, void*);
    Init originalInit = nullptr;
    Init originalReadyVisibility = nullptr;
    using Go = int(__fastcall*)(void*, void*);
    Go originalGo = nullptr;
    using EndConstruct = BYTE*(__stdcall*)(BYTE*);
    EndConstruct originalEndConstruct = nullptr;
    EndConstruct originalFinishedConstruct = nullptr;
    Init originalFinishedInit = nullptr;
    Destroy originalFinishedDestroy = nullptr;
    using FinishedPump = int(__stdcall*)(BYTE*);
    FinishedPump originalFinishedPump = nullptr;
    Init originalEndInit = nullptr, originalEndRefresh = nullptr;
    Init originalListReady = nullptr;
    Go originalEndGo = nullptr;
    Destroy originalEndDestroy = nullptr;

    bool isClient(BYTE* object)
    {
        return field<void*>(object, 0) == Hooks::address(clientVtable);
    }

    bool isEnd(BYTE* object)
    {
        return object && field<void*>(object, 0) == Hooks::address(0x25c238);
    }

    bool isFinished(BYTE* object)
    {
        return object && field<void*>(object, 0) == Hooks::address(0x25bff8);
    }

    void local(const char* text)
    {
        if (!screen || !dialog || !IsWindow(dialog))
            return;
        std::string message = "SYS:HBC:ALL:";
        message += text;
        using Display = int(__stdcall*)(int, char*);
        reinterpret_cast<Display>(Hooks::address(0x93cb0))(
            reinterpret_cast<int>(screen + 0x10318), message.data());
    }

    bool validControl(size_t index)
    {
        if (!screen || !isClient(screen))
            return false;
        const auto& spec = controls[index];
        auto object = screen + spec.offset;
        return field<void*>(object, 0) ==
                   Hooks::address(spec.count ? numericVtable : cycleVtable) &&
               IsWindow(field<HWND>(object, 0x20)) &&
               GetDlgCtrlID(field<HWND>(object, 0x20)) == static_cast<int>(spec.id);
    }

    void frame(size_t index, bool enabled)
    {
        if (!screen)
            return;
        const auto& spec = controls[index];
        auto& state = states[index];
        auto control = screen + spec.offset;
        auto format = reinterpret_cast<char*>(control + 0x157);
        if (enabled && !state.changed && strcmp(format, spec.inactive) == 0)
        {
            memcpy(state.sprite.data(), format, state.sprite.size());
            state.transparency = field<int>(control, 0x294);
            state.transparentBlit = field<DWORD>(control, 0xe4);
            if (spec.count)
            {
                state.x = field<int>(control, 0x2c8);
                state.y = field<int>(control, 0x2cc);
            }
            field<int>(control, 0x294) = -1; // Host initializer's native opaque button mode.
            field<DWORD>(control, 0xe4) =
                0; // Host renderer blits opaque; client initialization set this to 1.
            if (spec.count)
            {
                auto offset = FrontendMetrics::imageOffset(
                    field<HWND>(control, 0x20), {36, 36}, {spec.hostX, spec.hostY});
                RECT image{};
                if (GetClientRect(field<HWND>(control, 0x20), &image) && (index == 1 || index == 2))
                    offset = FrontendRules::numericOffset({image.right, image.bottom},
                        {spec.hostX, spec.hostY}, index == 1 ? POINT{1, 3} : POINT{3, 1});
                field<int>(control, 0x2c8) = offset.x;
                field<int>(control, 0x2cc) = offset.y;
            }
            strcpy(format, spec.enabled);
            state.changed = true;
        }
        else if (!enabled && state.changed)
        {
            memcpy(format, state.sprite.data(), state.sprite.size());
            field<int>(control, 0x294) = state.transparency;
            field<DWORD>(control, 0xe4) = state.transparentBlit;
            if (spec.count)
            {
                field<int>(control, 0x2c8) = state.x;
                field<int>(control, 0x2cc) = state.y;
            }
            state.changed = false;
        }
        else
            return;
        // This native refresh method takes the secondary render subobject in ECX.
        // It reloads the same preset sprite with the host/client filename template.
        using Refresh = int(__thiscall*)(void*);
        reinterpret_cast<Refresh>(Hooks::address(0xcfff0))(control + 0x54);
        InvalidateRect(field<HWND>(control, 0x20), nullptr, FALSE);
        Config::log("native control=%s frame=%d", spec.name, enabled);
    }

    void enableControls(bool enabled)
    {
        if (!screen || !isClient(screen))
            return;
        for (size_t i = 0; i < controls.size(); ++i)
        {
            if (!validControl(i))
            {
                Config::log("control validation failed name=%s", controls[i].name);
                continue;
            }
            frame(i, enabled);
            field<BYTE>(screen + controls[i].offset, modifiable) =
                enabled && states[i].changed ? 1 : 0;
        }
    }

    void reset(bool restore = true, bool keepRound = false, bool hide = false)
    {
        TeardownGuard guard(tearingDown);
        if (!guard)
            return;
        leaving = false;
        mode = Mode::Off;
        queue.reset();
        roundScheme.reset(keepRound);
        if (hide && dialog && IsWindow(dialog) && GetCurrentThreadId() == uiThread)
            ShowWindow(dialog, SW_HIDE);
        finishedPending = false;
        finishedSince = 0;
        if (!keepRound)
        {
            roundOwnership.reset();
            roundTicket = false;
        }
        Schemes::event(CommandQueue::Event::Cancelled, {});
        Schemes::disable(hide);
        hasSentScheme = false;
        Roster::disable();
        Maps::reset();
        Options::disable();
        Weapons::disable();
        Cheats::disable();
        Extended::disable();
        Teams::disable();
        if (restore && screen && dialog && IsWindow(dialog))
        {
            presentRoot();
            enableControls(false);
        }
        if (dialog && IsWindow(dialog))
            KillTimer(dialog, queueTimer);
        states = {};
        mode = Mode::Off;
        screen = nullptr;
        dialog = nullptr;
        uiThread = 0;
        ownership.reset();
        autoSuppressed = false;
        entering = nullptr;
        enteredSince = 0;
        InterlockedExchange(&lobbyPresent, 0);
        Config::log("session reset");
    }

    std::optional<Ownership::Session> session(BYTE* object)
    {
        if (!object || (!isClient(object) && !isEnd(object) && !isFinished(object)) ||
            field<DWORD>(Hooks::address(0x457af4), 0) != 3)
            return std::nullopt;
        const char* host = reinterpret_cast<char*>(Hooks::address(0x470b54));
        const auto hostLength = strnlen(host, 52);
        const unsigned port = field<DWORD>(Hooks::address(0x470b88), 0);
        if (!hostLength || hostLength >= 52 || !port || port > 65535)
            return std::nullopt;
        const char* game = reinterpret_cast<char*>(Hooks::address(0x3c0c94));
        const auto gameLength = strnlen(game, 41);
        if (!gameLength || gameLength >= 41)
            return std::nullopt;
        for (size_t i = 0; i < gameLength; ++i)
            if (game[i] < '0' || game[i] > '9')
                return std::nullopt;
        const unsigned id = field<unsigned>(Hooks::address(0x4779e0), 0);
        if (!id || id >= 13)
            return std::nullopt;
        const auto player = Hooks::address(0x4779e4) + id * 0x78;
        const char* nick = reinterpret_cast<char*>(player);
        const auto nickLength = strnlen(nick, 17);
        if (!nickLength || nickLength > 16 || field<BYTE>(player, 0x74) != 1)
            return std::nullopt;
        return Ownership::Session{reinterpret_cast<std::uintptr_t>(object),
            std::string(game, gameLength), std::string(nick, nickLength), id,
            std::string(host, hostLength), port};
    }

    BYTE* __stdcall constructHook(BYTE* object, int returning)
    {
        const bool continuation = Ownership::nativeReturning(returning) && roundTicket &&
                                  field<DWORD>(Hooks::address(0x457af4), 0) == 3;
        reset(true, continuation);
        returningEntry = continuation;
        InterlockedExchange(&lobbyPresent, 1);
        auto result = originalConstruct(object, returning);
        entering = result;
        enteredSince = GetTickCount64();
        Config::log("client lobby constructed returning=%d round_ticket=%d screen=%p", returning,
            continuation, result);
        return result;
    }

    BYTE* __stdcall endConstructHook(BYTE* object)
    {
        const bool continuation = roundTicket && field<DWORD>(Hooks::address(0x457af4), 0) == 3;
        reset(true, continuation);
        InterlockedExchange(&lobbyPresent, 1);
        auto result = originalEndConstruct(object);
        entering = result;
        enteredSince = GetTickCount64();
        Config::log("round-end constructed retained_creator=%d screen=%p", continuation, result);
        return result;
    }

    BYTE* __stdcall finishedConstructHook(BYTE* object)
    {
        const bool continuation = roundTicket && field<DWORD>(Hooks::address(0x457af4), 0) == 3;
        reset(true, continuation);
        InterlockedExchange(&lobbyPresent, 1);
        auto result = originalFinishedConstruct(object);
        entering = result;
        enteredSince = GetTickCount64();
        Config::log(
            "match-finished constructed retained_creator=%d screen=%p", continuation, result);
        return result;
    }

    void stop(bool hide = false)
    {
        TeardownGuard guard(tearingDown);
        if (!guard)
            return;
        mode = Mode::Off;
        queue.cancel();
        if (hide && dialog && IsWindow(dialog) && GetCurrentThreadId() == uiThread)
            ShowWindow(dialog, SW_HIDE);
        finishedPending = false;
        Roster::disable();
        Schemes::event(CommandQueue::Event::Cancelled, {});
        Schemes::disable(hide);
        if (screen && dialog && IsWindow(dialog))
            presentRoot();
        Maps::disable();
        Options::disable();
        Weapons::disable();
        Cheats::disable();
        Extended::disable();
        Teams::disable();
        if (screen && dialog && IsWindow(dialog))
            enableControls(false);
        mode = Mode::Off;
        for (auto& state : states)
            state.wheel = 0;
    }

    bool active()
    {
        if (tearingDown || leaving || !screen || !dialog || !IsWindow(dialog) ||
            GetCurrentThreadId() != uiThread)
            return false;
        const auto current = session(screen);
        if (!current || !ownership.canControl(*current))
        {
            if (mode != Mode::Off)
            {
                queue.reset();
                stop();
                ownership.invalidate();
                roundOwnership.reset();
                roundTicket = false;
                Config::log("permission invalidated; native control restored without hiding lobby");
            }
            return false;
        }
        return mode != Mode::Off;
    }

    LRESULT CALLBACK parentProc(HWND window, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(window, parentProc, subclassId);
            if (window == dialog)
                reset(false, roundTicket);
        }
        else if (msg == WM_TIMER && wp == queueTimer)
        {
            dispatch();
            return 0;
        }
        else if (msg == WM_COMMAND && finishedCommand(wp, lp))
            return 0;
        else if (msg == WM_COMMAND && Schemes::selection(wp, lp))
            return 0;
        else if (msg == WM_COMMAND && Roster::command(wp, lp))
            return 0;
        else if (msg == WM_NOTIFY && Roster::notification(wp, lp))
            return 0;
        else if (mode != Mode::Off && (msg == WM_COMMAND || msg == WM_NOTIFY))
        {
            const auto hdr = msg == WM_NOTIFY && lp ? reinterpret_cast<NMHDR*>(lp) : nullptr;
            const unsigned id = hdr ? hdr->idFrom : LOWORD(wp);
            // Alternative keyboard/notification paths must not turn presentation
            // values into native setters. Keep focus/hover notifications intact.
            for (const auto& spec : controls)
                if (id == spec.id && (!hdr || hdr->code == static_cast<UINT>(-10000)))
                    return 0;
        }
        return DefSubclassProc(window, msg, wp, lp);
    }

    bool bind(BYTE* object)
    {
        if (screen && screen != object)
            reset();
        screen = object;
        dialog = field<HWND>(screen, 0x20);
        uiThread = GetCurrentThreadId();
        if (!IsWindow(dialog) || !SetWindowSubclass(dialog, parentProc, subclassId, 0))
        {
            reset();
            return false;
        }
        InterlockedExchange(&lobbyPresent, 1);
        SetTimer(dialog, queueTimer, 100, nullptr);
        return true;
    }

    int __fastcall initHook(void* object, void* edx)
    {
        const int result = originalInit(object, edx);
        // OnInitDialog returns before the modal dialog's first normal presentation.
        // Drain already-available packets through the audited native, nonblocking
        // pump now, rather than waiting for the normal 500ms network timer.
        auto client = static_cast<BYTE*>(object);
        if (entering == client && returningEntry)
        {
            const auto current = session(client);
            if (current && roundOwnership.resumeRound(*current, true, true) && bind(client))
            {
                ownership = roundOwnership;
                autoSuppressed = roundSuppressed;
                entering = nullptr;
                returningEntry = false;
                roundTicket = false;
                Config::log("creator grant resumed after native round return game=%s slot=%u",
                    current->gameId.c_str(), current->slot);
                // Use the same verified grant; neither a host nickname nor !again text
                // creates permission. No import/queued request survives this transition.
                if (Config::autoEnable && Config::allowLive && !autoSuppressed)
                    begin(client, Mode::Live);
            }
            else
            {
                roundOwnership.reset();
                roundTicket = false;
                returningEntry = false;
            }
        }
        if (entering == client && session(client) && IsWindow(field<HWND>(client, 0x20)))
        {
            using Pump = int(__stdcall*)(BYTE*);
            reinterpret_cast<Pump>(Hooks::address(0xbb870))(client);
            Config::log("initial native packet drain complete creator=%d",
                ownership.verdict() == Ownership::Verdict::Creator);
        }
        return result;
    }

    int __fastcall endInitHook(void* object, void* edx)
    {
        const int result = originalEndInit(object, edx);
        auto end = static_cast<BYTE*>(object);
        if (entering != end)
            return result;
        const auto current = session(end);
        if (current && roundTicket && roundOwnership.resumeRound(*current, true, true) && bind(end))
        {
            ownership = roundOwnership;
            autoSuppressed = roundSuppressed;
            entering = nullptr;
            Config::log("creator grant resumed on round-end game=%s slot=%u",
                current->gameId.c_str(), current->slot);
            if (Config::autoEnable && Config::allowLive && !autoSuppressed)
                begin(end, Mode::Live);
        }
        else
        {
            roundOwnership.reset();
            roundTicket = false;
            entering = nullptr;
        }
        return result;
    }

    int __fastcall finishedInitHook(void* object, void* edx)
    {
        const int result = originalFinishedInit(object, edx);
        auto finished = static_cast<BYTE*>(object);
        if (entering != finished)
            return result;
        const auto current = session(finished);
        if (current && roundTicket && roundOwnership.resumeRound(*current, true, true) &&
            bind(finished))
        {
            ownership = roundOwnership;
            autoSuppressed = roundSuppressed;
            entering = nullptr;
            Config::log("creator grant resumed on match-finished game=%s slot=%u",
                current->gameId.c_str(), current->slot);
            if (Config::autoEnable && Config::allowLive && !autoSuppressed)
                begin(finished, Mode::Live);
        }
        else
        {
            roundOwnership.reset();
            roundTicket = false;
            entering = nullptr;
        }
        return result;
    }

    void begin(BYTE* object, Mode requested)
    {
        if (!isClient(object) && !isEnd(object) && !isFinished(object))
            return;
        if (!bind(object))
            return;
        const auto current = session(object);
        if (!current || !ownership.canControl(*current))
        {
            stop();
            local("HBC: creator greeting not confirmed for this session. Rejoin with HBC loaded.");
            return;
        }
        if (requested == Mode::Live && !Config::allowLive)
        {
            local("HBC: live mode disabled in INI; use /hbc draft.");
            return;
        }
        queue.cancel(queueEvent);
        mode = requested;
        for (auto& state : states)
            state.wheel = 0;
        if (isClient(screen))
        {
            enableControls(true);
            Teams::bind(screen);
            Schemes::bind(screen);
        }
        if (isFinished(screen))
        {
            AgainButton::create(screen);
            finishedControls();
        }
        else
        {
            Maps::bind(screen);
            Roster::bind(screen);
        }
        Config::log("armed mode=%s screen=%p HWND=%p", mode == Mode::Draft ? "draft" : "live",
            screen, dialog);
        local(
            mode == Mode::Draft
                ? "HBC draft: lobby controls prepare commands; review in chat. /hbc off disables."
                : "HBC on: settings use sequential native chat; /hbc cancel stops queued changes.");
    }

    int __fastcall commandHook(void* object, void* edx, char** command, char** args)
    {
        if (command && *command && strcmp(*command, "hbc") == 0)
        {
            const char* argument = args && *args ? *args : "";
            if (strcmp(argument, "import") == 0)
            {
                local("HBC: /hbc import Example.wsc loads a file from User/Schemes.");
                return 1;
            }
            if (strncmp(argument, "import ", 7) == 0)
            {
                if (!isClient(static_cast<BYTE*>(object)))
                    local("HBC: scheme import is available in the main lobby after !again.");
                else if (!Lobby::menuAllowed())
                    local(
                        "HBC: scheme import requires live mode; use /hbc on in your own HostingBuddy lobby.");
                else
                    Schemes::importFile(argument + 7);
                return 1;
            }
            if (strcmp(argument, "cancel") == 0)
            {
                Lobby::cancelCommands();
                return 1;
            }
            if (strcmp(argument, "draft") == 0)
            {
                autoSuppressed = false;
                begin(static_cast<BYTE*>(object), Mode::Draft);
            }
            else if (strcmp(argument, "live") == 0 || strcmp(argument, "on") == 0)
            {
                autoSuppressed = false;
                begin(static_cast<BYTE*>(object), Mode::Live);
            }
            else if (strcmp(argument, "off") == 0)
            {
                local("HBC disabled for this session.");
                stop();
                autoSuppressed = true;
            }
            else
            {
                if (!screen &&
                    (isClient(static_cast<BYTE*>(object)) || isEnd(static_cast<BYTE*>(object))))
                    bind(static_cast<BYTE*>(object));
                const char* state = mode == Mode::Live    ? "live"
                                    : mode == Mode::Draft ? "draft"
                                                          : "off";
                local((std::string("HBC: available commands (mode: ") + state + "):").c_str());
                local("  /hbc - show status and commands");
                local("  /hbc on - enable controls and send changes to HostingBuddy");
                local("  /hbc off - disable HBC for this session");
                local("  /hbc draft - prepare commands in chat without sending them");
                local("  /hbc cancel - cancel queued changes");
                local("  /hbc import Example.wsc - apply a local scheme (live mode, Ready off)");
                local("  Scheme files: User/Schemes, or SchemesDirectory from INI.");
            }
            return 1;
        }
        return originalCommands(object, edx, command, args);
    }

    int targeted(void* object)
    {
        if (!active())
            return -1;
        for (size_t i = 0; i < controls.size(); ++i)
            if (static_cast<BYTE*>(object) == screen + controls[i].offset && validControl(i) &&
                states[i].changed)
                return static_cast<int>(i);
        return -1;
    }

    int confirmed(size_t index)
    {
        const int raw = Lobby::confirmedRaw(controlRvas[index]);
        return index < 2 && raw >= 128 ? raw - 256 : raw;
    }

    int requested(size_t index)
    {
        const int raw = Lobby::requestedRaw(controlRvas[index]);
        return index < 2 && raw >= 128 ? raw - 256 : raw;
    }

    bool send(const std::string& command)
    {
        const unsigned id = field<unsigned>(Hooks::address(0x4779e0), 0);
        if (id >= 13)
            return false;
        const char* nickname = reinterpret_cast<char*>(Hooks::address(0x4779e4) + id * 0x78);
        const size_t nickLength = strnlen(nickname, 17);
        if (!nickLength || nickLength > 16)
            return false;
        const std::string envelope = "GLB:" + std::string(nickname, nickLength) + ":ALL:" + command;

        // Audited native SendChat(CString const&) only reads data and data[-12]
        // (length), copies to its own packet buffer, then displays plain char*.
        // This borrowed view is never assigned, retained or destroyed by the game.
        // The executable compatibility profile is checked before installing hooks.
        struct CStringView
        {
            DWORD manager;
            int length, capacity, references;
            char data[128];
        } view{};

        static_assert(offsetof(CStringView, data) == 16, "CStringData layout");
        if (envelope.size() >= sizeof(view.data))
            return false;
        view.length = static_cast<int>(envelope.size());
        view.capacity = sizeof(view.data) - 1;
        view.references = 1;
        memcpy(view.data, envelope.c_str(), envelope.size() + 1);
        const char* text = view.data;
        using Send = void(__thiscall*)(void*, const char* const*);
        auto vtable = field<BYTE**>(screen, 0);
        if (vtable[0x168 / 4] != Hooks::address(0xaa8d0))
            return false;
        Config::log("native send command=%s", command.c_str());
        transportSentAt = GetTickCount64();
        transportSent = true;
        {
            PerformanceSpan elapsed("native chat send");
            reinterpret_cast<Send>(vtable[0x168 / 4])(screen, &text);
        }
        return true;
    }

    void finishedControls()
    {
        if (!isFinished(screen) || !active())
            return;
        RosterPolicy::State state;
        state.local = *reinterpret_cast<unsigned*>(Hooks::address(0x4779e0));
        for (unsigned i = 0; i < 13; ++i)
        {
            auto player = Hooks::address(0x4779e4) + i * 0x78;
            state.players[i].present = field<BYTE>(player, 0x74) != 0;
            state.players[i].synchronized = field<BYTE>(player, 0x75) == 1;
        }
        if (finishedPending && GetTickCount64() - finishedSince >= 8000)
        {
            finishedPending = false;
            local("HBC: play-again action has no received transition; nothing retried.");
        }
        AgainButton::place(true,
            RosterPolicy::allSynchronized(state) && state.players[0].present && !finishedPending);
    }

    bool finishedCommand(WPARAM wp, LPARAM lp)
    {
        if (!isFinished(screen) || LOWORD(wp) != AgainButton::id || HIWORD(wp) != BN_CLICKED ||
            !AgainButton::owns(reinterpret_cast<HWND>(lp)))
            return false;
        if (!active() || mode != Mode::Live || finishedPending)
            return true;
        RosterPolicy::State state;
        state.local = *reinterpret_cast<unsigned*>(Hooks::address(0x4779e0));
        for (unsigned i = 0; i < 13; ++i)
        {
            auto player = Hooks::address(0x4779e4) + i * 0x78;
            state.players[i].present = field<BYTE>(player, 0x74) != 0;
            state.players[i].synchronized = field<BYTE>(player, 0x75) == 1;
        }
        const char* host = reinterpret_cast<char*>(Hooks::address(0x4779e4));
        const auto length = strnlen(host, 17);
        if (length <= 16)
            state.players[0].nickname.assign(host, length);
        auto action = RosterPolicy::again(state, true, true);
        if (!action)
            return true;
        finishedPending = true;
        finishedSince = GetTickCount64();
        if (!send(action->command))
            finishedPending = false;
        Config::log("match-finished Again request sent=%d", finishedPending);
        finishedControls();
        return true;
    }

    int __stdcall finishedPumpHook(BYTE* object)
    {
        // Finished uses a smaller independent chat/phase pump, not 4BB870: its virtual
        // +170 is a deleting-destructor thunk! Never pass it to the round map pump.
        const int result = originalFinishedPump(object);
        if (object == screen && isFinished(object))
        {
            if (result == 1 && finishedPending)
            {
                finishedPending = false;
                Config::log("match-finished received native return transition");
            }
            finishedControls();
        }
        return result;
    }

    void request(size_t index, int desired, int previous)
    {
        // No setter and no original click call: confirmed UI value is read-only here.
        if (desired == previous)
            return;
        const auto formatted = Settings::command(controls[index].kind, desired);
        if (!formatted)
        {
            Config::log("unsupported request control=%s value=%d", controls[index].name, desired);
            return;
        }
        const auto& command = *formatted;
        Config::log(
            "UI request control=%s confirmed=%d desired=%d value_before_send=%d command=%s mode=%s",
            controls[index].name, previous, desired, confirmed(index), command.c_str(),
            mode == Mode::Draft ? "draft" : "live");
        if (mode == Mode::Live)
        {
            Lobby::menuRequest(controls[index].name, command, controlRvas[index], desired & 255,
                Lobby::Feedback::Silent);
            return;
        }
        HWND edit = GetDlgItem(dialog, chatId);
        // W:A's custom WM_GETTEXTLENGTH includes the terminator in this synchronous
        // UI context. Read the actual string instead of treating length=1 as a draft.
        char existing[512]{};
        const int reported = edit ? GetWindowTextA(edit, existing, sizeof(existing)) : -1;
        if (!edit || existing[0] != 0)
        {
            Config::log("draft blocked edit=%p reported=%d actual_length=%u", edit, reported,
                static_cast<unsigned>(strlen(existing)));
            local("HBC: chat has a draft; clear it first. Nothing sent.");
            return;
        }
        SetWindowTextA(edit,
            command.c_str()); // Custom W:A edit does not promise a Win32 BOOL result.
        char actual[64]{};
        GetWindowTextA(edit, actual, sizeof(actual));
        if (command != actual)
        {
            Config::log(
                "draft verify failed actual_length=%u", static_cast<unsigned>(strlen(actual)));
            local("HBC: native chat text verification failed; nothing sent.");
            return;
        }
        SetFocus(edit);
        local("HBC: draft prepared. Enter sends it through native chat.");
    }

    std::optional<int> selected(size_t index, int current, int direction, bool fine, bool wrap)
    {
        const auto& spec = controls[index];
        std::array<int, 14> presets{};
        if (spec.count)
        {
            const auto table = field<const int*>(screen + spec.offset, 0x2d8);
            if (table != reinterpret_cast<const int*>(Hooks::address(spec.table)))
                return std::nullopt;
            memcpy(presets.data(), table, spec.count * sizeof(int));
        }
        else
        {
            const auto object = screen + spec.offset;
            const auto first = field<DWORD>(object, 0xc4), last = field<DWORD>(object, 0xc8);
            const size_t frames = spec.kind == Settings::Kind::Wins         ? Settings::wins.size()
                                  : spec.kind == Settings::Kind::WormSelect ? 3
                                                                            : 2;
            if (last < first || last - first != frames * sizeof(DWORD))
                return std::nullopt;
        }
        return Settings::choose(
            spec.kind, current, presets.data(), spec.count, direction, fine, wrap);
    }

    LRESULT click(size_t index, UINT flags, int direction)
    {
        const int previous = requested(index);
        const auto desired =
            selected(index, previous, direction, InputModifiers::fine(flags), true);
        Config::log("UI click control=%s direction=%d fine=%d current=%d selected=%d valid=%d",
            controls[index].name, direction, InputModifiers::fine(flags), previous,
            desired.value_or(0), desired.has_value());
        if (desired)
        {
            request(index, *desired, previous);
            UiFeedback::click(direction < 0);
        }
        else
            local("HBC: unsupported control value or presets; nothing sent.");
        return 0;
    }

    LRESULT __fastcall leftHook(void* object, void* edx, UINT flags, int x, int y)
    {
        if (Options::input(object, flags, 1))
            return 0;
        const int index = targeted(object);
        if (index < 0)
            return originalLeft(object, edx, flags, x, y);
        return click(index, flags, 1);
    }

    LRESULT __fastcall rightHook(void* object, void* edx, UINT flags, int x, int y)
    {
        if (Options::input(object, flags, -1))
            return 0;
        const int index = targeted(object);
        if (index < 0)
            return originalRight(object, edx, flags, x, y);
        return click(index, flags, -1);
    }

    LRESULT wheel(size_t index, UINT flags, int delta)
    {
        const int previous = requested(index);
        auto& remainder = states[index].wheel;
        remainder += static_cast<short>(delta);
        const int steps = remainder / WHEEL_DELTA;
        remainder %= WHEEL_DELTA;
        int desired = previous;
        for (int i = 0; i < (steps < 0 ? -steps : steps); i++)
        {
            const auto next =
                selected(index, desired, steps > 0 ? 1 : -1, InputModifiers::fine(flags), false);
            if (!next)
            {
                local("HBC: unsupported control value or presets; nothing sent.");
                return 1;
            }
            desired = *next;
        }
        request(index, desired, previous);
        return 1;
    }

    LRESULT __fastcall wheelHook(void* object, void* edx, UINT flags, int delta, int x, int y)
    {
        if (Options::input(object, flags, 0, delta))
            return 1;
        const int index = targeted(object);
        if (index < 0)
            return originalWheel(object, edx, flags, delta, x, y);
        return wheel(index, flags, delta);
    }

    LRESULT __fastcall cycleLeftHook(void* object, void* edx, UINT flags, int x, int y)
    {
        if (Options::input(object, flags, 1))
            return 0;
        const int index = targeted(object);
        if (index < 0)
            return originalCycleLeft(object, edx, flags, x, y);
        return click(index, flags, 1);
    }

    LRESULT __fastcall cycleRightHook(void* object, void* edx, UINT flags, int x, int y)
    {
        if (Options::input(object, flags, -1))
            return 0;
        const int index = targeted(object);
        if (index < 0)
            return originalCycleRight(object, edx, flags, x, y);
        return click(index, flags, -1);
    }

    LRESULT __fastcall cycleWheelHook(void* object, void* edx, UINT flags, int delta, int x, int y)
    {
        if (Options::input(object, flags, 0, delta))
            return 1;
        const int index = targeted(object);
        if (index < 0)
            return originalCycleWheel(object, edx, flags, delta, x, y);
        return wheel(index, flags, delta);
    }

    void* __fastcall destroyHook(void* object, void* edx, char flags)
    {
        const bool end = isEnd(static_cast<BYTE*>(object));
        const bool finished = isFinished(static_cast<BYTE*>(object));
        if (object == screen || object == entering)
        {
            Config::log("leaving lobby hidden before UI teardown");
            reset(false, roundTicket, true);
        }
        return (finished ? originalFinishedDestroy
                : end    ? originalEndDestroy
                         : originalDestroy)(object, edx, flags);
    }

    int __fastcall goHook(void* object, void* edx)
    {
        const bool end = isEnd(static_cast<BYTE*>(object));
        const auto current = object == screen ? session(screen) : std::nullopt;
        roundTicket = current && ownership.canControl(*current);
        if (roundTicket)
        {
            roundOwnership = ownership;
            roundSuppressed = autoSuppressed;
            SchemeImport::Bytes currentScheme{};
            memcpy(currentScheme.data(), Hooks::address(SchemeImport::base), currentScheme.size());
            roundScheme.entering(currentScheme);
        }
        queue.cancel();
        Schemes::event(CommandQueue::Event::Cancelled, {});
        stop();
        InterlockedIncrement(&gameRunning);
        const int result = (end ? originalEndGo : originalGo)(object, edx);
        InterlockedDecrement(&gameRunning);
        if (field<DWORD>(Hooks::address(0x457af4), 0) != 3)
        {
            roundOwnership.reset();
            roundTicket = false;
        }
        Config::log("native game returned connection=%u retained_creator=%d",
            field<DWORD>(Hooks::address(0x457af4), 0), roundTicket);
        // Some games return to the same dialog instead of constructing another.
        if (roundTicket && screen == object && IsWindow(dialog) && IsWindowEnabled(dialog) &&
            IsWindowVisible(dialog))
        {
            const auto returned = session(screen);
            if (returned && ownership.canControl(*returned) && Config::autoEnable &&
                Config::allowLive && !roundSuppressed)
                begin(screen, Mode::Live);
            if (!end)
            {
                roundTicket = false;
                roundOwnership.reset();
            }
        }
        return result;
    }

    using Receive = int(__fastcall*)(void*, void*, const unsigned short*, unsigned);
    Receive originalReceive = nullptr;
    Receive originalEndReceive = nullptr;

    uint32_t queueRead(const CommandQueue::Request& r)
    {
        return SchemeImport::normalize(r.address, Lobby::confirmedRaw(r.address, r.width));
    }

    void queueEvent(CommandQueue::Event event, const CommandQueue::Request& r)
    {
        presentationDirty = true;
        if (event == CommandQueue::Event::Sent && r.domain == CommandQueue::Domain::Scheme)
        {
            memcpy(sentScheme.data(), Hooks::address(SchemeImport::base), sentScheme.size());
            sentScheme = roundScheme.forSend(sentScheme);
            hasSentScheme = true;
        }
        if (event != CommandQueue::Event::Skipped)
            Config::log("queue event=%d control=%s expected=%u remaining=%u",
                static_cast<int>(event), r.name.c_str(), r.wanted, queue.remaining());
        Schemes::event(event, r);
        if (mode != Mode::Off)
        {
            if (event == CommandQueue::Event::Rejected)
                local(
                    "HBC: bot rejected the request; this operation cancelled. Other controls remain available.");
            if (event == CommandQueue::Event::Timeout)
                local(
                    "HBC: no matching received update; this operation cancelled. Other controls remain available.");
            if (event == CommandQueue::Event::SendFailed)
                local("HBC: native sender validation failed; this operation cancelled.");
        }
    }

    void refreshPresentation()
    {
        if (presenting || !active())
            return;
        presenting = true;
        presentationDirty = false;
        PerformanceSpan elapsed("all lobby presentation");
        if (isFinished(screen))
        {
            finishedControls();
            presenting = false;
            return;
        }
        if (isEnd(screen))
        {
            Roster::refresh();
            presenting = false;
            return;
        }
        presentRoot();
        Options::refresh();
        Weapons::refresh();
        Cheats::refresh();
        Extended::refresh();
        Teams::refresh();
        Schemes::refreshVisibility();
        presenting = false;
    }

    void presentRoot()
    {
        for (size_t i = 0; i < controls.size(); ++i)
            if (validControl(i))
            {
                auto object = screen + controls[i].offset;
                const int raw = Lobby::displayRaw(controlRvas[i]);
                if (controls[i].count)
                {
                    field<int>(object, value) = i < 2 && raw >= 128 ? raw - 256 : raw;
                }
                else
                {
                    int index = raw;
                    if (i == 3)
                    {
                        auto upper =
                            std::upper_bound(Settings::wins.begin(), Settings::wins.end(), raw);
                        index = static_cast<int>(upper - Settings::wins.begin()) - 1;
                        index = std::max(0, index);
                    }
                    if (index >= 0 && index < (i == 3 ? 7 : i == 4 ? 3 : 2))
                    {
                        field<int>(object, 0x148) = index;
                        field<int>(object, 0xd0) = index;
                    }
                }
                field<int>(object, 0xdc) = 0;
                field<int>(object, 0xe0) = 0;
                InvalidateRect(field<HWND>(object, 0x20), nullptr, FALSE);
            }
    }

    void dispatch()
    {
        if (tearingDown || dispatching)
            return;
        Roster::pump();
        if (!active())
        {
            // /hbc off stops dispatch but can still drain an already-sent command.
            if (screen && dialog && IsWindow(dialog) && GetCurrentThreadId() == uiThread)
                queue.tick(
                    GetTickCount64(), queueRead, [](const auto&) { return false; }, queueEvent,
                    true);
            return;
        }
        dispatching = true;
        if (isFinished(screen))
        {
            finishedControls();
            dispatching = false;
            return;
        }
        queue.tick(
            GetTickCount64(), queueRead, [](const auto& r) { return send(r.command); }, queueEvent,
            Maps::blocksCommands() || Roster::busy() || !transportReady());
        if (presentationDirty)
            refreshPresentation();
        dispatching = false;
    }

    int __fastcall receiveHook(void* object, void* edx, const unsigned short* packet, unsigned size)
    {
        const bool end = isEnd(static_cast<BYTE*>(object));
        const unsigned type = packet && size >= 2 ? *packet : 0xffff;
        const bool settingsUpdate =
            type == 0x0d || (type >= 0x11 && type <= 0x15) || type == 0x1d || type == 0x1f;
        // Copy before the native display parser mutates the envelope in place.
        const std::string chat(Ownership::serverChat(packet, size));
        if (end && object == screen && type == 0x1e)
            Roster::roundReturnReceived();
        if (type == 0x1b)
        {
            if (object == screen)
            {
                // Disconnect opens a native query while the lobby remains on screen.
                // Keep the lobby visible until destruction so the query retains focus and Esc.
                Config::log("disconnect: native lobby retained behind query");
                reset(true, false, false);
            }
            return (end ? originalEndReceive : originalReceive)(object, edx, packet, size);
        }
        int result = (end ? originalEndReceive : originalReceive)(object, edx, packet, size);
        auto client = static_cast<BYTE*>(object);
        if (!isClient(client) && !isEnd(client))
            return result;
        const auto current = session(client);
        // Initial roster was consumed by CConnectDialog before this object existed.
        // The constructor marks entry; bind only after a real HWND is available.
        if (!end && entering == client && current)
        {
            const auto since = enteredSince;
            if (bind(client))
            {
                const bool resumed =
                    returningEntry && roundOwnership.resumeRound(*current, true, true);
                if (resumed)
                {
                    ownership = roundOwnership;
                    autoSuppressed = roundSuppressed;
                }
                else
                    ownership.start(*current, since);
                roundTicket = false;
                returningEntry = false;
                roundOwnership.reset();
                entering = nullptr;
                Config::log(
                    "ownership observation started slot=%u entry_age_ms=%llu first_type=%x size=%u",
                    current->slot, GetTickCount64() - since, type, size);
                if (resumed && Config::autoEnable && Config::allowLive && !autoSuppressed)
                    begin(client, Mode::Live);
            }
        }
        if (object != screen)
            return result;
        if (!current || !ownership.matches(*current))
        {
            queue.reset();
            if (mode != Mode::Off)
                stop();
            ownership.invalidate();
            roundOwnership.reset();
            roundTicket = false;
            if (type == 0)
                Config::log("incoming chat ignored: no matching entry context valid=%d size=%u",
                    current.has_value(), size);
            return result;
        }
        if (!chat.empty() && ownership.observe(*current, chat, GetTickCount64()))
        {
            Config::log("ownership evidence provider=welcome verdict=%s",
                ownership.canControl(*current) ? "creator" : "guest");
            if (!ownership.canControl(*current))
            {
                queue.reset();
                stop();
                roundOwnership.reset();
                roundTicket = false;
            }
            else if (Config::autoEnable && Config::allowLive && !autoSuppressed)
                begin(client, Mode::Live);
        }
        else if (type == 0)
            Config::log("incoming chat did not grant ownership size=%u parsed_bytes=%u verdict=%d",
                size, static_cast<unsigned>(chat.size()), static_cast<int>(ownership.verdict()));
        if (active())
        {
            if (!chat.empty())
                Maps::chat(chat);
            if (!chat.empty())
                Roster::chat(chat);
            // Only the server's service-chat envelope can reject a pending request.
            // A player's GLB message containing "Error:" cannot clear the queue.
            if (CommandQueue::unadjustable(chat) && queue.active() &&
                Schemes::owns(*queue.active()))
                queue.skipUnsupported(queueEvent);
            else if (CommandQueue::rejection(chat))
                queue.reject(queueEvent);
            if (type == 0x20 && size >= 0x24)
                Maps::intrinsicReceived();
        }
        const bool teamUpdate = type == 0x16 || type == 0x17 || type == 0x18 || type == 0x32;
        if (type == 0x0e || type == 0x0f || type == 0x10 || type == 0x19 || type == 0x1a ||
            teamUpdate)
            Roster::received();
        if (mode == Mode::Off)
        {
            if (CommandQueue::rejection(chat))
                queue.reject(queueEvent);
            if (settingsUpdate)
                queue.received(CommandQueue::Domain::Scheme, queueRead, queueEvent);
            if (teamUpdate)
                queue.received(CommandQueue::Domain::Team, queueRead, queueEvent);
        }
        const bool pendingTeam =
            queue.active() && queue.active()->domain == CommandQueue::Domain::Team;
        if (settingsUpdate)
            roundScheme.reset();
        if (pendingTeam && (type == 0x1a || type == 0x10 || type == 0x19))
        {
            queue.invalidate(CommandQueue::Domain::Team);
            local("HBC: team roster changed; team edits cancelled, scheme import retained.");
        }
        if ((settingsUpdate || teamUpdate) && active())
        {
            if (settingsUpdate && Schemes::importing() && hasSentScheme && queue.active())
            {
                const auto request = *queue.active();
                if (request.domain == CommandQueue::Domain::Scheme)
                {
                    bool unrelated = false;
                    for (unsigned i = 0; i < sentScheme.size(); ++i)
                    {
                        const auto address = SchemeImport::base + i;
                        if (address >= request.address && address < request.address + request.width)
                            continue;
                        if (SchemeImport::normalize(address, sentScheme[i]) !=
                            SchemeImport::normalize(address, *Hooks::address(address)))
                        {
                            unrelated = true;
                            break;
                        }
                    }
                    if (unrelated)
                    {
                        queue.cancel(queueEvent);
                        local(
                            "HBC: scheme changed outside the pending import field; import stopped for review.");
                    }
                }
            }
            if (settingsUpdate)
                queue.received(CommandQueue::Domain::Scheme, queueRead, queueEvent);
            if (teamUpdate)
                queue.received(CommandQueue::Domain::Team, queueRead, queueEvent);
            enableControls(true);
            refreshPresentation();
        }
        // Revoke a previously armed control before another native input can mutate it.
        if (mode != Mode::Off && !ownership.canControl(*current))
            stop();
        return result;
    }
}

extern "C"
{
    void* hbcLobbyOriginalLeave = nullptr;

    __attribute__((force_align_arg_pointer)) void hbcLobbyBeforeLeave(void* object)
    {
        // 4BAE40 is reached after accepted Exit, before native network shutdown.
        // A disconnect query resets our binding first; its background stays visible.
        if (LobbyExit::begin(object, screen, dialog, uiThread, tearingDown, leaving,
                screen && (isClient(screen) || isEnd(screen))))
            Config::log("accepted lobby exit: hidden before native network shutdown");
    }
}

bool Lobby::canReplace()
{
    return Hosting::canReplace() && InterlockedCompareExchange(&gameRunning, 0, 0) == 0 &&
           InterlockedCompareExchange(&lobbyPresent, 0, 0) == 0;
}

bool Lobby::menuAllowed(void* parent)
{
    return (!parent || parent == screen) && active() && mode == Mode::Live;
}

bool Lobby::mapInputReady()
{
    return menuAllowed() && !Roster::busy();
}

bool Lobby::mapReady()
{
    if (!menuAllowed())
        return false;
    // Intent may be queued during import. mapDispatchReady waits for an already
    // sent setting; dispatch pauses unsent scheme fields while the map batch runs.
    if (Roster::busy())
    {
        local("HBC: waiting for the bot's lobby action update.");
        return false;
    }
    return true;
}

bool Lobby::mapSend(const std::string& command)
{
    return menuAllowed() && send(command);
}

bool Lobby::priorityReady()
{
    return menuAllowed() && !queue.active() && !Maps::awaitingReply() && transportReady();
}

bool Lobby::mapDispatchReady()
{
    return menuAllowed() && !Roster::busy() && !queue.active() && transportReady();
}

void Lobby::prioritizeRoster()
{
    // Team requests refer to received native slots. Do not let unsent edits
    // survive removal/reuse of a target; an already-sent edit drains normally.
    const auto dropped = queue.discardWaiting(CommandQueue::Domain::Team);
    if (dropped)
    {
        presentationDirty = true;
        local("HBC: unsent team edits cancelled before roster removal.");
    }
}

void Lobby::menuNotice(const char* text)
{
    if (menuAllowed())
        local(text);
}

bool Lobby::menuRequest(const char* name, const std::string& command, DWORD schemeRva, int expected,
    Feedback feedback, unsigned width)
{
    PerformanceSpan elapsed("menu intent handling");
    if (width != 1 && width != 2 && width != 4)
        return false;
    if (!menuAllowed() || !isClient(screen))
        return false;
    if (Roster::busy())
    {
        local("HBC: waiting for the bot's lobby action update.");
        return false;
    }
    const auto domain = schemeRva >= 0x477ffd && schemeRva < 0x47d200
                            ? CommandQueue::Domain::Team
                            : CommandQueue::Domain::Scheme;
    if (Schemes::importing() && domain == CommandQueue::Domain::Scheme)
    {
        queue.cancel(queueEvent);
        local(
            "HBC: scheme import stopped by your edit; unsent settings cancelled. Your edit will apply after any outstanding reply.");
    }
    uint32_t before = 0;
    memcpy(&before, Hooks::address(schemeRva), width);
    Config::log("menu request control=%s value_before_send=%u expected_raw=%d width=%u command=%s",
        name, before, expected, width, command.c_str());
    if (!queue.enqueue({name, command, schemeRva,
            SchemeImport::normalize(schemeRva, static_cast<uint32_t>(expected)), width, domain}))
    {
        local("HBC: queue full or request invalid; nothing sent.");
        return false;
    }
    if (feedback != Feedback::Silent)
        UiFeedback::click(feedback == Feedback::RightClick);
    refreshPresentation();
    dispatch();
    return true;
}

void Lobby::menuPump()
{
    if (!menuAllowed() || isFinished(screen))
        return;
    using Pump = int(__stdcall*)(BYTE*);
    {
        PerformanceSpan elapsed("native menu network pump");
        reinterpret_cast<Pump>(Hooks::address(0xbb870))(screen);
    }
    {
        PerformanceSpan elapsed("menu queue dispatch");
        dispatch();
    }
}

uint32_t Lobby::confirmedRaw(DWORD rva, unsigned width)
{
    uint32_t result = 0;
    if (width == 1 || width == 2 || width == 4)
        memcpy(&result, Hooks::address(rva), width);
    return result;
}

uint32_t Lobby::requestedRaw(DWORD rva, unsigned width)
{
    const auto confirmed = SchemeImport::normalize(rva, confirmedRaw(rva, width));
    // During scheme import, show only confirmed scheme values.
    // Independent team edits may still show their queued values.
    const bool team = rva >= 0x477ffd && rva < 0x47d200;
    if (Schemes::importing() && !team)
        return confirmed;
    return queue.requested(rva, width).value_or(confirmed);
}

uint32_t Lobby::displayRaw(DWORD rva, unsigned width)
{
    return Config::optimisticUI ? requestedRaw(rva, width)
                                : SchemeImport::normalize(rva, confirmedRaw(rva, width));
}

bool Lobby::schemeSettled()
{
    return menuAllowed() && isClient(screen) && !queue.busy() && !Schemes::importing() &&
           !Roster::busy();
}

void Lobby::refreshDisplay()
{
    refreshPresentation();
}

bool Lobby::replaceCommands(const std::vector<CommandQueue::Request>& commands)
{
    if (!menuAllowed() || !isClient(screen) || Roster::busy())
        return false;
    if (Maps::busy())
    {
        local("HBC: wait for the map update before importing a scheme.");
        return false;
    }
    return queue.replace(commands);
}

void Lobby::cancelCommands()
{
    Roster::cancelQueued();
    queue.cancel(queueEvent);
    Maps::cancel();
    refreshPresentation();
    local("HBC: queued changes cancelled; outstanding command will still be received.");
}

int __fastcall readyVisibilityHook(void* object, void* edx)
{
    // Native 4BFF30 (ECX this, RET 0) updates lamp and the complete scheme-control
    // visibility group synchronously. Reconcile our picker before this same UI
    // call returns, so the next paint cannot see the former timer-delayed state.
    const int result = originalReadyVisibility(object, edx);
    if (object == screen && isClient(static_cast<BYTE*>(object)))
    {
        Schemes::refreshVisibility();
        Roster::refresh();
    }
    return result;
}

int __fastcall endRefreshHook(void* object, void* edx)
{
    const int result = originalEndRefresh(object, edx);
    if (object == screen && isEnd(static_cast<BYTE*>(object)))
        Roster::refresh();
    return result;
}

int __fastcall listReadyHook(void* object, void* edx)
{
    const int result = originalListReady(object, edx);
    Roster::listRefreshed(object);
    return result;
}

void Lobby::install()
{
    // Audited stdcall constructor: object and returning-from-game flag on stack,
    // result EAX=object, RET 8.
    Hooks::prepare(0xbdbe0, reinterpret_cast<void*>(constructHook),
        reinterpret_cast<void**>(&originalConstruct));
    Hooks::prepare(
        0xbf670, reinterpret_cast<void*>(initHook), reinterpret_cast<void**>(&originalInit));
    Hooks::prepare(0xbff30, reinterpret_cast<void*>(readyVisibilityHook),
        reinterpret_cast<void**>(&originalReadyVisibility));
    Hooks::prepare(
        0xaabb0, reinterpret_cast<void*>(commandHook), reinterpret_cast<void**>(&originalCommands));
    Hooks::prepare(
        0xdf400, reinterpret_cast<void*>(leftHook), reinterpret_cast<void**>(&originalLeft));
    Hooks::prepare(
        0xdf560, reinterpret_cast<void*>(rightHook), reinterpret_cast<void**>(&originalRight));
    Hooks::prepare(
        0xdf680, reinterpret_cast<void*>(wheelHook), reinterpret_cast<void**>(&originalWheel));
    Hooks::prepare(0xd0730, reinterpret_cast<void*>(cycleLeftHook),
        reinterpret_cast<void**>(&originalCycleLeft));
    Hooks::prepare(0xd0960, reinterpret_cast<void*>(cycleRightHook),
        reinterpret_cast<void**>(&originalCycleRight));
    Hooks::prepare(0xd0560, reinterpret_cast<void*>(cycleWheelHook),
        reinterpret_cast<void**>(&originalCycleWheel));
    Hooks::prepare(
        0xbdfe0, reinterpret_cast<void*>(destroyHook), reinterpret_cast<void**>(&originalDestroy));
    Hooks::prepare(0xbae40, reinterpret_cast<void*>(hbcLobbyLeaveHook), &hbcLobbyOriginalLeave);
    Hooks::prepare(
        0xc0790, reinterpret_cast<void*>(receiveHook), reinterpret_cast<void**>(&originalReceive));
    if (*reinterpret_cast<void**>(Hooks::address(clientVtable) + 0x17c) != Hooks::address(0xc1720))
        throw std::runtime_error("Native Go virtual does not match the round continuation profile");
    Hooks::prepare(0xc1720, reinterpret_cast<void*>(goHook), reinterpret_cast<void**>(&originalGo));
    // CNetworkClientEnd uses its own DDX/layout and virtual packet dispatcher.
    // Its default dispatch already delegates maps/readiness to 4BB1F0. Do not
    // substitute the host/base 4BC230 pump or call the larger 4C0790 on this object.
    if (*reinterpret_cast<void**>(Hooks::address(0x25c238) + 0x170) != Hooks::address(0xbd400) ||
        *reinterpret_cast<void**>(Hooks::address(0x25c238) + 0x17c) != Hooks::address(0xbd5d0))
        throw std::runtime_error("Native round-end virtual profile mismatch");
    Hooks::prepare(0xbc970, reinterpret_cast<void*>(endConstructHook),
        reinterpret_cast<void**>(&originalEndConstruct));
    Hooks::prepare(
        0xbcc30, reinterpret_cast<void*>(endInitHook), reinterpret_cast<void**>(&originalEndInit));
    Hooks::prepare(0xbca70, reinterpret_cast<void*>(destroyHook),
        reinterpret_cast<void**>(&originalEndDestroy));
    Hooks::prepare(0xbd400, reinterpret_cast<void*>(receiveHook),
        reinterpret_cast<void**>(&originalEndReceive));
    Hooks::prepare(0xbd370, reinterpret_cast<void*>(endRefreshHook),
        reinterpret_cast<void**>(&originalEndRefresh));
    Hooks::prepare(0xc1e90, reinterpret_cast<void*>(listReadyHook),
        reinterpret_cast<void**>(&originalListReady));
    Hooks::prepare(
        0xbd5d0, reinterpret_cast<void*>(goHook), reinterpret_cast<void**>(&originalEndGo));
    if (*reinterpret_cast<void**>(Hooks::address(0x25bff8) + 0x148) != Hooks::address(0xbbf30) ||
        *reinterpret_cast<void**>(Hooks::address(0x25bff8) + 0x168) != Hooks::address(0xaa8d0))
        throw std::runtime_error("Native match-finished virtual profile mismatch");
    Hooks::prepare(0xbbc00, reinterpret_cast<void*>(finishedConstructHook),
        reinterpret_cast<void**>(&originalFinishedConstruct));
    Hooks::prepare(0xbbf30, reinterpret_cast<void*>(finishedInitHook),
        reinterpret_cast<void**>(&originalFinishedInit));
    Hooks::prepare(0xbbd30, reinterpret_cast<void*>(destroyHook),
        reinterpret_cast<void**>(&originalFinishedDestroy));
    Hooks::prepare(0xbc230, reinterpret_cast<void*>(finishedPumpHook),
        reinterpret_cast<void**>(&originalFinishedPump));
    Options::install();
    Weapons::install();
    Cheats::install();
    Teams::install();
    Extended::install();
    Maps::install();
    Hosting::install();
    Hooks::enable();
    Config::log("installed; controls=%u ownership provider=welcome auto=%d live=%d",
        static_cast<unsigned>(controls.size()), Config::autoEnable, Config::allowLive);
}

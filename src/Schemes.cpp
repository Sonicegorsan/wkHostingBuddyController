#include "Schemes.h"
#include "SchemeImport.h"
#include "Lobby.h"
#include "Hooks.h"
#include "Config.h"
#include "SchemePath.h"
#include "HostSchemeLayout.h"
#include "NativePush.h"
#include "NativeQuery.h"
#include "NativeText.h"
#include "SchemeSave.h"
#include "SchemeIdentity.h"
#include <algorithm>
#include <fstream>
#include <commctrl.h>

namespace
{
    HWND combo = nullptr, originalName = nullptr;
    BYTE* nativePicker = nullptr;
    void* nativeParent = nullptr;
    bool constructing = false, disposing = false;
    constexpr unsigned controlId = 0x7b01;
    constexpr unsigned saveId = 0x7b04, deleteId = 0x7b05;
    NativePush saveButton, deleteButton;
    bool fileOperation = false;
    std::string directory, selectedFile;
    SchemeIdentity::State identity;
    std::string customLabel, managedLabel;
    bool naming = false;
    bool choosing = false, editingName = false;
    uint64_t choiceRevision = 0;
    constexpr UINT identityMessage = WM_APP + 0x24c;
    constexpr UINT_PTR pickerInputTag = 0x48424c;
    SchemeImport::Bytes target{};
    std::vector<CommandQueue::Request> refused;
    bool importing = false;
    unsigned completed = 0, total = 0;
    uint64_t importGeneration = 0;

    SchemeImport::Bytes snapshot(const BYTE* source = Lobby::confirmedScheme())
    {
        SchemeImport::Bytes b{};
        memcpy(b.data(), source, b.size());
        return b;
    }

    template <class T> T& field(BYTE* object, unsigned offset)
    {
        return *reinterpret_cast<T*>(object + offset);
    }

    std::string localizedCustom()
    {
        const auto text = NativeText::get(0xe);
        return "[ " + (text.empty() || text.size() > 240 ? std::string("User defined") : text) +
               " ]";
    }

    std::string pickerText()
    {
        char text[241]{};
        if (IsWindow(combo))
            GetWindowTextA(combo, text, sizeof(text));
        return text;
    }

    int matchingRow(const std::string& name)
    {
        if (!nativePicker)
            return -1;
        const int count = field<int>(nativePicker, 0x3f8);
        if (count < 0 || count > 1000)
            return -1;
        auto node = field<BYTE*>(nativePicker, 0x3f0);
        for (int i = 0; node && i < count; ++i, node = field<BYTE*>(node, 0))
        {
            auto row = field<BYTE*>(node, 8);
            if (!row)
                continue;
            const auto text = field<const char*>(row, 0);
            if (text && strnlen(text, 241) <= 240 && _stricmp(text, name.c_str()) == 0)
                return i;
        }
        return -1;
    }

    void setManagedLabel(const std::string& label)
    {
        if (!nativePicker || !IsWindow(combo))
            return;
        // A displayed service label is not the cached last file choice 428.
        using Clear = void(__thiscall*)(BYTE*);
        reinterpret_cast<Clear>(Hooks::address(0x1e00))(nativePicker + 0x428);
        const auto received = snapshot();
        field<int>(nativePicker, 0x414) =
            matchingRow(identity.fileLabel(received) ? identity.name : label);
        // Native host 4B4230 and preset loading set 11A; file loading clears it.
        // CGenEdit consumes the flag on the first character/Backspace/Delete/paste.
        field<BYTE>(nativePicker, 0x11a) = identity.replaceOnInput(received);
        const bool previous = constructing;
        constructing = true;
        SetWindowTextA(combo, label.c_str());
        constructing = previous;
        managedLabel = label;
    }

    void refreshIdentity()
    {
        if (!nativePicker || !IsWindow(combo) || fileOperation || choosing || editingName)
            return;
        const auto received = snapshot();
        // Host dirty flag is sticky after an edit, even when values are restored.
        // During import, intermediate packets must not make the final source dirty.
        if (!::importing)
            identity.observe(received);
        // Preserve a user-entered Save-As name through received updates/refreshes.
        if (naming)
            return;
        // Popup selection writes the edit before the directory callback/cache finish.
        // It is programmatic text, not evidence of a user-entered Save-As name.
        if (field<BYTE*>(nativePicker, 0x28c))
        {
            // Deferred until the native choice callback and filename cache finish.
            // The open list previews a source name; identity still follows received data.
            const int selected = field<int>(nativePicker, 0x414),
                      count = field<int>(nativePicker, 0x3f8);
            if (selected >= 0 && selected < count && count <= 1000)
            {
                auto node = field<BYTE*>(nativePicker, 0x3f0);
                for (int i = 0; node && i < selected; ++i)
                    node = field<BYTE*>(node, 0);
                auto row = node ? field<BYTE*>(node, 8) : nullptr;
                if (row && field<int>(row, 4) == 1000)
                {
                    const auto name = field<const char*>(row, 0);
                    if (name && strnlen(name, 241) <= 240 && pickerText() == name)
                    {
                        const auto caption = SchemeIdentity::fileCaption(name);
                        const bool previous = constructing;
                        constructing = true;
                        SetWindowTextA(combo, caption.c_str());
                        constructing = previous;
                    }
                }
            }
            return;
        }
        const auto label = identity.label(received, customLabel);
        if (label != managedLabel || pickerText() != label ||
            field<BYTE>(nativePicker, 0x11a) != identity.replaceOnInput(received))
            setManagedLabel(label);
    }

    LRESULT CALLBACK pickerInputProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR)
    {
        if (msg == WM_NCDESTROY)
        {
            RemoveWindowSubclass(hwnd, pickerInputProc, pickerInputTag);
            return DefSubclassProc(hwnd, msg, wp, lp);
        }
        if (msg == identityMessage)
        {
            Schemes::refreshVisibility();
            return 0;
        }
        const bool input = msg == WM_CHAR || msg == WM_KEYDOWN || msg == WM_PASTE ||
                           msg == WM_CUT || msg == WM_CLEAR || msg == EM_REPLACESEL;
        const bool track =
            input && !constructing && !disposing && !choosing && nativePicker && hwnd == combo;
        auto object = nativePicker;
        const auto revision = choiceRevision;
        const auto before = track ? pickerText() : std::string{};
        const bool placeholder = track && field<BYTE>(object, 0x11a) != 0;
        const bool previousEditing = editingName;
        if (track)
            editingName = true;
        const auto result = DefSubclassProc(hwnd, msg, wp, lp);
        editingName = previousEditing;
        if (object == nativePicker && nativePicker && hwnd == combo && IsWindow(hwnd) && !disposing)
        {
            if (track && revision == choiceRevision &&
                (pickerText() != before || (placeholder && !field<BYTE>(object, 0x11a))))
            {
                if (!naming)
                    Config::log("scheme picker explicit naming input");
                naming = true;
            }
            // Run after native selection callbacks have committed 428/42C/430/438/43C.
            if (track || (msg == WM_SETTEXT && !constructing) || msg == WM_COMMAND ||
                msg == WM_NOTIFY || msg == WM_SETFOCUS || msg == WM_KILLFOCUS)
                PostMessage(hwnd, identityMessage, 0, 0);
        }
        return result;
    }

    bool startImport(
        const SchemeImport::Bytes& bytes, const std::string& name, bool preset = false);

    bool nativeSettingsVisible()
    {
        if (!nativeParent)
            return false;
        const auto parent = field<HWND>(static_cast<BYTE*>(nativeParent), 0x20);
        auto anchor = static_cast<BYTE*>(nativeParent) + 0x3b92c;
        const auto window = field<HWND>(anchor, 0x20);
        // Mirror the original turn-time control's visibility. The game hides its
        // scheme controls at Ready; our independently created picker must follow.
        return IsWindow(parent) && IsWindow(window) && GetParent(window) == parent &&
               GetDlgCtrlID(window) == 1550 &&
               field<void*>(anchor, 0) == Hooks::address(0x255d80)
               // The dialog is still hidden during OnInitDialog. Only the control's own
               // WS_VISIBLE bit describes Ready visibility; ancestor visibility would
               // hide the picker permanently until another Ready transition occurs.
               && (GetWindowLongPtr(window, GWL_STYLE) & WS_VISIBLE) != 0;
    }

    void closeNativePopup()
    {
        if (!nativePicker || !field<void*>(nativePicker, 0x28c))
            return;
        // 40A890: EDI combo, RET 0; clears 28C/41A and destroys popup through its native
        // deleting destructor. Retains the same picker/file list for Ready->NotReady.
        auto object = nativePicker;
        auto fn = Hooks::address(0xa890);
        __asm__ volatile("call *%[fn]"
            : "+D"(object)
            : [fn] "r"(fn)
            : "eax", "ecx", "edx", "memory", "cc");
    }

    std::optional<std::string> currentFile()
    {
        if (!nativePicker || !IsWindow(combo))
            return {};
        char name[241]{};
        if (GetWindowTextA(combo, name, sizeof(name)) <= 0)
            return {};
        if (field<BYTE>(nativePicker, 0x11a))
            return {};
        if (!naming && (!identity.fileLabel(snapshot()) || std::string(name) != managedLabel))
            return {};
        const char* subdir = field<const char*>(nativePicker, 0x424);
        if (!subdir || strnlen(subdir, 241) > 240)
            return {};
        auto filename = SchemeSave::filename(name);
        return filename ? SchemePath::relative(std::string(subdir) + *filename) : std::nullopt;
    }

    bool exists(const std::string& relative)
    {
        const DWORD attributes = GetFileAttributesA((directory + relative).c_str());
        return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
    }

    void __fastcall nativeValidity(void*, void*, int)
    {
        Schemes::refreshVisibility();
    }

    void __fastcall nativeChoice(void* object, void*)
    {
        if (constructing || disposing || fileOperation || object != nativePicker || !nativeParent ||
            !nativeSettingsVisible() || !Lobby::menuAllowed(nativeParent))
            return;
        // Native 4445A0 calls this before recording 428; 14C is a display caption;
        // it can already be a stem after the earlier single selection.
        const char* subdir = field<const char*>(nativePicker, 0x424);
        if (!subdir || strnlen(subdir, 241) > 240)
            return;
        const int selected = field<int>(nativePicker, 0x414),
                  count = field<int>(nativePicker, 0x3f8);
        if (selected < 0 || selected >= count || count > 1000)
            return;
        auto node = field<BYTE*>(nativePicker, 0x3f0);
        for (int i = 0; node && i < selected; ++i)
            node = field<BYTE*>(node, 0);
        auto row = node ? field<BYTE*>(node, 8) : nullptr;
        if (!row)
            return;
        const auto rowName = field<const char*>(row, 0);
        if (!rowName || strnlen(rowName, 241) > 240)
            return;
        const std::string file = rowName;
        const std::string selectedDirectory = subdir;

        struct ChoiceScope
        {
            bool previous = choosing;

            ChoiceScope()
            {
                choosing = true;
                ++choiceRevision;
            }

            ~ChoiceScope()
            {
                choosing = previous;
                if (IsWindow(combo))
                    PostMessage(combo, identityMessage, 0, 0);
            }
        } selectionScope;

        const unsigned preset = field<unsigned>(row, 4);
        if (preset != 1000)
        {
            if (preset < 1 || preset > 17)
            {
                Lobby::menuNotice("HBC: this built-in scheme is unavailable.");
                return;
            }
            // Native host transforms {{NN}} filenames into localized preset rows.
            // Load the engine's preset into a separate complete CScheme, never 88DACC.
            // Constructor clears 4B6 payload bytes; reserve its full object, not 402.
            std::array<BYTE, 0x4cc> isolated{};
            auto local = isolated.data();
            auto ctor = Hooks::address(0xd3830);
            const auto before = snapshot(Hooks::address(SchemeImport::base));
            __asm__ volatile("call *%[fn]"
                : "+S"(local)
                : [fn] "r"(ctor)
                : "eax", "ecx", "edx", "memory", "cc");
            using Preset = int(__stdcall*)(BYTE*, unsigned);
            reinterpret_cast<Preset>(Hooks::address(0xd4840))(isolated.data(), preset);
            SchemeImport::Bytes bytes{};
            memcpy(bytes.data(), isolated.data() + 0x14, bytes.size());
            using StringDestroy = void(__thiscall*)(BYTE*);
            reinterpret_cast<StringDestroy>(Hooks::address(0x1510))(isolated.data() + 0xc);
            if (snapshot(Hooks::address(SchemeImport::base)) != before)
            {
                Config::log("isolated preset unexpectedly changed received state; import refused");
                return;
            }
            Config::log("native built-in scheme choice id=%u isolated=1", preset);
            startImport(bytes, file, true);
            return;
        }
        const std::string chosen = selectedDirectory + file;
        Config::log("native scheme choice relative=%s", chosen.c_str());
        Schemes::importFile(chosen);
    }

    bool createNativePicker(void* parent, HWND owner, const RECT& r, const char* title)
    {
        using Allocate = BYTE*(__cdecl*)(unsigned);
        auto object = reinterpret_cast<Allocate>(Hooks::address(0x1c0ae3))(0x460);
        if (!object)
            return false;
        memset(object, 0, 0x460);
        nativePicker = object;
        nativeParent = parent;
        constructing = true;
        // 487FA0: ESI object, seven stack args, RET 1Ch; no scheme load/broadcast.
        const uintptr_t args[]{reinterpret_cast<uintptr_t>(directory.c_str()),
            reinterpret_cast<uintptr_t>(Hooks::address(0x2aadc4)),
            reinterpret_cast<uintptr_t>(object), reinterpret_cast<uintptr_t>(nativeValidity), 0,
            reinterpret_cast<uintptr_t>(nativeChoice), 0};
        auto ctor = Hooks::address(0x87fa0);
        __asm__ volatile(
            "push 24(%[args]); push 20(%[args]); push 16(%[args]); push 12(%[args]); push 8(%[args]); push 4(%[args]); push 0(%[args]); call *%[fn]"
            : "+S"(object)
            : [args] "r"(args), [fn] "r"(ctor)
            : "eax", "ecx", "edx", "memory", "cc");
        field<BYTE>(object, 0x418) = 1; // Native host preset-label conversion 40A5F0.
        field<int>(object, 0x408) = 12; // Host constructor 4B06D2, twelve visible rows.
        using Create = int(__thiscall*)(
            BYTE*, DWORD, const char*, const char*, DWORD, int, int, int, int, HWND, HMENU, void*);
        // MFC CreateEx binds the CWnd before window creation. Use the host dialog
        // 169/id 609 EDIT class/style with the native CGenDirCombo subclass.
        const bool created =
            reinterpret_cast<Create>(Hooks::address(0x1c5035))(object, 0, "EDIT", title,
                WS_CHILD | WS_VISIBLE | WS_TABSTOP | 1, r.left, r.top, r.right - r.left,
                r.bottom - r.top, owner, reinterpret_cast<HMENU>(controlId), nullptr) != 0;
        combo = field<HWND>(object, 0x20);
        if (created && IsWindow(combo))
        {
            // Same graphics initialization used by DDX-bound native controls, including
            // native Scrolldown.bmp child and registration with the dialog renderer.
            const auto initialized = SendMessage(
                combo, 0xbfff, 0, reinterpret_cast<LPARAM>(static_cast<BYTE*>(parent) + 0x74));
            if (initialized)
            {
                auto populate = Hooks::address(0x44150);
                auto picker = object;
                __asm__ volatile("call *%[fn]"
                    : "+S"(picker)
                    : [fn] "r"(populate)
                    : "eax", "ecx", "edx", "memory", "cc");
            }
            constructing = false;
            if (initialized && field<void*>(object, 0) == Hooks::address(0x24dec8) &&
                SetWindowSubclass(combo, pickerInputProc, pickerInputTag, 0))
            {
                Config::log("native scheme picker initialized HWND=%p object=%p source=%s", combo,
                    object, directory.c_str());
                return true;
            }
        }
        constructing = false;
        return false;
    }

    void report(const SchemeImport::Plan& plan, const char* phase)
    {
        if (!Config::logToFile)
            return;
        Config::log("scheme import %s file=%s compared=%u outstanding=%u limitations=%u", phase,
            selectedFile.c_str(), plan.compared, static_cast<unsigned>(plan.changes.size()),
            static_cast<unsigned>(plan.limitations.size()));
        // Overwrite a module-owned report, not source .wsc files or original game data.
        std::ofstream out(Config::dir + "\\Data\\scheme-import.txt");
        out << "File: " << selectedFile << "\nPhase: " << phase << "\nCompared: " << plan.compared
            << "\nOutstanding supported changes: " << plan.changes.size() << "\n";
        for (const auto& item : plan.limitations)
        {
            out << "LIMIT: " << item << "\n";
            Config::log("scheme import limitation %s", item.c_str());
        }
        for (const auto& item : plan.changes)
            out << "PENDING: " << item.name << " -> " << item.wanted << " (" << item.command
                << ")\n";
    }

    void announceLimits(const SchemeImport::Plan& plan)
    {
        // Group limitation names in chat. Full values and reasons go to the report
        // when file logging is enabled.
        std::string line = "HBC: cannot transfer: ";
        for (const auto& item : plan.limitations)
        {
            const auto name = item.substr(0, item.find(':'));
            if (line.size() + name.size() > 210)
            {
                Lobby::menuNotice(line.c_str());
                line = "HBC: cannot transfer: ";
            }
            if (line.size() > 22)
                line += ", ";
            line += name;
        }
        if (line.size() > 22)
            Lobby::menuNotice(line.c_str());
    }

    void chooseIdentity(const SchemeImport::Bytes& bytes, const std::string& name, bool preset)
    {
        const auto slash = name.find_last_of("\\/");
        const auto label = preset ? name : name.substr(slash == std::string::npos ? 0 : slash + 1);
        identity.set(
            preset ? SchemeIdentity::Origin::Preset : SchemeIdentity::Origin::File, label, bytes);
        naming = false;
        // Do not rewrite 14C inside native 4445A0: it still uses that CString to cache
        // the chosen filename after our callback. Apply our caption after it returns.
        if (choosing)
            PostMessage(combo, identityMessage, 0, 0);
        else
            setManagedLabel(identity.label(snapshot(), customLabel));
    }

    bool startImport(const SchemeImport::Bytes& bytes, const std::string& name, bool preset)
    {
        if (!Lobby::menuAllowed() || (nativePicker && !nativeSettingsVisible()))
            return false;
        const auto confirmed = snapshot();
        auto plan = SchemeImport::diff(bytes, confirmed);
        // Retain equal fields too: an older in-flight import can still change them.
        auto all = SchemeImport::diff(bytes, confirmed, true);
        const auto nextGeneration = importGeneration + 1;
        for (auto& request : all.changes)
            request.generation = nextGeneration;
        if (!Lobby::replaceCommands(all.changes))
            return false;
        importGeneration = nextGeneration;
        target = bytes;
        selectedFile = name;
        refused.clear();
        ::importing = true;
        completed = 0;
        total = static_cast<unsigned>(all.changes.size());
        chooseIdentity(bytes, name, preset);
        // Remove the preceding selection's forecast in this UI event, before chat
        // progress output or the native file picker can cause a paint.
        Lobby::refreshDisplay();
        report(plan, "started");
        const auto notice = "HBC: importing " + std::to_string(plan.changes.size()) +
                            " changed settings; " + std::to_string(plan.limitations.size()) +
                            " limitations. /hbc cancel stops.";
        Lobby::menuNotice(notice.c_str());
        announceLimits(plan);
        return true;
    }
}

bool Schemes::importing()
{
    return ::importing;
}

bool Schemes::owns(const CommandQueue::Request& request)
{
    return ::importing && request.generation == importGeneration;
}

void Schemes::refreshVisibility()
{
    if (constructing || disposing || !combo || !IsWindow(combo))
        return;
    refreshIdentity();
    const bool show = nativeSettingsVisible();
    const bool shown = (GetWindowLongPtr(combo, GWL_STYLE) & WS_VISIBLE) != 0;
    if (shown != show)
    {
        if (!show)
            closeNativePopup();
        ShowWindow(combo, show ? SW_SHOW : SW_HIDE);
        Config::log("native scheme picker visibility=%d follows native settings", show);
    }
    // Received native updates may show the replaced name field again.
    if (originalName && IsWindow(originalName) &&
        (GetWindowLongPtr(originalName, GWL_STYLE) & WS_VISIBLE))
        ShowWindow(originalName, SW_HIDE);
    const auto file = currentFile();
    const bool idle = Lobby::schemeSettled() && !fileOperation;
    saveButton.show(show, idle && file.has_value());
    deleteButton.show(show, idle && file && exists(*file));
}

bool Schemes::importFile(const std::string& filename)
{
    if (!Lobby::menuAllowed())
        return false;
    if (nativePicker && !nativeSettingsVisible())
    {
        Lobby::menuNotice("HBC: turn off Ready before selecting a scheme.");
        return false;
    }
    const auto relative = SchemePath::relative(filename);
    if (!relative)
    {
        Lobby::menuNotice("HBC: select a .wsc filename from the local scheme directory.");
        return false;
    }
    HANDLE f = CreateFileA((directory + *relative).c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
        OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
    {
        Lobby::menuNotice("HBC: scheme file could not be opened; nothing sent.");
        return false;
    }
    LARGE_INTEGER length{};
    bool good = GetFileSizeEx(f, &length) && length.QuadPart >= 5 && length.QuadPart <= 407;
    std::vector<uint8_t> data(good ? static_cast<size_t>(length.QuadPart) : 0);
    DWORD count = 0;
    good = good && ReadFile(f, data.data(), static_cast<DWORD>(data.size()), &count, nullptr) &&
           count == data.size();
    CloseHandle(f);
    auto parsed = SchemeImport::parse(data);
    if (!good || !parsed)
    {
        Config::log(
            "scheme import rejected file=%s reason=%s", filename.c_str(), parsed.error.c_str());
        Lobby::menuNotice("HBC: invalid or unsupported .wsc format; nothing sent.");
        return false;
    }
    // A native picker refresh after Save may reselect the newly written file.
    // Equal settled state needs no import or command queue, but retain its basis.
    if (Lobby::schemeSettled() && parsed.bytes == snapshot())
    {
        target = parsed.bytes;
        selectedFile = filename;
        chooseIdentity(parsed.bytes, filename, false);
        return true;
    }
    return startImport(parsed.bytes, filename);
}

void Schemes::event(CommandQueue::Event e, const CommandQueue::Request& request)
{
    if (!::importing)
        return;
    if (request.domain == CommandQueue::Domain::Team &&
        (e == CommandQueue::Event::Rejected || e == CommandQueue::Event::Timeout ||
            e == CommandQueue::Event::SendFailed))
        return;
    if (e == CommandQueue::Event::Confirmed || e == CommandQueue::Event::Skipped)
    {
        if (request.generation != importGeneration)
            return;
        ++completed;
        if (e == CommandQueue::Event::Confirmed && completed % 10 == 0)
        {
            const auto message = "HBC: scheme import checked " + std::to_string(completed) + "/" +
                                 std::to_string(total) + " settings.";
            Lobby::menuNotice(message.c_str());
        }
    }
    else if (e == CommandQueue::Event::Unsupported)
    {
        if (!owns(request))
            return;
        refused.push_back(request);
        ++completed;
        const auto message = "HBC: cannot transfer " + request.name +
                             ": HB says this setting is not adjustable; continuing import.";
        Lobby::menuNotice(message.c_str());
        report(SchemeImport::withRefusals(SchemeImport::diff(target, snapshot()), refused),
            "running with limitations");
    }
    else if (e == CommandQueue::Event::Finished)
    {
        ::importing = false;
        const auto remaining =
            SchemeImport::withRefusals(SchemeImport::diff(target, snapshot()), refused);
        report(remaining, "finished");
        const auto message = "HBC: import finished; " + std::to_string(remaining.changes.size()) +
                             " supported differences remain, " +
                             std::to_string(remaining.limitations.size()) + " limitations." +
                             (Config::logToFile ? " See Data/scheme-import.txt." : "");
        Lobby::menuNotice(message.c_str());
        announceLimits(remaining);
    }
    else if (e == CommandQueue::Event::Rejected || e == CommandQueue::Event::Timeout ||
             e == CommandQueue::Event::SendFailed || e == CommandQueue::Event::Cancelled)
    {
        ::importing = false;
        report(SchemeImport::withRefusals(SchemeImport::diff(target, snapshot()), refused),
            "interrupted");
        Config::log("scheme import interrupted control=%s event=%d", request.name.c_str(),
            static_cast<int>(e));
    }
}

void Schemes::disable(bool leaving)
{
    if (leaving)
        HostSchemeLayout::restore(true);
    const bool restoreName = nativeSettingsVisible();
    disposing = true;
    saveButton.destroy();
    deleteButton.destroy();
    if (combo && IsWindow(combo))
        DestroyWindow(combo);
    combo = nullptr;
    if (nativePicker)
    {
        // Native deleting destructor 440ED0: game allocation, game member cleanup.
        using Destroy = void*(__thiscall*)(BYTE*, char);
        reinterpret_cast<Destroy>(Hooks::address(0x40ed0))(nativePicker, 1);
        nativePicker = nullptr;
    }
    nativeParent = nullptr;
    disposing = false;
    if (originalName && IsWindow(originalName))
        ShowWindow(originalName, restoreName ? SW_SHOW : SW_HIDE);
    originalName = nullptr;
    ::importing = false;
    identity = {};
    customLabel.clear();
    managedLabel.clear();
    naming = false;
    HostSchemeLayout::restore();
}

void Schemes::bind(void* parent)
{
    disable();
    if (!Lobby::menuAllowed(parent))
        return;
    directory = Config::schemesDirectory();
    if (!Config::nativeSchemeSelector())
        return;
    auto p = static_cast<BYTE*>(parent);
    auto window = *reinterpret_cast<HWND*>(p + 0x20);
    auto name = p + 0x3d944;
    auto hwnd = *reinterpret_cast<HWND*>(name + 0x20);
    if (*reinterpret_cast<void**>(name) != Hooks::address(0x25d800) || !IsWindow(hwnd) ||
        GetParent(hwnd) != window || GetDlgCtrlID(hwnd) != 0x609)
        return;
    originalName = hwnd;
    RECT r{};
    GetWindowRect(hwnd, &r);
    MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&r), 2);
    const long nativeLeft = r.left;
    if (!HostSchemeLayout::apply(window, r))
    {
        disable();
        Config::log("host scheme layout unavailable; readonly field restored");
        return;
    }
    // The native field can round one stretched coordinate differently from the template.
    if (nativeLeft >= r.left - 2 && nativeLeft <= r.left + 2 && nativeLeft < r.right)
        r.left = nativeLeft;
    char title[256]{};
    GetWindowTextA(hwnd, title, sizeof(title));
    if (!createNativePicker(parent, window, r, title))
    {
        disable();
        Config::log("native scheme picker failed; readonly name restored");
        return;
    }
    customLabel = localizedCustom();
    const auto received = snapshot();
    std::string initial = title;
    bool modified = initial.size() > 2 && initial.substr(initial.size() - 2) == " *";
    auto basisName = modified ? initial.substr(0, initial.size() - 2) : initial;
    const auto rowIndex = matchingRow(basisName);
    bool preset = false;
    if (rowIndex >= 0)
    {
        auto node = field<BYTE*>(nativePicker, 0x3f0);
        for (int i = 0; node && i < rowIndex; ++i)
            node = field<BYTE*>(node, 0);
        auto row = node ? field<BYTE*>(node, 8) : nullptr;
        preset = row && field<unsigned>(row, 4) != 1000;
    }
    identity.set(preset ? SchemeIdentity::Origin::Preset : SchemeIdentity::Origin::Custom,
        basisName, received, modified);
    // Populate does not resolve received scheme state. Seed its editable display
    // from the native client caption; an unknown/custom state has a real caption.
    setManagedLabel(preset ? initial : customLabel);
    RECT save{}, remove{};
    if (HostSchemeLayout::rectangle(window, 0x169, 0x512, save) &&
        HostSchemeLayout::rectangle(window, 0x169, 0x513, remove))
    {
        // Native multiplayer host SAVE/DELETE labels and their localized hints.
        if (!saveButton.create(p, saveId, save, 7, 0x3bd) ||
            !deleteButton.create(p, deleteId, remove, 0x3be, 0x3bf))
        {
            saveButton.destroy();
            deleteButton.destroy();
            Config::log("scheme file buttons unavailable");
        }
    }
    ShowWindow(originalName, SW_HIDE);
    InvalidateRect(window, nullptr, FALSE);
    refreshVisibility();
}

bool Schemes::selection(WPARAM wp, LPARAM lp)
{
    const bool save = LOWORD(wp) == saveId && saveButton.owns(reinterpret_cast<HWND>(lp));
    const bool remove = LOWORD(wp) == deleteId && deleteButton.owns(reinterpret_cast<HWND>(lp));
    if ((save || remove) && HIWORD(wp) == BN_CLICKED)
    {
        if (fileOperation || !nativeParent || !nativeSettingsVisible() || !Lobby::schemeSettled())
            return true;
        const auto filename = currentFile();
        if (!filename)
            return true;
        auto parent = nativeParent;
        auto picker = nativePicker;
        const auto chosen = *filename;
        const auto subdir = std::string(field<const char*>(nativePicker, 0x424));
        const auto name = chosen.substr(subdir.size());
        fileOperation = true;
        refreshVisibility();
        closeNativePopup();
        const bool replacing = exists(chosen);
        bool confirmed = true;
        std::string stem = chosen.substr(0, chosen.size() - 4);
        if (remove || replacing)
        {
            Config::log("scheme file confirmation begin action=%s name=%s",
                save ? "save" : "delete", chosen.c_str());
            confirmed = NativeQuery::confirm(static_cast<BYTE*>(parent), remove ? 0x34e : 0x34d,
                remove ? 0x34f : 0x34c, remove ? 0x203 : 0x403, stem);
        }
        Config::log("scheme file action=%s name=%s confirmation=%d", save ? "save" : "delete",
            chosen.c_str(), confirmed);
        const bool live = parent == nativeParent && picker == nativePicker &&
                          Lobby::schemeSettled() && currentFile() == filename;
        bool success = false;
        if (confirmed && live)
        {
            const auto path = directory + chosen;
            if (remove)
                success = DeleteFileA(path.c_str()) != 0;
            else
            {
                // Snapshot only after the naming/overwrite interaction completes. No
                // forecast/target bytes; unsupported fields and extended tail included.
                const auto received = snapshot();
                const auto bytes = SchemeSave::encode(received);
                const auto parsed = SchemeImport::parse(bytes);
                if (parsed && parsed.bytes == received)
                {
                    const auto scratch = path + ".hbc-" + std::to_string(GetCurrentProcessId()) +
                                         "-" + std::to_string(GetTickCount64()) + ".tmp";
                    HANDLE out = CreateFileA(scratch.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (out != INVALID_HANDLE_VALUE)
                    {
                        DWORD written = 0;
                        const bool good =
                            WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &written,
                                nullptr) &&
                            written == bytes.size() && FlushFileBuffers(out);
                        CloseHandle(out);
                        success = good && MoveFileExA(scratch.c_str(), path.c_str(),
                                              MOVEFILE_WRITE_THROUGH |
                                                  (replacing ? MOVEFILE_REPLACE_EXISTING : 0));
                        if (!success)
                            DeleteFileA(scratch.c_str());
                    }
                    if (success)
                    {
                        target = received;
                        selectedFile = chosen;
                    }
                }
            }
            if (success)
            {
                auto populate = Hooks::address(0x44150);
                auto object = nativePicker;
                __asm__ volatile("call *%[fn]"
                    : "+S"(object)
                    : [fn] "r"(populate)
                    : "eax", "ecx", "edx", "memory", "cc");
                if (parent == nativeParent && picker == nativePicker)
                {
                    const auto received = snapshot();
                    if (remove)
                    {
                        identity.set(SchemeIdentity::Origin::Custom, "", received);
                        naming = false;
                        setManagedLabel(customLabel);
                    }
                    else
                        chooseIdentity(received, name, false);
                }
                if (remove && selectedFile == chosen)
                    selectedFile.clear();
                Lobby::menuNotice(save
                                      ? "HBC: saved the received scheme to a local WSC file."
                                      : "HBC: local scheme file deleted; lobby settings retained.");
            }
            else
                Lobby::menuNotice(
                    "HBC: local scheme file operation failed; lobby settings retained.");
        }
        fileOperation = false;
        refreshVisibility();
        return true;
    }
    if (LOWORD(wp) != controlId || reinterpret_cast<HWND>(lp) != combo)
        return false;
    // Native file picker invokes nativeChoice directly; no host setter follows.
    return true;
}

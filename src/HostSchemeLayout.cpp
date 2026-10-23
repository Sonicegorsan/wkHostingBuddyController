#include "HostSchemeLayout.h"
#include "Config.h"
#include "FrontendMetrics.h"
#include <vector>
#include <cstring>

namespace
{
    struct Saved
    {
        HWND window;
        HWND parent;
        RECT rect;
    };

    std::vector<Saved> saved;

    struct Reader
    {
        const BYTE* data;
        size_t size, pos = 0;

        template <class T> bool take(T& value)
        {
            if (pos + sizeof(T) > size)
                return false;
            memcpy(&value, data + pos, sizeof(T));
            pos += sizeof(T);
            return true;
        }

        bool skip(size_t n)
        {
            if (n > size - pos)
                return false;
            pos += n;
            return true;
        }

        bool text()
        {
            WORD v;
            if (!take(v))
                return false;
            if (v == 0xffff)
                return take(v);
            while (v)
                if (!take(v))
                    return false;
            return true;
        }
    };

    bool wanted(DWORD id)
    {
        return id == 0x60a || id == 0x60d || id == 0x60e || id == 0x613 || id == 0x60c ||
               id == 0x1b6c || id == 0x60b || id == 0x608 || id == 0x611;
    }
}

void HostSchemeLayout::restore(bool leaving)
{
    for (const auto& s : saved)
        if (IsWindow(s.window) && GetParent(s.window) == s.parent)
        {
            // A departing room no longer needs its layout restored. Moving its bitmap
            // controls can redraw an isolated overlay during the frontend exit frames.
            if (leaving)
                ShowWindow(s.window, SW_HIDE);
            else
                MoveWindow(s.window, s.rect.left, s.rect.top, s.rect.right - s.rect.left,
                    s.rect.bottom - s.rect.top, FALSE);
        }
    saved.clear();
}

bool HostSchemeLayout::rectangle(unsigned resourceId, unsigned controlId, RECT& rect)
{
    auto resource = FindResource(GetModuleHandle(nullptr), MAKEINTRESOURCE(resourceId), RT_DIALOG);
    auto block = resource ? LoadResource(GetModuleHandle(nullptr), resource) : nullptr;
    if (!block)
        return false;
    Reader r{static_cast<const BYTE*>(LockResource(block)),
        SizeofResource(GetModuleHandle(nullptr), resource)};
    WORD version, signature, count;
    DWORD help, exstyle, style;
    short x, y, w, h;
    if (!r.take(version) || !r.take(signature) || version != 1 || signature != 0xffff ||
        !r.take(help) || !r.take(exstyle) || !r.take(style) || !r.take(count) || !r.take(x) ||
        !r.take(y) || !r.take(w) || !r.take(h) || !r.text() || !r.text() || !r.text())
        return false;
    if ((style & DS_SETFONT) && (!r.skip(6) || !r.text()))
        return false;
    for (unsigned i = 0; i < count; ++i)
    {
        if (!r.skip((4 - r.pos % 4) % 4))
            return false;
        DWORD id;
        WORD extra;
        if (!r.take(help) || !r.take(exstyle) || !r.take(style) || !r.take(x) || !r.take(y) ||
            !r.take(w) || !r.take(h) || !r.take(id) || !r.text() || !r.text() || !r.take(extra) ||
            !r.skip(extra))
            return false;
        if (id == controlId)
        {
            rect = {x, y, x + w, y + h};
            return w > 0 && h > 0;
        }
    }
    return false;
}

bool HostSchemeLayout::apply(HWND parent, RECT& picker)
{
    restore();
    RECT client{};
    if (!GetClientRect(parent, &client))
        return false;
    auto map = FrontendMetrics::layout(parent, 0x169, 0x6ab);
    if (client.right == 640 && client.bottom == 480)
        map = FrontendRules::calibrate({0, 0, 640, 480}, {0, 0, 640, 480});
    if (!map)
        return false;
    auto resource = FindResource(GetModuleHandle(nullptr), MAKEINTRESOURCE(0x169), RT_DIALOG);
    auto block = resource ? LoadResource(GetModuleHandle(nullptr), resource) : nullptr;
    if (!block)
        return false;
    Reader r{static_cast<const BYTE*>(LockResource(block)),
        SizeofResource(GetModuleHandle(nullptr), resource)};
    WORD version, signature, count;
    DWORD help, exstyle, style;
    short x, y, w, h;
    if (!r.take(version) || !r.take(signature) || version != 1 || signature != 0xffff ||
        !r.take(help) || !r.take(exstyle) || !r.take(style) || !r.take(count) || !r.take(x) ||
        !r.take(y) || !r.take(w) || !r.take(h) || !r.text() || !r.text() || !r.text())
        return false;
    if ((style & DS_SETFONT) && (!r.skip(6) || !r.text()))
        return false;

    struct Target
    {
        HWND window;
        RECT rect;
    };

    std::vector<Target> targets;
    bool found = false;
    for (unsigned i = 0; i < count; ++i)
    {
        if (!r.skip((4 - r.pos % 4) % 4))
            return false;
        DWORD id;
        WORD extra;
        if (!r.take(help) || !r.take(exstyle) || !r.take(style) || !r.take(x) || !r.take(y) ||
            !r.take(w) || !r.take(h) || !r.take(id) || !r.text() || !r.text() || !r.take(extra) ||
            !r.skip(extra))
            return false;
        if (id != 0x609 && !wanted(id))
            continue;
        RECT rect{x, y, x + w, y + h};
        // CFastDlg's 640x480 frontend already treats the template coordinates as
        // pixels. MapDialogRect AFTER native font replacement doubles them.
        if (rect.right <= rect.left || rect.bottom <= rect.top)
            return false;
        if (id == 0x609)
        {
            picker = map->rectangle(rect);
            found = true;
            continue;
        }
        auto window = GetDlgItem(parent, id);
        if (!IsWindow(window) || GetParent(window) != parent)
            return false;
        RECT actual{};
        GetWindowRect(window, &actual);
        const SIZE bitmap{actual.right - actual.left, actual.bottom - actual.top};
        targets.push_back({window, FrontendRules::bitmapCell(*map, rect, bitmap)});
    }
    if (!found || targets.size() != 9)
        return false;
    for (const auto& t : targets)
    {
        RECT before{};
        GetWindowRect(t.window, &before);
        MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&before), 2);
        saved.push_back({t.window, parent, before});
        // Native bitmap initialization replaces the nominal template size. Keep
        // that actual size (e.g. 36x36 presets, not template 33x37), move only X/Y.
        const int width = before.right - before.left, height = before.bottom - before.top;
        MoveWindow(t.window, t.rect.left, t.rect.top, width, height, FALSE);
        Config::log("host layout control=%x position=(%ld,%ld) native_size=%dx%d",
            GetDlgCtrlID(t.window), t.rect.left, t.rect.top, width, height);
    }
    Config::log("host scheme layout applied picker=(%ld,%ld,%ld,%ld) controls=%u", picker.left,
        picker.top, picker.right, picker.bottom, static_cast<unsigned>(targets.size()));
    return true;
}

bool HostSchemeLayout::rectangle(HWND parent, unsigned resource, unsigned id, RECT& rect)
{
    RECT raw{}, client{};
    if (!rectangle(resource, id, raw) || !GetClientRect(parent, &client))
        return false;
    auto map = FrontendMetrics::layout(parent, resource, 0x6ab);
    if (client.right == 640 && client.bottom == 480)
        map = FrontendRules::calibrate({0, 0, 640, 480}, {0, 0, 640, 480});
    if (!map)
        return false;
    rect = map->rectangle(raw);
    return true;
}

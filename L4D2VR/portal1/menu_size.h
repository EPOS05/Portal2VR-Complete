// Portal sizes its menu windows from the screen height (the chapter window is 372 units wide, times height/480, read
// from GameUI.dll). Portal's picture here is the size of an eye, 2780 high on a headset, which made that window about
// 2150 pixels wide in a 1280 wide window. So while menus are being laid out, the game's screen size is the window's.
#pragma once
#include <windows.h>
#include <cstring>
#include <string>
#include "../mod_log.h"

namespace p1menu
{
    inline int width = 0, height = 0;       // the window's size
    inline bool drawingEyes = false;        // the eyes are drawn at their own size

    // ISurface::GetScreenSize, slot 38: it answers with the size of whatever is being drawn into at that moment
    using GetScreenSizeFn = void(__thiscall *)(void *, int &, int &);
    inline GetScreenSizeFn original = nullptr;

    inline void __fastcall GetScreenSize(void *surface, void *, int &wide, int &tall)
    {
        original(surface, wide, tall);
        if (drawingEyes || width <= 0 || height <= 0 || (wide == width && tall == height))
            return;
        static int lastWide = 0, lastTall = 0, lines = 0;
        if (lines < 20 && (wide != lastWide || tall != lastTall))
        {
            ++lines;
            lastWide = wide;
            lastTall = tall;
            modLog("mod", "menus asked for the screen size: " + std::to_string(wide) + "x" + std::to_string(tall)
                + ", told " + std::to_string(width) + "x" + std::to_string(height));
        }
        wide = width;
        tall = height;
    }

    // Every panel is resized through IPanel::SetSize (VGUI_Panel009, slot 4; GetName 36 and GetClassName 37, checked
    // in vgui2.dll).
    //
    // The menu windows are stretched by the height of a hidden panel, "staticSizingPanel", over 480. engine.dll makes
    // it 640 x max(1920, width)/1920 by 480 x max(1080, height)/1080: 640x480 in a normal window, but 842x1235 for an
    // eye-sized picture, which stretched the 600x318 chapter window to 1543x818. It is given the window's size by the
    // same rule. Smaller than 640x480 makes the game divide by zero and crash.
    //
    // The log also gets each dialog's size and anything larger than the window.
    using SetSizeFn = void(__thiscall *)(void *, void *, int, int);
    inline SetSizeFn originalSetSize = nullptr;

    inline void __fastcall SetSize(void *panels, void *, void *panel, int wide, int tall)
    {
        if (panel && width > 0 && height > 0)
        {
            const int normalWide = 640 * (width > 1920 ? width : 1920) / 1920;
            const int normalTall = 480 * (height > 1080 ? height : 1080) / 1080;
            if (wide > normalWide || tall > normalTall)        // only ever made smaller, never below the normal size
            {
                using Name = const char *(__thiscall *)(void *, void *);
                const char *name = reinterpret_cast<Name>((*static_cast<void ***>(panels))[36])(panels, panel);
                if (name && std::strcmp(name, "staticSizingPanel") == 0)
                {
                    modLog("menu", "sizing panel " + std::to_string(wide) + "x" + std::to_string(tall) + " made "
                        + std::to_string(normalWide) + "x" + std::to_string(normalTall));
                    wide = normalWide;
                    tall = normalTall;
                }
            }
        }
        originalSetSize(panels, panel, wide, tall);
        static std::string seen;
        static int lines = 0;
        if (lines >= 80 || width <= 0 || !panel)
            return;
        using Text = const char *(__thiscall *)(void *, void *);
        void **table = *static_cast<void ***>(panels);
        const char *type = reinterpret_cast<Text>(table[37])(panels, panel);
        const bool dialog = type && std::string(type).find("Dialog") != std::string::npos;
        if (!dialog && wide <= width && tall <= height)
            return;
        const char *name = reinterpret_cast<Text>(table[36])(panels, panel);
        const std::string line = std::string(type ? type : "?") + " \"" + (name ? name : "?") + "\" "
            + std::to_string(wide) + "x" + std::to_string(tall);
        if (seen.find("|" + line + "|") != std::string::npos)
            return;
        seen += "|" + line + "|";
        ++lines;
        modLog("menu", "panel " + line);
    }

    inline void WatchPanels()
    {
        if (originalSetSize)
            return;
        using CreateInterfaceFn = void *(*)(const char *, int *);
        HMODULE module = GetModuleHandleA("vgui2.dll");
        auto create = module ? reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module, "CreateInterface")) : nullptr;
        void *panels = create ? create("VGUI_Panel009", nullptr) : nullptr;
        if (!panels)
            return;
        void **slot = *static_cast<void ***>(panels) + 4;
        DWORD access = 0;
        if (!VirtualProtect(slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &access))
            return;
        originalSetSize = reinterpret_cast<SetSizeFn>(*slot);
        *slot = reinterpret_cast<void *>(&SetSize);
        VirtualProtect(slot, sizeof(void *), access, &access);
        modLog("mod", "watching menu panel sizes");
    }

    // Safe to call again. Before the game first lays out its menus, so from device creation.
    inline void Install()
    {
        WatchPanels();
        if (original)
            return;
        using CreateInterfaceFn = void *(*)(const char *, int *);
        HMODULE module = GetModuleHandleA("vguimatsurface.dll");
        auto create = module ? reinterpret_cast<CreateInterfaceFn>(GetProcAddress(module, "CreateInterface")) : nullptr;
        void *surface = create ? create("VGUI_Surface030", nullptr) : nullptr;
        if (!surface)
        {
            modLog("mod", "menu size not set: no surface yet");
            return;
        }
        void **slot = *static_cast<void ***>(surface) + 38;
        DWORD access = 0;
        if (!VirtualProtect(slot, sizeof(void *), PAGE_EXECUTE_READWRITE, &access))
        {
            modLog("mod", "menu size not set: the game's table is locked");
            return;
        }
        original = reinterpret_cast<GetScreenSizeFn>(*slot);
        *slot = reinterpret_cast<void *>(&GetScreenSize);
        VirtualProtect(slot, sizeof(void *), access, &access);
        modLog("mod", "menu size taken over, window " + std::to_string(width) + "x" + std::to_string(height));
    }
}

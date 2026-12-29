// dllmain.cpp : Defines the entry point for the DLL application.
#include <Windows.h>
#include <iostream>
#include "game.h"
#include "hooks.h"
#include "vr.h"
#include "sdk.h"
#include "mod_log.h"

#ifdef P2VR_PORTAL1
// Crash recorder: where a crash happened, as "file+position", so it can be traced without a debugger.
static std::string crashPlace(uintptr_t address)
{
    HMODULE module = nullptr;
    char path[MAX_PATH] = "";
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(address), &module) || !GetModuleFileNameA(module, path, MAX_PATH))
        return "";
    const char *name = strrchr(path, '\\');
    char text[MAX_PATH + 16];
    sprintf_s(text, sizeof(text), "%s+%X", name ? name + 1 : path,
        static_cast<unsigned>(address - reinterpret_cast<uintptr_t>(module)));
    return text;
}

static LONG CALLBACK recordCrash(EXCEPTION_POINTERS *info)
{
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION && code != EXCEPTION_PRIV_INSTRUCTION
        && code != EXCEPTION_INT_DIVIDE_BY_ZERO && code != 0xC0000374 /* damaged heap */)
        return EXCEPTION_CONTINUE_SEARCH;

    static volatile LONG recorded = 0;          // the first few are enough, and some are handled by the game
    if (InterlockedIncrement(&recorded) > 4)
        return EXCEPTION_CONTINUE_SEARCH;

    const uintptr_t at = reinterpret_cast<uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    char head[128];
    sprintf_s(head, sizeof(head), "exception %08lX at %08X, touching %08X:", code, static_cast<unsigned>(at),
        info->ExceptionRecord->NumberParameters > 1 ? static_cast<unsigned>(info->ExceptionRecord->ExceptionInformation[1]) : 0u);
    std::string text = std::string(head) + " " + crashPlace(at) + " | called from:";

    // Whatever on the stack points into a loaded file: the way there, more or less
    const uintptr_t *stack = reinterpret_cast<const uintptr_t *>(info->ContextRecord->Esp);
    MEMORY_BASIC_INFORMATION memory = {};
    VirtualQuery(stack, &memory, sizeof(memory));
    const uintptr_t *end = reinterpret_cast<const uintptr_t *>(static_cast<char *>(memory.BaseAddress) + memory.RegionSize);
    for (int found = 0; stack < end && found < 24; ++stack)
    {
        const std::string place = crashPlace(*stack);
        if (!place.empty())
        {
            text += " " + place;
            ++found;
        }
    }
    modLog("crash", text);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

DWORD WINAPI InitL4D2VR(HMODULE hModule)
{
    // Make sure -insecure is used
    LPWSTR *szArglist;
    int nArgs;
    szArglist = CommandLineToArgvW(GetCommandLineW(), &nArgs);
    bool insecureEnabled = false;
    for (int i = 0; i < nArgs; ++i)
    {
        if (wcscmp(szArglist[i], L"-insecure") == 0)
            insecureEnabled = true;
    }
    LocalFree(szArglist);

    if (!insecureEnabled)
        ExitProcess(0);

    modLog("mod", "game started (mod built " __DATE__ " " __TIME__ ")");

#ifdef P2VR_PORTAL1
    AddVectoredExceptionHandler(1, recordCrash);
#endif
    g_Game = new Game();

    return 0;
}



BOOL APIENTRY DllMain( HMODULE hModule,
                       DWORD  ul_reason_for_call,
                       LPVOID lpReserved
                     )
{
    switch (ul_reason_for_call)
    {
    case DLL_PROCESS_ATTACH:
            CreateThread(NULL, 0, (LPTHREAD_START_ROUTINE)InitL4D2VR, hModule, 0, NULL);
    case DLL_THREAD_ATTACH:
    case DLL_THREAD_DETACH:
    case DLL_PROCESS_DETACH:
#ifdef P2VR_PORTAL1
        if (ul_reason_for_call == DLL_PROCESS_DETACH)      // the cases above fall through to here
            modLog("mod", "game is closing");     // missing after a crash or when the game was ended by force
#endif
        break;
    }
    return TRUE;
}



// Portal 1 function addresses, found in Portal's own client.dll (0x68362d89) and server.dll (0x67578384).
// Each signature matches exactly one place in those files, and the number of bytes each function removes from the
// stack was checked against the hook's arguments: tools/portal1/verify.py does both again after a game update.
// Every entry is required. If one is missing, VR stays off and the game runs flat instead of crashing.
#pragma once
#include "../sigscanner.h"
#include "../game.h"
#include "../mod_log.h"

struct Offset
{
    std::string moduleName;
    int offset;
    uintptr_t address = 0;
    inline static bool anyMissing = false;
    std::string signature;

    Offset(std::string module, int rva, std::string sig) : moduleName(module), offset(rva), signature(sig)
    {
        // Unique or nothing: a signature that matches twice would hook a guess.
        void *found = SigScanner::FindUnique(moduleName, signature);
        if (!found)
        {
            modLog("mod", "Portal 1 signature not found in " + moduleName + ": " + signature);
            anyMissing = true;
            return;
        }
        address = reinterpret_cast<uintptr_t>(found);
    }
};

class Offsets
{
public:
    Offset RenderView         = { "client.dll", 0x1E3E60, "55 8B EC 81 EC FC 01 00 00 53 56 57 8B F9 89 7D FC 8D 8F 5C 03 00 00" };  // pops 12
    Offset CreateMove         = { "client.dll", 0x109150, "55 8B EC E8 ? ? ? ? 8B C8 85 C9 75 06 B0 01 5D C2 08 00" };  // pops 8
    Offset CalcViewModelView  = { "client.dll", 0x228ED0, "55 8B EC 83 EC 30 8B 55 08 53 8B 5D 0C 56 8B 02 89 45 F4" };  // pops 8
    Offset ViewModelPlace     = { "client.dll", 0x8C8F0, "55 8B EC 83 EC 24 8B 55 10 56 57 8B F9 8B 4D 0C 8B 02" };  // pops 12
    Offset SetLocalOrigin     = { "client.dll", 0xBA620, "55 8B EC 56 57 8B 7D 08 8B F1 F3 0F 10 07 0F 2E 86 8C 02 00 00" };  // pops 4
    Offset SetLocalAngles     = { "client.dll", 0xBA500, "55 8B EC 56 57 8B 7D 08 8B F1 F3 0F 10 07 0F 2E 86 C8 02 00 00" };  // pops 4
    Offset GetViewModelFOV    = { "client.dll", 0x109C60, "A1 ? ? ? ? D9 40 2C C3 CC CC CC CC CC CC CC 8B 49 0C" };  // pops 0
    Offset PlayerPortalled    = { "client.dll", 0x22A010, "55 8B EC 56 8B 75 08 57 8B F9 85 F6 74 3B 8D 86 64 08 00 00" };  // pops 4
    Offset TraceFirePortal    = { "server.dll", 0x46B5C0, "53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04 89 6C 24 04 8B EC B8 C8 11 00 00" };  // pops 32
    Offset ShootPosition      = { "server.dll", 0x4DCE0, "55 8B EC 8B 11 FF 75 08 FF 92 08 02 00 00 8B 45 08 5D C2 04 00" };  // pops 4
    Offset EyePosition        = { "server.dll", 0x122B70, "55 8B EC 57 8B F9 8B 07 FF 90 B8 04 00 00 8B CF 85 C0" };  // pops 4
    Offset EyeAngles          = { "server.dll", 0x122AC0, "55 8B EC 83 EC 60 56 8B B1 3C 01 00 00 83 FE FF 0F 84 8A 00 00 00" };  // pops 0
    Offset UpdateObject       = { "server.dll", 0x468300, "53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04 89 6C 24 04 8B EC 81 EC 78 02 00 00" };  // pops 8
};

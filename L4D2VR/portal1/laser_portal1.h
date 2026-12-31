// Portal 2's aim beam in Portal 1: the particle effect in modfiles_portal1/portal/custom/pvr_laser, driven through
// client.dll's own particle functions. Anything missing leaves Update() returning false, and the caller keeps the
// flat SteamVR beam.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include "../sigscanner.h"
#include "../mod_log.h"
#include "vector.h"

namespace p1laser
{
    constexpr const char *kFile = "particles/pvr_laser.pcf";
    constexpr const char *kBlue = "pvr_laser_blue";
    constexpr const char *kOrange = "pvr_laser_orange";
    constexpr const char *kWhite = "pvr_laser_white";     // nothing fired yet

    struct Vec3 { float x, y, z; };     // passed by value to the game
    typedef bool(__thiscall *tReadConfig)(void *manager, const char *file, bool precache, bool decommit);
    typedef void *(__thiscall *tFindSystem)(void *manager, const char *name);
    typedef void(__thiscall *tPrecache)(void *system);
    typedef void *(__thiscall *tCreate)(void *property, const char *name, int attachType, int attachment, Vec3 offset);
    typedef void(__thiscall *tSetControlPoint)(void *effect, int point, const Vector &position);
    typedef void(__thiscall *tStopEmission)(void *effect, bool infiniteOnly, bool removeParticles, bool wake);

    constexpr int kCustomOrigin = 2;                // PATTACH_CUSTOMORIGIN: nothing but us moves its points
    constexpr uintptr_t kParticleProperty = 0x224;  // C_BaseEntity::m_Particles

    inline tReadConfig readConfig;
    inline tFindSystem findSystem;
    inline tCreate create;
    inline tPrecache precache;
    inline tSetControlPoint setControlPoint;
    inline tStopEmission stopEmission;
    inline void **managerSlot;
    inline void *effect;
    inline void *owner;     // the particle property the effect was made on
    inline bool failed;
    inline int effectPortal;    // 0 none fired, 1 blue, 2 orange

    inline bool Fail(const char *why)
    {
        failed = true;
        modLog("laser", std::string(why) + ", using the flat beam");
        return false;
    }

    inline bool Find()
    {
        static bool searched = false;
        if (searched)
            return !failed;
        searched = true;

        const auto find = [](const char *signature) { return SigScanner::FindUnique("client.dll", signature); };
        readConfig = reinterpret_cast<tReadConfig>(find("55 8B EC 81 EC 38 02 00 00 53 56 8B 75 08 8B D9 80 3E 21 75 05 C6 45 0C 01"));
        findSystem = reinterpret_cast<tFindSystem>(find("55 8B EC 51 56 8B B1 8C 00 00 00 8D 45 FE 57 FF 75 08 50 8D 4E 14"));
        create = reinterpret_cast<tCreate>(find("55 8B EC 83 EC 08 53 56 8B F1 8B 0D ? ? ? ? 89 75 FC 57 85 C9 74 14 FF 75 08 8B 01 68"));
        precache = reinterpret_cast<tPrecache>(find("55 8B EC 83 EC 14 57 8B F9 89 7D EC 8A 87 4E 03 00 00 A8 01 0F 85"));
        setControlPoint = reinterpret_cast<tSetControlPoint>(find("55 8B EC 53 8B 5D 0C 57 8B F9 83 BF 44 1A 00 00 FF 0F 84"));
        stopEmission = reinterpret_cast<tStopEmission>(find("55 8B EC 53 8B 5D 08 56 8B F1 83 BE 44 1A 00 00 FF 74 72"));
        const auto use = static_cast<const uint8_t *>(find("6A 00 57 8B CB E8 ? ? ? ? 8B 0D ? ? ? ? 50 E8 ? ? ? ? 83 C3 10 4E 75 E4"));
        if (!readConfig || !findSystem || !create || !precache || !setControlPoint || !stopEmission || !use)
            return Fail("particle functions not found in client.dll");
        std::memcpy(&managerSlot, use + 12, sizeof(managerSlot));     // the manager's address, as that code loads it
        return true;
    }

    // Is our effect still on this player? A level load destroys it, and the old pointer must not be used then.
    inline bool Alive(void *property)
    {
        if (!effect || property != owner)
            return false;
        const auto bytes = static_cast<const uint8_t *>(property);
        const uint8_t *list = *reinterpret_cast<const uint8_t *const *>(bytes + 0x8);
        const int count = *reinterpret_cast<const int *>(bytes + 0x14);
        for (int i = 0; list && i < count && i < 256; ++i)
            if (*reinterpret_cast<void *const *>(list + i * 24 + 0x14) == effect)
                return true;
        return false;
    }

    inline void Stop(void *player)
    {
        if (player && Alive(static_cast<uint8_t *>(player) + kParticleProperty))
            stopEmission(effect, false, true, false);
        effect = nullptr;
    }

    // Move the beam's ends before the game moves its particles, so they are drawn where you are in this frame
    inline void Move(void *player, const Vector &from, const Vector &to)
    {
        if (!player || !Alive(static_cast<uint8_t *>(player) + kParticleProperty))
            return;
        setControlPoint(effect, 0, from);
        setControlPoint(effect, 1, to);
    }

    inline bool Update(void *player, const Vector &from, const Vector &to, int portal)
    {
        if (!player || failed || !Find() || !*managerSlot)
            return false;
        void *property = static_cast<uint8_t *>(player) + kParticleProperty;
        if (effect && portal != effectPortal)      // the colour is part of the effect, so make the other one
            Stop(player);
        if (!Alive(property))
        {
            const char *name = portal == 2 ? kOrange : portal == 1 ? kBlue : kWhite;
            void *system = findSystem(*managerSlot, name);
            if (!system)
            {
                readConfig(*managerSlot, kFile, true, false);
                system = findSystem(*managerSlot, name);
                if (!system)
                    return Fail("particles/pvr_laser.pcf did not load");
            }
            // A level change keeps the definition but releases its materials, and making an effect then crashes
            // the game in client.dll. This loads them again, and does nothing while they are still loaded.
            precache(system);
            effect = create(property, name, kCustomOrigin, 0, Vec3{ 0, 0, 0 });
            owner = property;
            effectPortal = portal;
            if (!effect)
                return Fail("the laser effect could not be made");
        }
        setControlPoint(effect, 0, from);
        setControlPoint(effect, 1, to);
        return true;
    }
}

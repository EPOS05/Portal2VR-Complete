#pragma once

// Some screens and signs draw random noise. Each eye is rendered on its own, so each got different noise, which the
// eyes can't fuse. While the eyes are drawn, a random number depends only on the frame, the place that asks for it
// and how often that place has asked already, so the second eye gets the same numbers as the first.
// The idea of matching the two eyes comes from Portal 2 VR Enriched.

#include <Windows.h>
#include <intrin.h>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include "MinHook.h"

namespace StereoNoise
{
    inline DWORD s_Thread = 0;      // the thread drawing an eye, 0 outside of that
    inline uint32_t s_Frame = 0;
    inline std::unordered_map<uint64_t, uint32_t> s_Asked;

    inline void BeginEye() { s_Asked.clear(); s_Thread = GetCurrentThreadId(); }
    inline void EndEye() { s_Thread = 0; }
    inline void NextFrame() { ++s_Frame; }
    inline bool Active() { return s_Thread && GetCurrentThreadId() == s_Thread; }

    // 0 to 1
    inline float Number(const void *caller, const void *stream)
    {
        const uint64_t who = reinterpret_cast<uintptr_t>(caller) ^ (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(stream)) << 32);
        uint64_t x = who + 0x9E3779B97F4A7C15ull * (++s_Asked[who]) + 0xD1B54A32D192ED03ull * s_Frame;
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
        x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
        return static_cast<float>((x ^ (x >> 31)) >> 40) / 16777216.0f;
    }

    typedef float(__cdecl *tRandomFloat)(float, float);
    typedef float(__thiscall *tStreamRandomFloat)(void *, float, float);
    inline tRandomFloat oGlobal = nullptr;
    inline tStreamRandomFloat oUniform = nullptr;
    inline tStreamRandomFloat oGaussian = nullptr;

    inline float __cdecl dGlobal(float low, float high)
    {
        return Active() ? low + Number(_ReturnAddress(), nullptr) * (high - low) : oGlobal(low, high);
    }

    inline float __fastcall dUniform(void *stream, void *, float low, float high)
    {
        return Active() ? low + Number(_ReturnAddress(), stream) * (high - low) : oUniform(stream, low, high);
    }

    inline float __fastcall dGaussian(void *stream, void *, float mean, float deviation)
    {
        if (!Active())
            return oGaussian(stream, mean, deviation);
        const float a = Number(_ReturnAddress(), stream), b = Number(_ReturnAddress(), stream);
        return mean + deviation * std::sqrt(-2.0f * std::log(1.0f - a)) * std::cos(6.2831853f * b);
    }

    // False if the game's random functions weren't found; each eye then has its own noise, as before.
    inline bool Install()
    {
        const HMODULE vstdlib = GetModuleHandleA("vstdlib.dll");
        if (!vstdlib)
            return false;
        int hooked = 0;
        const auto hook = [&](const char *name, void *detour, void *original) {
            void *target = reinterpret_cast<void *>(GetProcAddress(vstdlib, name));
            if (target && MH_CreateHook(target, detour, reinterpret_cast<void **>(original)) == MH_OK
                && MH_EnableHook(target) == MH_OK)
                ++hooked;
        };
        hook("RandomFloat", reinterpret_cast<void *>(&dGlobal), &oGlobal);
        hook("?RandomFloat@CUniformRandomStream@@UAEMMM@Z", reinterpret_cast<void *>(&dUniform), &oUniform);
        hook("?RandomFloat@CGaussianRandomStream@@QAEMMM@Z", reinterpret_cast<void *>(&dGaussian), &oGaussian);
        return hooked == 3;
    }
}

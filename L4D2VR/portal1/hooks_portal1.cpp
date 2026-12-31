// Portal 1 hooks. The Portal 1 build compiles this instead of hooks.cpp: the VR core (vr.cpp, the settings panel,
// input, comfort and overlays) is the same code for both games.
#include <cstring>
#ifdef _MSC_VER
#include <intrin.h>
#else
#define _ReturnAddress() __builtin_return_address(0)     // the MinGW compile check
#endif
#include <string>
#include "../hooks.h"
#include "../game.h"
#include "sdk.h"
#include "../vr.h"
#include "../offsets.h"
#include "menu_size.h"
#include "captions_portal1.h"
#include "portal_turn.h"
#include "roomscale_portal1.h"

QAngle TransformAnglesToWorldSpace(const QAngle &angles, const matrix3x4_t &parentMatrix);     // vr.cpp
void AngleMatrix(const QAngle &angles, matrix3x4_t &matrix);                                    // vr.cpp

namespace
{
    Game *s_Game = nullptr;
    VR *s_VR = nullptr;
    ITexture *s_Eye = nullptr;              // the eye being drawn, or null

    typedef void(__thiscall *tRenderView1)(void *, CViewSetup &, int nClearFlags, int whatToDraw);
    typedef void(__thiscall *tPush3D)(void *, const CViewSetup &, int flags, ITexture *, void *frustum);
    typedef void(__thiscall *tPush3DDepth)(void *, const CViewSetup &, int flags, ITexture *, void *frustum, ITexture *);
    typedef bool(__thiscall *tMove)(void *, float, CUserCmd *);
    typedef void(__thiscall *tViewModel)(void *, const Vector &, const QAngle &);
    typedef float(__thiscall *tFov)(void *);
    typedef void(__thiscall *tPortalled)(void *, void *portal);
    typedef float(__thiscall *tFirePortal)(void *, bool secondary, const Vector &start, const Vector &direction,
        void *trace, Vector &finalPosition, QAngle &finalAngles, int placedBy, bool test);
    typedef Vector *(__thiscall *tPosition)(void *, Vector *);
    typedef QAngle &(__thiscall *tAngles)(void *);
    typedef bool(__thiscall *tCarry)(void *, void *player, float error);

    Hook<tRenderView1> p1hkRenderView;
    Hook<tPush3D> p1hkPush3D;
    Hook<tPush3DDepth> p1hkPush3DDepth;
    Hook<tMove> p1hkMove;
    Hook<tViewModel> p1hkViewModel;
    Hook<tFov> p1hkFov;
    Hook<tPortalled> p1hkPortalled;
    Hook<tFirePortal> p1hkFirePortal;
    Hook<tPosition> p1hkShootPosition, p1hkEyePosition;
    Hook<tAngles> p1hkEyeAngles;
    Hook<tCarry> p1hkCarry;

    // Milliseconds that really count in milliseconds. GetTickCount moves in steps of 16, longer than a frame in a
    // headset, which made the eye's way out of a portal stutter.
    DWORD Millis()
    {
        static LARGE_INTEGER perSecond = {};
        if (!perSecond.QuadPart)
            QueryPerformanceFrequency(&perSecond);
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return static_cast<DWORD>(now.QuadPart * 1000 / perSecond.QuadPart);
    }

    PortalBounce s_Bounce;
    Vector s_LastEye;       // the eye the last frame was drawn from
    DWORD s_TripTime = 0;   // when it was, for logging the frames after it

    constexpr int kPlayerPlacedPortal = 2;
    constexpr uintptr_t kPortalMatrix = 0x864;     // read by C_Portal_Player::PlayerPortalled itself

    void *LocalPlayer() { return s_Game->GetClientEntity(s_Game->m_EngineClient->GetLocalPlayer()); }

    // A server entity's index, from its handle (IHandleEntity::GetRefEHandle, slot 2).
    int ServerIndex(void *entity)
    {
        if (!entity)
            return -1;
        typedef const unsigned long &(__thiscall *tHandle)(void *);
        const unsigned long handle = reinterpret_cast<tHandle>((*static_cast<void ***>(entity))[2])(entity);
        return handle == 0xFFFFFFFFul ? -1 : static_cast<int>(handle & 0xFFF);
    }

    // Single player: the headset's player is the first one.
    bool IsOurServerPlayer(void *entity) { return ServerIndex(entity) == 1; }

    // ---- looking through a portal -------------------------------------------------------------------------------
    // Where C_Portal_Player keeps what CalcPortalView did this frame. Only this client.dll is known, checked by the
    // instructions that write them; with another one the older handling (PortalBounce) stays in use.
    constexpr uintptr_t kViewMoved = 0x1654, kViewPortal = 0x1658;

    bool PortalViewKnown()
    {
        static const bool known = []
        {
            const uint8_t *client = reinterpret_cast<const uint8_t *>(GetModuleHandleA("client.dll"));
            const uint8_t call[] = { 0xFF, 0x75, 0x0C, 0x8A, 0x45, 0xFF, 0x8B, 0xCF, 0xFF, 0x75, 0x08,
                0x88, 0x87, 0x54, 0x16, 0, 0, 0xE8, 0x1A, 0xF8, 0xFF, 0xFF };
            const uint8_t write[] = { 0x8D, 0x87, 0x64, 0x08, 0, 0, 0xC6, 0x83, 0x54, 0x16, 0, 0, 1 };
            const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(client);
            const bool ok = client
                && reinterpret_cast<const IMAGE_NT_HEADERS *>(client + dos->e_lfanew)->OptionalHeader.SizeOfImage
                    >= 0x228EB0 + sizeof(call)
                && !std::memcmp(client + 0x228EB0, call, sizeof(call))
                && !std::memcmp(client + 0x2289C8, write, sizeof(write));
            if (!ok)
                modLog("portal", "looking through a portal: this client.dll is not known, not followed");
            return ok;
        }();
        return known;
    }

    PortalView ReadPortalView(void *player)
    {
        PortalView view;
        if (!player || !PortalViewKnown() || !*(static_cast<const uint8_t *>(player) + kViewMoved))
            return view;
        const uint32_t handle = *reinterpret_cast<const uint32_t *>(static_cast<const char *>(player) + kViewPortal);
        if (handle == 0xFFFFFFFFu)
            return view;
        const void *portal = s_Game->GetClientEntity(handle & 0xFFF);
        if (portal)
            view.Set(reinterpret_cast<const float *>(static_cast<const char *>(portal) + kPortalMatrix));
        return view;
    }

    Vector Through(const PortalView &view, Vector point)
    {
        view.Map(&point.x);
        return point;
    }

    QAngle Through(const PortalView &view, QAngle angles)
    {
        view.Turn(&angles.x);
        return angles;
    }

    // ---- the gun in your hand -----------------------------------------------------------------------------------
    typedef void(__thiscall *tPlace)(void *, void *owner, const Vector &, const QAngle &);
    typedef void(__thiscall *tSetOrigin)(void *, const Vector &);
    typedef void(__thiscall *tSetAngles)(void *, const QAngle &);
    Hook<tPlace> p1hkPlace;
    tSetOrigin p1SetOrigin = nullptr;
    tSetAngles p1SetAngles = nullptr;
    Vector s_GunOrigin;
    QAngle s_GunAngles;
    bool s_GunHeld = false;                 // while the game places the gun for the VR player
    void *s_Guns[2] = {};                   // the view models placed since the last frame was drawn

    // C_BaseAnimating::InvalidateBoneCache. The game keeps a model's skeleton, and the points its lights and beams
    // hang on, from the first time they are asked for in a frame. Without this they stay where the gun was before it
    // was moved to the hand.
    typedef void(__thiscall *tInvalidateBones)(void *);
    tInvalidateBones p1InvalidateBones = nullptr;

    void PlaceGun(void *gun)
    {
        p1SetOrigin(gun, s_GunOrigin);
        p1SetAngles(gun, s_GunAngles);
        if (p1InvalidateBones)
            p1InvalidateBones(gun);             // worked out again here, animation included
    }

    // The game places the gun before the frame is drawn, from its own eye. Move it to the eye the frame really
    // uses: just after a trip through a portal the two are far apart, and in a fast fall a frame's worth apart.
    // `turnBack` is for a frame still drawn from a portal's way in (PortalBounce::StillTurned).
    Vector TurnedBack(const Vector &offset, float turnBack)
    {
        const float angle = -turnBack * 3.14159265f / 180.0f, c = cosf(angle), s = sinf(angle);
        return Vector(offset.x * c - offset.y * s, offset.x * s + offset.y * c, offset.z);
    }

    void GunToEye(const Vector &eye, float turnBack, const PortalView &view)
    {
        for (void *gun : s_Guns)
        {
            if (!gun)
                continue;
            s_GunOrigin = s_VR->GetRecommendedViewmodelAbsPos(eye);
            s_GunAngles = s_VR->GetRecommendedViewmodelAbsAngle();
            if (turnBack != 0)
            {
                s_GunOrigin = eye + TurnedBack(s_GunOrigin - eye, turnBack);
                s_GunAngles.y -= turnBack;
            }
            s_GunOrigin = Through(view, s_GunOrigin);
            s_GunAngles = Through(view, s_GunAngles);
            PlaceGun(gun);
        }
    }

    // ---- walking in your room ----------------------------------------------------------------------------------
    // The body is moved after your head on the server, once a tick (VR::MovePlayerWithHead, shared with Portal 2).
    typedef float(__thiscall *tUsercmds)(void *, void *edict, void *buffer, int count, int total, int dropped,
        bool ignore, bool paused);
    Hook<tUsercmds> p1hkUsercmds;
    p1room::BodyCatchUp s_CatchUp;
    Vector s_RoomShift;             // added to the client's eye this frame

    void RestoreCollision(void *player);    // defined with the carried object, below

    float __fastcall p1ProcessUsercmds(void *ecx, void *edx, void *edict, void *buffer, int count, int total,
        int dropped, bool ignore, bool paused)
    {
        // edict_t's IServerUnknown, and its GetBaseEntity
        void *unknown = edict ? *reinterpret_cast<void **>(static_cast<char *>(edict) + 0xC) : nullptr;
        void *entity = nullptr;
        if (unknown)
        {
            typedef void *(__thiscall *tBase)(void *);
            entity = reinterpret_cast<tBase>((*static_cast<void ***>(unknown))[5])(unknown);
        }
        if (IsOurServerPlayer(entity))
        {
            RestoreCollision(entity);
            const Vector *at = reinterpret_cast<const Vector *>(static_cast<char *>(entity) + p1room::kServerAbsOrigin);
            const Vector before = *at;
            s_VR->MovePlayerWithHead(static_cast<uint8_t *>(entity), static_cast<uint8_t *>(LocalPlayer()),
                static_cast<IHandleEntity *>(unknown));
            if (s_VR->IsRoomScaleDriving())
                s_CatchUp.Tick(before.x, before.y, at->x - before.x, at->y - before.y, Millis(),
                    s_VR->m_RoomScaleAbsorbed.x, s_VR->m_RoomScaleAbsorbed.y);
            else
                s_CatchUp.Reset();
        }
        return p1hkUsercmds.fOriginal(ecx, edict, buffer, count, total, dropped, ignore, paused);
    }

    // How far the eye the client gives is from where your head is: steps the client has not caught up with, and
    // movement of your head since the last server tick.
    Vector RoomShift(const Vector &clientEye)
    {
        Vector shift(0, 0, 0);
        if (!s_VR->IsRoomScaleDriving())
            return shift;
        s_CatchUp.Missing(clientEye.x, clientEye.y, Millis(), shift.x, shift.y);
        if (s_VR->m_RoomScaleHasReference)
        {
            Vector since = s_VR->m_HmdPose.TrackedDevicePos - s_VR->m_RoomScalePrevHead;
            since.z = 0;
            VectorPivotXY(since, { 0, 0, 0 }, s_VR->m_RotationOffset.y);
            since = since * s_VR->m_VRScale;
            if (DotProduct(since, since) < 24.0f * 24.0f)
                shift = shift + since;
        }
        return shift;
    }

    template <class T, class F> bool Make(Hook<T> &hook, uintptr_t target, F detour)
    {
        return target && !hook.createHook(reinterpret_cast<LPVOID>(target), reinterpret_cast<LPVOID>(detour));
    }

    // ---- your own body while peeking ------------------------------------------------------------------------------
    // The game draws your own body and held gun only in views through a portal. With only your head through, that is
    // the wrong way round: looking back through the portal you saw yourself right under your eyes, and across the
    // room, where you still stand, there was nobody. So while such an eye is drawn (as in the Portal 2 build) your
    // body is drawn in the direct view and left out of the views through portals.
    typedef int(__thiscall *tDraw)(void *renderable, int flags);    // `renderable` is the entity + 4
    typedef bool(__thiscall *tInPortal)(void *portalRender);
    typedef void *(__thiscall *tOwner)(void *weapon);
    Hook<tDraw> p1hkPlayerDraw, p1hkWeaponDraw, p1hkGhostDraw;
    Hook<tInPortal> p1hkInPortal;
    tOwner p1Owner = nullptr;
    uint8_t **s_PortalRender = nullptr;         // client.dll's g_pPortalRender
    uintptr_t s_GunDraw = 0;                    // C_WeaponPortalgun::DrawModel
    bool s_Peeking = false;                     // while an eye that is through a portal by itself is drawn
    bool s_SayInPortal = false;

    constexpr int kViewDepth = 0x918;                               // CPortalRender: how many portals deep
    constexpr int kGhostSource = 0x85C, kGhostOfLocal = 0x8A4;      // C_PortalGhostRenderable, from its renderable

    bool __fastcall p1IsRenderingPortal(void *ecx, void *edx)
    {
        return s_SayInPortal || p1hkInPortal.fOriginal(ecx);
    }

    int DrawOwn(Hook<tDraw> &hook, void *renderable, int flags)
    {
        if (!*s_PortalRender || *reinterpret_cast<const int *>(*s_PortalRender + kViewDepth) != 0)
            return 0;
        s_SayInPortal = true;                   // the game's own "is this a view through a portal" test
        const int result = hook.fOriginal(renderable, flags);
        s_SayInPortal = false;
        return result;
    }

    bool IsOwnWeapon(void *entity) { return p1Owner(entity) == LocalPlayer(); }

    int __fastcall p1PlayerDraw(void *ecx, void *edx, int flags)
    {
        if (s_Peeking && static_cast<char *>(ecx) - 4 == LocalPlayer())
            return DrawOwn(p1hkPlayerDraw, ecx, flags);
        return p1hkPlayerDraw.fOriginal(ecx, flags);
    }

    int __fastcall p1WeaponDraw(void *ecx, void *edx, int flags)
    {
        if (s_Peeking && IsOwnWeapon(static_cast<char *>(ecx) - 4))
            return DrawOwn(p1hkWeaponDraw, ecx, flags);
        return p1hkWeaponDraw.fOriginal(ecx, flags);
    }

    // The copy of you (and your gun) that comes out of the other portal: it would be right under your eyes.
    int __fastcall p1GhostDraw(void *ecx, void *edx, int flags)
    {
        if (s_Peeking)
        {
            if (*(static_cast<const uint8_t *>(ecx) + kGhostOfLocal))
                return 0;
            void *source = *reinterpret_cast<void **>(static_cast<char *>(ecx) + kGhostSource);
            if (source)
            {
                void **renderable = *reinterpret_cast<void ***>(static_cast<char *>(source) + 4);
                if (reinterpret_cast<uintptr_t>(renderable[10]) == s_GunDraw && IsOwnWeapon(source))
                    return 0;
            }
        }
        return p1hkGhostDraw.fOriginal(ecx, flags);
    }

    // The addresses inside these functions are read out of them, so they follow where client.dll was loaded.
    bool HookOwnBody()
    {
        auto find = [](const char *signature)
        {
            return reinterpret_cast<uintptr_t>(SigScanner::FindUnique("client.dll", signature));
        };
        const uintptr_t player = find("55 8B EC 56 8B F1 80 7E 7C 00 75 07 33 C0 5E 5D C2 04 00 57 8D 4E FC E8");
        const uintptr_t weapon = find("55 8B EC 83 EC 08 53 8B D9 80 7B 7C 00 75 09");
        const uintptr_t gun = find("55 8B EC 56 57 FF 75 08 8B F9 E8 ? ? ? ? 8B F0 85 F6 74 0C 6A 01 8D 4F FC E8");
        const uintptr_t ghost = find("55 8B EC 53 8B D9 56 80 BB A5 08 00 00 00 74 ? 80 BB A4 08 00 00 00");
        if (!player || !weapon || !gun || !ghost)
            return false;
        const uint8_t *code = reinterpret_cast<const uint8_t *>(player);
        const uint8_t *owner = reinterpret_cast<const uint8_t *>(weapon);
        if (code[0x2C] != 0x8B || code[0x2D] != 0x0D || code[0x32] != 0xE8 || owner[0x1D] != 0xE8)
            return false;
        std::memcpy(&s_PortalRender, code + 0x2E, sizeof(s_PortalRender));
        int32_t jump;
        std::memcpy(&jump, code + 0x33, sizeof(jump));
        const uintptr_t inPortal = player + 0x37 + jump;
        std::memcpy(&jump, owner + 0x1E, sizeof(jump));
        p1Owner = reinterpret_cast<tOwner>(weapon + 0x22 + jump);
        s_GunDraw = gun;
        return Make(p1hkInPortal, inPortal, &p1IsRenderingPortal)
            && Make(p1hkPlayerDraw, player, &p1PlayerDraw)
            && Make(p1hkWeaponDraw, weapon, &p1WeaponDraw)
            && Make(p1hkGhostDraw, ghost, &p1GhostDraw);
    }

    // ---- the gun where it comes out -----------------------------------------------------------------------------
    // Reach the gun into a portal and it sticks out of the other one. Just before the game draws the gun in your
    // hand, while the level can still be in front of things, it is drawn once more with its skeleton moved through.
    typedef void(__thiscall *tViewModels)(void *, const CViewSetup &, bool draw);
    Hook<tViewModels> p1hkViewModels;
    PortalView s_Exit;                  // on while an eye is drawn that sees your gun reaching into a portal
    bool s_DrawingCopy = false;

    // Portal's gun draws its lights itself, as sprites on points of the view model. For the copy, those points are
    // moved through the portal too (Portal 2 build: Hooks::dViewModelAttachment does the same for its effects).
    typedef bool(__thiscall *tGunAttachment)(void *renderable, int attachment, Vector &origin, QAngle &angles);
    Hook<tGunAttachment> p1hkGunAttachment;

    bool __fastcall p1GunAttachment(void *ecx, void *edx, int attachment, Vector &origin, QAngle &angles)
    {
        const bool found = p1hkGunAttachment.fOriginal(ecx, attachment, origin, angles);
        // Every animated model shares this function: only your gun, only while its copy is drawn
        if (found && s_DrawingCopy
            && ((s_Guns[0] && ecx == static_cast<char *>(s_Guns[0]) + 4)
                || (s_Guns[1] && ecx == static_cast<char *>(s_Guns[1]) + 4)))
        {
            s_Exit.Map(&origin.x);
            s_Exit.Turn(&angles.x);
        }
        return found;
    }

    // Found through the gun itself, the first time there is one: GetAttachment is the 38th function of a renderable.
    void HookGunLights(void *renderable)
    {
        static bool tried = false;
        if (tried)
            return;
        tried = true;
        void *target = (*static_cast<void ***>(renderable))[37];
        const bool hooked = Make(p1hkGunAttachment, reinterpret_cast<uintptr_t>(target), &p1GunAttachment)
            && MH_EnableHook(target) == MH_OK;
        if (!hooked)
            modLog("mod", "gun lights at the other portal: not hooked");
    }

    // The beams between the claws while you carry something are not drawn with the gun: the game's beam system draws
    // them with the level, from points it has stored. For the copy, those points are moved through the portal, the
    // beam is drawn once more, and they are put back. All offsets read out of Portal's client.dll.
    constexpr int kGunBeams = 0x12DC, kGunBeamCount = 6;    // C_WeaponPortalgun: a Beam_t pointer every 8 bytes
    constexpr int kBeamShown = 0x378;
    constexpr int kBeamModel = 0x150;                       // Beam_t: its sprite
    constexpr int kBeamPoints = 0x3C;                       // Beam_t: ten points, then the way from the first to the end

    // Your portal gun, among the game's entities: the one that draws as a portal gun and belongs to you.
    char *OwnPortalGun()
    {
        static int last = 0;
        const auto check = [](int index) -> char *
        {
            auto entity = reinterpret_cast<char *>(s_Game->GetClientEntity(index));
            if (!entity || reinterpret_cast<uintptr_t>((*reinterpret_cast<void ***>(entity + 4))[10]) != s_GunDraw
                || !IsOwnWeapon(entity))
                return nullptr;
            return entity;
        };
        if (!s_GunDraw || !p1Owner)
            return nullptr;
        if (char *gun = check(last))
            return gun;
        for (int i = 1; i < 2048; ++i)
            if (char *gun = check(i))
            {
                last = i;
                return gun;
            }
        return nullptr;
    }

    void DrawCarryBeams(bool throughPortal)    // moved to the exit, or where the game has them
    {
        static bool searched = false;
        static void **beams = nullptr;          // client.dll's IViewRenderBeams *
        if (!searched)
        {
            searched = true;
            const auto make = static_cast<const uint8_t *>(SigScanner::FindUnique("client.dll",
                "55 8B EC 81 EC 90 00 00 00 56 8B F1 83 3E 00 0F 85"));     // makes one of the gun's beams
            if (make && make[0xC2] == 0x8B && make[0xC3] == 0x0D)
                std::memcpy(&beams, make + 0xC4, sizeof(beams));
            if (!beams)
                modLog("mod", "carry beams at the other portal: not found");
        }
        if (!beams || !*beams)
            return;
        char *weapon = OwnPortalGun();
        if (!weapon)
            return;

        typedef void(__thiscall *tDrawBeam)(void *beams, void *beam);
        const auto drawBeam = reinterpret_cast<tDrawBeam>((*static_cast<void ***>(*beams))[4]);
        for (int i = 0; i < kGunBeamCount / 2; ++i)
        {
            char *beam = *reinterpret_cast<char **>(weapon + kGunBeams + i * 8);
            // Beam_t's "draw in your own view" flag. The game clears it when you carry nothing, and the gun's other
            // three beams, meant for seeing yourself through a portal, never have it.
            if (!beam || !beam[kBeamShown])
                continue;
            float *points = reinterpret_cast<float *>(beam + kBeamPoints);
            float *way = points + 30;
            float saved[33];
            std::memcpy(saved, points, sizeof(saved));
            if (throughPortal)
            {
                float end[3] = { points[0] + way[0], points[1] + way[1], points[2] + way[2] };
                for (int p = 0; p < 10; ++p)
                    s_Exit.Map(points + p * 3);
                s_Exit.Map(end);
                for (int a = 0; a < 3; ++a)
                    way[a] = end[a] - points[a];
            }
            // Your own view's beams ignore depth (sprites/grav_beam_noz), so a moved copy showed through everything.
            // The gun's matching beam of the other three has the ordinary sprite: borrow it for this one draw.
            const char *twin = *reinterpret_cast<char **>(weapon + kGunBeams + (i + 3) * 8);
            int &sprite = *reinterpret_cast<int *>(beam + kBeamModel);
            const int own = sprite;
            if (twin)
                sprite = *reinterpret_cast<const int *>(twin + kBeamModel);
            drawBeam(*beams, beam);
            sprite = own;
            std::memcpy(points, saved, sizeof(saved));
        }
    }

    // Looking into a portal your gun reaches into, you see the gun itself carry on past it: it is drawn over the
    // level. The beams past the portal are behind that wall, so they are drawn again, unmoved, along with the gun.
    bool s_InViewModels = false;            // while the game draws what is in your hand
    bool s_BeamsDrawn = false;
    Hook<tDraw> p1hkGunModelDraw;

    int __fastcall p1GunModelDraw(void *ecx, void *edx, int flags)
    {
        const int result = p1hkGunModelDraw.fOriginal(ecx, flags);
        if (s_InViewModels && !s_BeamsDrawn && s_Exit.on
            && ((s_Guns[0] && ecx == static_cast<char *>(s_Guns[0]) + 4)
                || (s_Guns[1] && ecx == static_cast<char *>(s_Guns[1]) + 4)))
        {
            s_BeamsDrawn = true;
            DrawCarryBeams(false);
        }
        return result;
    }

    void HookGunModel(void *renderable)
    {
        static bool tried = false;
        if (tried)
            return;
        tried = true;
        void *target = (*static_cast<void ***>(renderable))[10];
        const bool hooked = Make(p1hkGunModelDraw, reinterpret_cast<uintptr_t>(target), &p1GunModelDraw)
            && MH_EnableHook(target) == MH_OK;
        if (!hooked)
            modLog("mod", "carry beams past a portal: not hooked");
    }

    void __fastcall p1DrawViewModels(void *ecx, void *edx, const CViewSetup &view, bool draw)
    {
        if (s_Exit.on && draw)
        {
            s_DrawingCopy = true;
            for (void *gun : s_Guns)
            {
                if (!gun)
                    continue;
                void *renderable = static_cast<char *>(gun) + 4;
                HookGunLights(renderable);
                HookGunModel(renderable);
                typedef bool(__thiscall *tShouldDraw)(void *);      // not before you have the gun, or in cutscenes
                if (!reinterpret_cast<tShouldDraw>((*static_cast<void ***>(renderable))[3])(renderable))
                    continue;
                const auto model = reinterpret_cast<tDraw>((*static_cast<void ***>(renderable))[10]);
                model(renderable, 1 /* STUDIO_RENDER */);
            }
            DrawCarryBeams(true);
            s_DrawingCopy = false;
        }
        s_InViewModels = draw;
        s_BeamsDrawn = false;
        p1hkViewModels.fOriginal(ecx, view, draw);
        s_InViewModels = false;
    }

    // ---- the two eyes -------------------------------------------------------------------------------------------
    void DrawEye(void *view, CViewSetup &eye, ITexture *texture, VR::TextureID id, int clearFlags, int whatToDraw)
    {
        s_VR->m_BindingEyeTexture = id;         // the graphics layer takes the surface Portal binds now
        IMatRenderContext *context = s_Game->m_MaterialSystem->GetRenderContext();
        context->SetRenderTarget(texture);
        context->Release();
        s_Eye = texture;
        p1hkRenderView.fOriginal(view, eye, clearFlags, whatToDraw);
        s_Eye = nullptr;
    }

    void __fastcall p1RenderView(void *ecx, void *edx, CViewSetup &setup, int clearFlags, int whatToDraw)
    {
        if (!s_VR->m_CreatedVRTextures)
            s_VR->CreateVRTextures();
        if (!s_VR->m_IsVREnabled || s_Game->m_VguiSurface->IsCursorVisible())
        {
            s_Guns[0] = s_Guns[1] = nullptr;
            return p1hkRenderView.fOriginal(ecx, setup, clearFlags, whatToDraw);
        }

        Vector position = setup.origin;
        // The game's eye may already be through a portal. Work everything out on your body's side of it.
        void *player = LocalPlayer();
        const PortalView view = ReadPortalView(player);
        view.Unmap(&position.x);
        {
            float eye[3] = { position.x, position.y, position.z };
            // With the game's view move followed, its own frames are right and none needs replacing
            const bool changed = !PortalViewKnown() && s_Bounce.Correct(eye, Millis());
            if (changed)
                position = Vector(eye[0], eye[1], eye[2]);
        }
        s_RoomShift = view.on ? Vector(0, 0, 0) : RoomShift(position);
        position = position + s_RoomShift;
        s_LastEye = position;
        s_VR->m_SetupOrigin = position;
        // What you carry was placed at the end of the last frame, from where you stood then
        if (s_VR->m_HeldRenderable && player)
            s_VR->PlaceHeldObject(player);
        const float drawn[3] = { position.x, position.y, position.z };
        const float turnBack = PortalViewKnown() ? 0.0f : s_Bounce.StillTurned(drawn, Millis());

        const Vector head = s_VR->GetViewAngle();
        QAngle angles(head.x, head.y, head.z);
        // The game is not told about your head's tilt: Portal lowers its eye with it, about 30 cm at a strong tilt.
        // The eyes drawn below still have it.
        QAngle level(head.x, head.y, 0);
        s_Game->m_EngineClient->SetViewAngles(level);

        // The eyes are drawn at their own size, as before; the menus' size is put back for the rest of the frame
        struct EyeSize
        {
            int width = 0, height = 0;
            EyeSize()
            {
                s_Game->m_EngineClient->GetScreenSize(width, height);
                p1menu::drawingEyes = true;
                s_Game->m_VguiSurface->ForceScreenSizeOverride(false, width, height);
            }
            ~EyeSize()
            {
                p1menu::drawingEyes = false;
                s_Game->m_VguiSurface->ForceScreenSizeOverride(true, width, height);
            }
        } const eyeSize;

        const float aspect = setup.m_flAspectRatio;
        CViewSetup eye = setup;
        eye.x = eye.y = 0;
        eye.width = eye.m_nUnscaledWidth = s_VR->m_RenderWidth;
        eye.height = eye.m_nUnscaledHeight = s_VR->m_RenderHeight;
        eye.fov = eye.fovViewmodel = s_VR->m_Fov;
        eye.m_flAspectRatio = s_VR->m_Aspect;
        eye.zNear = 6;
        eye.zNearViewmodel = 2;
        eye.angles = head;
        eye.angles.y -= turnBack;
        const QAngle headAngles(eye.angles.x, eye.angles.y, eye.angles.z);
        const QAngle seen = Through(view, headAngles);
        eye.angles = Vector(seen.x, seen.y, seen.z);

        // The HUD would be drawn flat across each eye.
        const int eyeDraw = whatToDraw & ~RENDERVIEW_DRAWHUD;
        QAngle turned(angles.x, angles.y - turnBack, angles.z);

        // Each eye on its own: half way into a portal, one eye is through and the other isn't.
        auto drawEye = [&](const Vector &offset, ITexture *texture, VR::TextureID id)
        {
            const Vector at = position + TurnedBack(offset - position, turnBack);
            PortalView through = view;              // the game's own view move, if it made one
            bool peeking = false;                   // else: has this eye gone into a portal on its own?
            VMatrix matrix;
            if (!view.on && s_VR->PortalBetween(at, matrix))
                peeking = through.Set(matrix.Base());

            CViewSetup one = eye;
            const QAngle looking = Through(through, headAngles);
            one.angles = Vector(looking.x, looking.y, looking.z);
            if (through.on)
                // Half way through a portal the wall it sits on would count as in the way
                one.origin = Through(through, at);
            else if (s_VR->m_RoomScalePortals)
                one.origin = at;                    // walls fade to black instead
            else
                one.origin = s_VR->TraceEye(static_cast<uint32_t *>(player), position, at, turned);
            // Close to a portal the near clipping plane cuts through its surface, which shows as a flash
            if (!view.on && s_VR->m_RoomScalePortals && s_VR->EyeNearPortal(at, peeking))
                one.zNear = 1;

            GunToEye(position, turnBack, through);  // the gun is seen from the same side as the eye
            // Your eye on this side and the gun, if only its tip, in a portal: it also shows at the other one
            VMatrix gunThrough;
            if (!through.on && s_VR->m_RoomScalePortals
                && (s_VR->PortalBetween(s_VR->GetRightControllerAbsPos(), gunThrough)
                    || s_VR->PortalBetween(s_VR->GunTip(position), gunThrough)))
                s_Exit.Set(gunThrough.Base());
            s_Peeking = peeking;
            DrawEye(ecx, one, texture, id, clearFlags, eyeDraw);
            s_Peeking = false;
            s_Exit.on = false;
        };
        drawEye(s_VR->GetViewOriginLeft(position), s_VR->m_LeftEyeTexture, VR::Texture_LeftEye);
        drawEye(s_VR->GetViewOriginRight(position), s_VR->m_RightEyeTexture, VR::Texture_RightEye);
        if (s_VR->m_RenderWindow)
            GunToEye(position, turnBack, view);
        s_Guns[0] = s_Guns[1] = nullptr;

        IMatRenderContext *context = s_Game->m_MaterialSystem->GetRenderContext();
        context->SetRenderTarget(nullptr);
        context->Release();

        if (s_VR->m_RenderWindow)               // the desktop window, at its own shape
        {
            eye.width = eye.m_nUnscaledWidth = setup.width;
            eye.height = eye.m_nUnscaledHeight = setup.height;
            eye.m_flAspectRatio = aspect;
            p1hkRenderView.fOriginal(ecx, eye, clearFlags, whatToDraw);
        }
        s_VR->m_RenderedNewFrame = true;
    }

    // ---- subtitles ------------------------------------------------------------------------------------------------
    // CHudCloseCaption's function for one caption about to be shown, with its words looked up: both of the game's
    // ways to it (ordinary and sentence captions) come through here.
    typedef void(__thiscall *tCaption)(void *hud, const wchar_t *stream, float duration, const char *tokens,
        bool fromPlayer, bool direct);
    Hook<tCaption> p1hkCaption;

    void __fastcall p1Caption(void *ecx, void *edx, const wchar_t *stream, float duration, const char *tokens,
        bool fromPlayer, bool direct)
    {
        // The game drops it itself with captions off, unless it was asked for directly
        if (direct || s_Game->ConVarValue("closecaption", 0) != 0)
        {
            p1cc::Add(stream, duration, fromPlayer, s_Game->ConVarValue("cc_subtitles", 0) == 0);
        }
        p1hkCaption.fOriginal(ecx, stream, duration, tokens, fromPlayer, direct);
    }

    // Portal pushes some views onto "the screen"; while an eye is drawn, that means the eye.
    void __fastcall p1Push3D(void *ecx, void *edx, const CViewSetup &view, int flags, ITexture *target, void *frustum)
    {
        p1hkPush3D.fOriginal(ecx, view, flags, target ? target : s_Eye, frustum);
    }

    void __fastcall p1Push3DDepth(void *ecx, void *edx, const CViewSetup &view, int flags, ITexture *target,
        void *frustum, ITexture *depth)
    {
        p1hkPush3DDepth.fOriginal(ecx, view, flags, target ? target : s_Eye, frustum, depth);
    }

    // ---- walking and using --------------------------------------------------------------------------------------
    bool __fastcall p1CreateMove(void *ecx, void *edx, float sampleTime, CUserCmd *cmd)
    {
        if (!cmd->command_number || !s_VR->m_IsVREnabled)
            return p1hkMove.fOriginal(ecx, sampleTime, cmd);

        cmd->viewangles = s_VR->m_HmdAngAbs;
        cmd->viewangles.z = 0;      // see RenderView: tilt would lower the game's eye

        vr::InputAnalogActionData_t walk;
        if (s_VR->GetAnalogActionData(s_VR->m_ActionWalk, walk))
        {
            cmd->buttons &= ~(IN_FORWARD | IN_BACK | IN_MOVELEFT | IN_MOVERIGHT);
            cmd->forwardmove += walk.y * MAX_LINEAR_SPEED;
            cmd->sidemove += walk.x * MAX_LINEAR_SPEED;
            cmd->upmove = 0.0f;
            if (cmd->forwardmove > 0.0f) cmd->buttons |= IN_FORWARD;
            else if (cmd->forwardmove < 0.0f) cmd->buttons |= IN_BACK;
            if (cmd->sidemove > 0.0f) cmd->buttons |= IN_MOVERIGHT;
            else if (cmd->sidemove < 0.0f) cmd->buttons |= IN_MOVELEFT;
        }

        // Room-scale: walk the body toward the head when it is held back (see VR::MovePlayerWithHead). The game's own
        // movement is what knows a portal is a hole in the wall. (Same as the Portal 2 build.)
        if (s_VR->m_RoomScalePushing && !s_VR->m_WalkStickActive && s_VR->IsRoomScaleDriving())
        {
            const Vector toHead = s_VR->m_RoomScaleLeftover;
            const float behind = sqrtf(toHead.x * toHead.x + toHead.y * toHead.y);
            if (behind > 0.1f)
            {
                const float yaw = cmd->viewangles.y * 3.14159265f / 180.0f;
                float speed = behind * 10.0f;
                speed = speed < 100.0f ? 100.0f : speed > 175.0f ? 175.0f : speed;
                cmd->forwardmove += (toHead.x * cosf(yaw) + toHead.y * sinf(yaw)) / behind * speed;
                cmd->sidemove += (toHead.x * sinf(yaw) - toHead.y * cosf(yaw)) / behind * speed;
            }
        }

        // Use what the gun points at: while use is held the game is told you look from your eyes to the aim point.
        // Movement is turned so you keep walking the same way. (Same as the Portal 2 build.)
        VMatrix unused;
        if ((s_VR->m_HeldCommands & (1u << VR::Held_Use))
            && !s_VR->PortalBetween(s_VR->GetRightControllerAbsPos(), unused)
            && !s_VR->PortalBetween(s_VR->GunTip(s_VR->m_SetupOrigin), unused))
        {
            const Vector to = s_VR->m_UseAimPos - s_VR->m_SetupOrigin;
            const float flat = sqrtf(to.x * to.x + to.y * to.y);
            if (flat > 0.1f || fabsf(to.z) > 0.1f)
            {
                constexpr float kDegrees = 180.0f / 3.14159265f;
                const float yaw = atan2f(to.y, to.x) * kDegrees;
                const float turn = (cmd->viewangles.y - yaw) / kDegrees;
                const float forward = cmd->forwardmove, side = cmd->sidemove;
                cmd->forwardmove = forward * cosf(turn) + side * sinf(turn);
                cmd->sidemove = side * cosf(turn) - forward * sinf(turn);
                cmd->viewangles.x = -atan2f(to.z, flat) * kDegrees;
                cmd->viewangles.y = yaw;
                cmd->viewangles.z = 0;
            }
        }
        return false;
    }

    // ---- the gun hooks ------------------------------------------------------------------------------------------
    void __fastcall p1CalcViewModelView(void *ecx, void *edx, const Vector &eyePosition, const QAngle &eyeAngles)
    {
        if (!s_VR->m_IsVREnabled)
            return p1hkViewModel.fOriginal(ecx, eyePosition, eyeAngles);
        s_GunOrigin = s_VR->GetRecommendedViewmodelAbsPos(eyePosition);
        s_GunAngles = s_VR->GetRecommendedViewmodelAbsAngle();
        s_GunHeld = true;
        p1hkViewModel.fOriginal(ecx, s_GunOrigin, s_GunAngles);
        s_GunHeld = false;

        // the eye on your body's side of a portal, as RenderView works it out
        if (void *player = LocalPlayer())
        {
            Vector eye = eyePosition;
            ReadPortalView(player).Unmap(&eye.x);
            eye = eye + s_RoomShift;
            s_VR->MoveAimLaser(player, eye);
        }
    }

    // Where the game puts the gun. Portal shifts it with the way you look, lets it bob while walking and drag behind
    // turns; in your hand it goes exactly where the hand is.
    void __fastcall p1PlaceViewModel(void *ecx, void *edx, void *owner, const Vector &eyePosition, const QAngle &eyeAngles)
    {
        if (!s_GunHeld)
            return p1hkPlace.fOriginal(ecx, owner, eyePosition, eyeAngles);
        PlaceGun(ecx);
        if (s_Guns[0] != ecx)           // here `this` is the view model itself
            s_Guns[s_Guns[0] ? 1 : 0] = ecx;
    }

    float __fastcall p1ViewModelFov(void *ecx, void *edx)
    {
        return s_VR->m_IsVREnabled ? s_VR->m_Fov : p1hkFov.fOriginal(ecx);
    }

    // For the gun's own field of view the game shifts points on the gun model (where its effects sit) sideways and up
    // or down, measured from the way you look. In VR the gun is drawn with the same view as the world, so the shift
    // only made those effects move with your head.
    typedef void(__cdecl *tAttachment)(Vector &origin, bool inverse);
    Hook<tAttachment> p1hkAttachment;

    void __cdecl p1FormatViewModelAttachment(Vector &origin, bool inverse)
    {
        if (!s_VR->m_IsVREnabled)
            p1hkAttachment.fOriginal(origin, inverse);
    }

    // ---- going through a portal ---------------------------------------------------------------------------------
    void __fastcall p1PlayerPortalled(void *ecx, void *edx, void *portal)
    {
        float matrix[12];
        const bool ours = portal && s_VR->m_IsVREnabled && ecx == LocalPlayer();
        if (ours)
            std::memcpy(matrix, static_cast<const char *>(portal) + kPortalMatrix, sizeof(matrix));
        p1hkPortalled.fOriginal(ecx, portal);
        if (!ours)
            return;
        const float turn = PortalYawChange(matrix, s_VR->m_HmdAngAbs.y);
        const float lastEye[3] = { s_LastEye.x, s_LastEye.y, s_LastEye.z };
        s_Bounce.Begin(lastEye, turn, Millis());
        s_TripTime = Millis();
        s_VR->m_RotationOffset.y += turn;
        s_VR->CarryLeadThroughPortal(turn, matrix[10] > 0.9f);
        s_CatchUp.Reset();
        s_RoomShift = Vector(0, 0, 0);
        s_VR->UpdateHMDAngles();
        s_VR->TurnHands(turn);
        s_VR->Pulse(false, 0.08f, 0.35f);
    }

    // ---- shooting -----------------------------------------------------------------------------------------------
    float __fastcall p1TraceFirePortal(void *ecx, void *edx, bool secondary, const Vector &start,
        const Vector &direction, void *trace, Vector &finalPosition, QAngle &finalAngles, int placedBy, bool test)
    {
        if (placedBy != kPlayerPlacedPortal || !s_VR->m_IsVREnabled)
            return p1hkFirePortal.fOriginal(ecx, secondary, start, direction, trace, finalPosition, finalAngles,
                placedBy, test);
        Vector handStart = s_VR->GetRightControllerAbsPos();
        Vector handDirection = s_VR->m_RightControllerForward;
        s_VR->ShotThroughPortal(handStart, handDirection);
        if (!test)
        {
            s_VR->Pulse(true, 0.06f, 0.8f);
            s_VR->m_LastShotOrange = secondary;         // the laser's colour
            s_VR->m_HasShot = true;
        }
        return p1hkFirePortal.fOriginal(ecx, secondary, handStart, handDirection, trace, finalPosition, finalAngles,
            placedBy, test);
    }

    // ---- carrying -----------------------------------------------------------------------------------------------
    // With the object across a portal, UpdateObject casts a ray from "the eye" to see that you are looking at the
    // portal you hold it through, and only then carries your aim through it. Otherwise it leaves the object at the
    // other portal. That ray starts at your hand here: held to the side, or already past the portal before your body
    // is, it misses and the object hung there. So that one call is told it hit. The game then moves what your hand
    // points at through the portal, and the object keeps following your hand.
    typedef float(__cdecl *tRayPortal)(const void *ray, const void *portal);
    Hook<tRayPortal> p1hkRayPortal;
    uintptr_t s_HeldRayReturn = 0;              // where that one call returns to
    constexpr uintptr_t kHeldRayCall = 0x3F4;

    uintptr_t FindHeldRay(uintptr_t updateObject)
    {
        const uint8_t *call = reinterpret_cast<const uint8_t *>(updateObject + kHeldRayCall);
        if (call[0] != 0xE8)
            return 0;
        int32_t jump;
        std::memcpy(&jump, call + 1, sizeof(jump));
        const uintptr_t target = updateObject + kHeldRayCall + 5 + jump;
        const uint8_t start[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x54, 0x56, 0x8B, 0x75, 0x0C };
        if (std::memcmp(reinterpret_cast<const void *>(target), start, sizeof(start)))
            return 0;
        s_HeldRayReturn = updateObject + kHeldRayCall + 5;
        return target;
    }

    // UpdateObject holds the object lower the further "your eyes" are rolled onto their side or upside down, by up
    // to your eye height. It is meant for a body tumbling out of a portal, but in VR those eyes are your hand, so
    // turning your wrist sank the object. Its two "is it rolled?" jumps are made to always skip the lowering.
    bool KeepCarryLevel(uintptr_t updateObject)
    {
        uint8_t *first = reinterpret_cast<uint8_t *>(updateObject + 0x29A);
        uint8_t *second = reinterpret_cast<uint8_t *>(updateObject + 0x309);
        const uint8_t test[] = { 0x0F, 0x2F, 0xC8, 0xF3, 0x0F, 0x11, 0x45, 0xFC, 0x76 };
        if (std::memcmp(first, test, sizeof(test)) || std::memcmp(second, test, sizeof(test))
            || first[9] != 0x5D || second[9] != 0x48)
            return false;
        for (uint8_t *jump : { first + 8, second + 8 })
        {
            DWORD old = 0;
            if (!VirtualProtect(jump, 1, PAGE_EXECUTE_READWRITE, &old))
                return false;
            *jump = 0xEB;       // jbe -> jmp
            VirtualProtect(jump, 1, old, &old);
            FlushInstructionCache(GetCurrentProcess(), jump, 1);
        }
        return true;
    }

    // Which way a held object faces. The game turns it with your eyes' heading and roll but not their pitch (some
    // objects not at all), and gives others, cubes among them, one fixed facing. In VR those eyes are your hand, so
    // here the object is locked to the hand on all three axes, as in the Portal 2 version. CGrabController's own
    // fields, read out of UpdateObject.
    // HeldObjectGap. The game holds an object 24 + 2 x (its size + 22.63, the player's half width to the corner) + an
    // offset of the grab controller's own from your hand. Setting that offset leaves 2 x size + 22.63 + gap. The game's
    // own rule that keeps the object out of your body is left alone.
    constexpr uintptr_t kDistanceOffset = 0x2064;
    constexpr float kGameReach = 24.0f + 22.63f;
    bool s_GapReady = false;

    // UpdateObject clamps your aim to 75 degrees up before placing the object, so it could not go straight above you.
    // It already has a 90 degree path for one case; the jump choosing between them is made to always take that one.
    bool AllowOverhead(uintptr_t updateObject)
    {
        uint8_t *jump = reinterpret_cast<uint8_t *>(updateObject + 0x149);
        const uint8_t expected[] = { 0x75, 0x0A, 0xF3, 0x0F, 0x10, 0x05 };     // jne; movss xmm0, -75
        if (std::memcmp(jump, expected, sizeof(expected)))
            return false;
        DWORD old = 0;
        if (!VirtualProtect(jump, 1, PAGE_EXECUTE_READWRITE, &old))
            return false;
        *jump = 0xEB;       // jne -> jmp
        VirtualProtect(jump, 1, old, &old);
        FlushInstructionCache(GetCurrentProcess(), jump, 1);
        return true;
    }

    constexpr uintptr_t kPreferredAngles = 0x2054, kHasPreferred = 0x2060;
    constexpr uintptr_t kFacingCall = 0x8BA;
    typedef QAngle *(__thiscall *tFacing)(void *grab, QAngle *out, const QAngle *relative, void *player);
    Hook<tFacing> p1hkFacing;
    bool s_FacingHooked = false;
    bool s_HasPreferred = false;        // the object's fixed facing, taken over for the length of one update

    uintptr_t FindFacing(uintptr_t updateObject)
    {
        const uint8_t *call = reinterpret_cast<const uint8_t *>(updateObject + kFacingCall);
        if (call[0] != 0xE8)
            return 0;
        int32_t jump;
        std::memcpy(&jump, call + 1, sizeof(jump));
        const uintptr_t target = updateObject + kFacingCall + 5 + jump;
        const uint8_t start[] = { 0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x3C, 0x80, 0x79, 0x49, 0x00 };
        return std::memcmp(reinterpret_cast<const void *>(target), start, sizeof(start)) ? 0 : target;
    }

    CarryGuard s_CarryGuard;
    bool s_CarryFromHand = false;       // inside our own carry update, with the hand as the eye
    Vector s_CarryOffset;               // the hand the game is told of: from your eye, and which way it points
    QAngle s_CarryAngles;
    float s_CarryYaw = 0;               // which way your body faced when those were read

    Vector s_CarryHandAt;               // the same hand, in the world
    bool s_HaveFacing = false;          // p1Facing answered during this update
    QAngle s_HandFacing;                // and with what
    void *s_Grab = nullptr;             // your grab controller
    void *s_Carrier = nullptr;          // and you, on the server
    const void *s_PassServer = nullptr;     // only compared, and read only while a trace is testing it
    int s_PassIndex = -1;

    // The game's own switch for collision between two entities (PhysDisableEntityCollisions and its opposite). Without
    // it your physics body still runs into what you carry: a soft wall, and the object knocked out of your hand.
    typedef void(__cdecl *tPairCollision)(void *first, void *second);
    tPairCollision p1CollisionOff = nullptr, p1CollisionOn = nullptr;
    void *s_ApartPlayer = nullptr;          // who does not collide
    void *s_ApartObject = nullptr;          // with what
    uint32_t s_ApartHandle = 0xFFFFFFFFu;   // and its handle, to tell whether it still exists

    QAngle *__fastcall p1Facing(void *grab, void *edx, QAngle *out, const QAngle *relative, void *player)
    {
        if (!s_CarryFromHand || !IsOurServerPlayer(player))
            return p1hkFacing.fOriginal(grab, out, relative, player);
        // An object with a fixed facing sits that way in your hand; any other keeps how you picked it up
        const QAngle *inHand = s_HasPreferred
            ? reinterpret_cast<const QAngle *>(static_cast<char *>(grab) + kPreferredAngles) : relative;
        matrix3x4_t hand;
        AngleMatrix(s_CarryAngles, hand);
        *out = TransformAnglesToWorldSpace(*inHand, hand);
        s_HandFacing = *out;
        s_HaveFacing = true;
        p1room::heldInHand[0] = inHand->x;
        p1room::heldInHand[1] = inHand->y;
        p1room::heldInHand[2] = inHand->z;
        return out;
    }

    // ---- where the carried object goes: the Portal 2 version ----------------------------------------------------
    // The game holds an object at a distance that changes with where you look and how your body stands. Here it stays
    // its own size plus HeldObjectGap along your hand (Portal 2 build: Hooks::dSetCarryTarget).
    typedef void(__thiscall *tSetTarget)(void *grab, const Vector *position, const QAngle *angles);
    Hook<tSetTarget> p1hkSetTarget;
    constexpr uintptr_t kSetTargetCall = 0xC8B;         // in UpdateObject
    constexpr uintptr_t kEntityListLoad = 0x4E;         // in SetTargetPosition: mov esi, [entity list]
    uintptr_t s_EntityList = 0;                         // where that pointer is
    constexpr int kServerMins = 0x168, kServerMaxs = 0x174;     // CBaseEntity's collision box, round its origin

    uintptr_t FindSetTarget(uintptr_t updateObject)
    {
        const uint8_t *call = reinterpret_cast<const uint8_t *>(updateObject + kSetTargetCall);
        if (call[0] != 0xE8)
            return 0;
        int32_t jump;
        std::memcpy(&jump, call + 1, sizeof(jump));
        const uintptr_t target = updateObject + kSetTargetCall + 5 + jump;
        const uint8_t start[] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x8B, 0xD1, 0xD9, 0x00, 0xD9, 0x5A, 0x04 };
        const uint8_t *load = reinterpret_cast<const uint8_t *>(target + kEntityListLoad);
        if (std::memcmp(reinterpret_cast<const void *>(target), start, sizeof(start)) || load[0] != 0x8B || load[1] != 0x35)
            return 0;
        std::memcpy(&s_EntityList, load + 2, sizeof(s_EntityList));
        return target;
    }

    const uint8_t *EntityFromHandle(uint32_t handle)
    {
        if (handle == 0xFFFFFFFFu || !s_EntityList)
            return nullptr;
        const uint8_t *list = *reinterpret_cast<const uint8_t *const *>(s_EntityList);
        const uint8_t *slot = list + (handle & 0xFFF) * 16;
        if (*reinterpret_cast<const uint32_t *>(slot + 8) != handle >> 12)
            return nullptr;
        return *reinterpret_cast<const uint8_t *const *>(slot + 4);
    }

    const uint8_t *CarriedEntity(const void *grab)
    {
        return EntityFromHandle(*reinterpret_cast<const uint32_t *>(static_cast<const char *>(grab) + p1room::kGrabAttached));
    }

    // An object that no longer exists has already been taken off the game's list, so it is only forgotten.
    void CollideAgain()
    {
        if (s_ApartObject && EntityFromHandle(s_ApartHandle) == s_ApartObject)
            p1CollisionOn(s_ApartPlayer, s_ApartObject);
        s_ApartObject = nullptr;
    }

    // The one difference from Portal 2: the physics object is not sent inside your body, where it shoves you about.
    // Only its real place is moved, out of your box by the shortest way, sideways or up over your head. What you see
    // is still drawn at your hand.
    void KeepOutOfBody(const uint8_t *player, const uint8_t *object, Vector &target)
    {
        const Vector &feet = *reinterpret_cast<const Vector *>(player + p1room::kServerAbsOrigin);
        const Vector &low = *reinterpret_cast<const Vector *>(player + kServerMins);
        const Vector &high = *reinterpret_cast<const Vector *>(player + kServerMaxs);
        const Vector &mins = *reinterpret_cast<const Vector *>(object + kServerMins);
        const Vector &maxs = *reinterpret_cast<const Vector *>(object + kServerMaxs);
        const float half = 0.5f * (std::max)(maxs.x - mins.x, maxs.y - mins.y) + 1.0f;
        const float tall = 0.5f * (maxs.z - mins.z) + 1.0f;

        const float dx = target.x - feet.x, dy = target.y - feet.y;
        const float reach = (std::max)(fabsf(dx), fabsf(dy));
        const float side = high.x + half - reach;                         // how reach inside, going sideways
        const float up = feet.z + high.z + tall - target.z;             // and going up
        if (side <= 0 || up <= 0 || target.z <= feet.z + low.z - tall)
            return;
        if (up <= side || reach < 0.1f)
            target.z += up;
        else
        {
            const float out = (high.x + half) / reach;
            target.x = feet.x + dx * out;
            target.y = feet.y + dy * out;
        }
    }

    void __fastcall p1SetTarget(void *grab, void *edx, const Vector *position, const QAngle *angles)
    {
        const uint8_t *object = s_CarryFromHand && grab == s_Grab ? CarriedEntity(grab) : nullptr;
        const uint8_t *player = object ? static_cast<const uint8_t *>(s_Carrier) : nullptr;
        if (!player)
            return p1hkSetTarget.fOriginal(grab, position, angles);
        // The wall checks skip it, or they stop at the object's own physics, which lags behind your hand
        Hooks::m_CarriedServer = object;
        s_PassServer = object;
        s_PassIndex = p1room::heldIndex;
        const uint32_t handle = *reinterpret_cast<const uint32_t *>(static_cast<char *>(grab) + p1room::kGrabAttached);
        if (p1CollisionOff && (handle != s_ApartHandle || object != s_ApartObject || player != s_ApartPlayer))
        {
            if (s_ApartPlayer == player)
                CollideAgain();
            s_ApartPlayer = const_cast<uint8_t *>(player);
            s_ApartObject = const_cast<uint8_t *>(object);
            s_ApartHandle = handle;
            p1CollisionOff(s_ApartPlayer, s_ApartObject);
        }

        Vector target = *position;
        QAngle facing = *angles;
        const Vector hand = s_CarryHandAt;
        Vector forward, right, up;
        QAngle::AngleVectors(s_CarryAngles, &forward, &right, &up);

        const float x = target.x - hand.x, y = target.y - hand.y, z = target.z - hand.z;
        const float distance = sqrtf(x * x + y * y + z * z);
        const float along = x * forward.x + y * forward.y + z * forward.z;
        const bool ahead = distance > 0.1f && distance < 250.0f && along > distance * 0.7f;

        const Vector &mins = *reinterpret_cast<const Vector *>(object + kServerMins);
        const Vector &maxs = *reinterpret_cast<const Vector *>(object + kServerMaxs);
        const Vector size = maxs - mins;
        float radius = 0.5f * sqrtf(size.x * size.x + size.y * size.y + size.z * size.z);
        if (!(radius > 8.0f && radius < 80.0f))
            radius = 34.0f;
        float held = (std::max)(radius + s_VR->m_HeldObjectGap, 8.0f);
        if (ahead)
            held = (std::min)(held, distance);      // closer only when the game pulled it in, for a wall in the way
        const Vector inHand(hand.x + forward.x * held, hand.y + forward.y * held, hand.z + forward.z * held);

        // The portal the object is going through, kept while it is on the far side.
        static const uint8_t *portalObject = nullptr;
        static VMatrix portal;
        if (portalObject != object)
            portalObject = nullptr;
        VMatrix found;
        const Vector front(inHand.x + forward.x * radius, inHand.y + forward.y * radius, inHand.z + forward.z * radius);
        const bool reaches = s_VR->PortalBetween(hand, found, s_VR->m_HeldEntity)
            || s_VR->PortalBetween(front, found, s_VR->m_HeldEntity);
        if (reaches)
        {
            portal = found;
            portalObject = object;
        }

        const Vector at = *reinterpret_cast<const Vector *>(object + p1room::kServerAbsOrigin);
        const auto squaredTo = [&at](const Vector &point) {
            const Vector d = point - at;
            return d.x * d.x + d.y * d.y + d.z * d.z;
        };
        const Vector farSide = portalObject ? portal * inHand : inHand;
        const bool beyond = portalObject && squaredTo(farSide) < squaredTo(inHand);
        if (!beyond && !reaches)
            portalObject = nullptr;

        if (beyond || reaches || ahead || squaredTo(inHand) < 100.0f * 100.0f)
        {
            target = beyond ? farSide : inHand;
            if (!beyond && !p1CollisionOff)
                KeepOutOfBody(player, object, target);
            if (s_HaveFacing)
                facing = beyond ? TransformAnglesToWorldSpace(s_HandFacing, portal.As3x4()) : s_HandFacing;

            // Drawn at its full distance: walls are handled every frame where it is drawn, not once a tick here
            Hooks::m_CarryDistance = (std::max)(radius + s_VR->m_HeldObjectGap, 8.0f);
            Hooks::m_CarryRadius = radius;
            Hooks::m_CarryAimed = s_HaveFacing;     // drawn turned with the hand
            Hooks::m_CarryTick = GetTickCount();
        }
        p1hkSetTarget.fOriginal(grab, &target, &facing);
    }

    // What you hold, as the client knows it. Empty as soon as the server lets go, so a thrown object leaves your hand.
    void *__cdecl p1HeldObject(void *)
    {
        if (!s_Grab || p1room::heldIndex < 0 || GetTickCount() - p1room::heldTick > 100 || IsBadReadPtr(s_Grab, 0x2058))
            return nullptr;
        const uint32_t handle = *reinterpret_cast<const uint32_t *>(static_cast<char *>(s_Grab) + p1room::kGrabAttached);
        if (handle == 0xFFFFFFFFu || static_cast<int>(handle & 0xFFF) != p1room::heldIndex)
            return nullptr;
        return s_Game->GetClientEntity(p1room::heldIndex);
    }

    // ---- walking with something in your hands ---------------------------------------------------------------------
    // Portal 2 lets you walk through what you carry; in Portal 1 it is a wall between you and the wall. So the check for
    // what your movement runs into leaves it out, on the server and in the client's prediction of it. A dropped object
    // stays left out until you are clear of it, or you could be stuck inside it.
    typedef bool(__thiscall *tShouldHit)(void *filter, void *entity, int contentsMask);
    Hook<tShouldHit> p1hkServerHit, p1hkClientHit;

    bool IsMovement(const void *filter)
    {
        const int group = *reinterpret_cast<const int *>(static_cast<const char *>(filter) + 8);    // CTraceFilterSimple
        return group == 8 || group == 5;    // COLLISION_GROUP_PLAYER_MOVEMENT, COLLISION_GROUP_PLAYER
    }

    bool Overlaps(const uint8_t *player, const uint8_t *object, float side = 6.0f)   // a turned cube reaches past its box
    {
        const auto at = [](const uint8_t *entity, int offset) { return *reinterpret_cast<const Vector *>(entity + offset); };
        const Vector a = at(player, p1room::kServerAbsOrigin), b = at(object, p1room::kServerAbsOrigin);
        const Vector aLow = a + at(player, kServerMins), aHigh = a + at(player, kServerMaxs);
        const Vector bLow = b + at(object, kServerMins), bHigh = b + at(object, kServerMaxs);
        return aLow.x < bHigh.x + side && bLow.x < aHigh.x + side && aLow.y < bHigh.y + side
            && bLow.y < aHigh.y + side && aLow.z < bHigh.z - 1.0f && bLow.z < aHigh.z - 1.0f;   // standing on it is not inside
    }

    // After you let go, the two collide again as soon as you are clear of it.
    void RestoreCollision(void *player)
    {
        if (!s_ApartObject)
            return;
        if (player != s_ApartPlayer)
        {
            s_ApartObject = nullptr;        // a new level: the old pair went with the old one
            return;
        }
        const bool held = s_Grab && GetTickCount() - p1room::heldTick <= 100 && !IsBadReadPtr(s_Grab, 0x2058)
            && CarriedEntity(s_Grab) == s_ApartObject;
        if (held)
            return;
        if (EntityFromHandle(s_ApartHandle) == s_ApartObject
            && Overlaps(static_cast<const uint8_t *>(player), static_cast<const uint8_t *>(s_ApartObject), 16.0f))
            return;     // well clear first: shapes that still touch when they start colliding are thrown apart
        CollideAgain();
    }

    // How far the carried object is from where it should be: the game lets go when that gets large. Standing in it
    // against a wall it cannot reach your hand, so while you are inside it that does not count.
    typedef float(__thiscall *tGrabError)(void *grab);
    Hook<tGrabError> p1hkGrabError;
    constexpr int kGrabError = 0x3C;        // CGrabController: the smoothed error, kept between calls

    float __fastcall p1GrabError(void *grab, void *edx)
    {
        const float error = p1hkGrabError.fOriginal(grab);
        if (grab != s_Grab || !s_ApartObject || CarriedEntity(grab) != s_ApartObject
            || !Overlaps(static_cast<const uint8_t *>(s_ApartPlayer), static_cast<const uint8_t *>(s_ApartObject), 16.0f))
            return error;
        *reinterpret_cast<float *>(static_cast<char *>(grab) + kGrabError) = 0;     // none left over for later
        return 0;
    }

    bool __fastcall p1ServerHit(void *filter, void *edx, void *entity, int contentsMask)
    {
        if (entity && entity == s_PassServer && s_Carrier && IsMovement(filter)
            && *reinterpret_cast<void **>(static_cast<char *>(filter) + 4) == s_Carrier)   // only your own movement
        {
            const bool held = s_Grab && GetTickCount() - p1room::heldTick <= 100 && !IsBadReadPtr(s_Grab, 0x2058)
                && CarriedEntity(s_Grab) == entity;
            if (held || Overlaps(static_cast<const uint8_t *>(s_Carrier), static_cast<const uint8_t *>(entity)))
                return false;
            s_PassServer = nullptr;
            s_PassIndex = -1;
        }
        return p1hkServerHit.fOriginal(filter, entity, contentsMask);
    }

    bool __fastcall p1ClientHit(void *filter, void *edx, void *entity, int contentsMask)
    {
        if (entity && s_PassIndex >= 0 && IsMovement(filter) && s_Game->GetClientEntity(s_PassIndex) == entity)
            return false;
        return p1hkClientHit.fOriginal(filter, entity, contentsMask);
    }

    float __cdecl p1RayPortal(const void *ray, const void *portal)
    {
        const uintptr_t caller = reinterpret_cast<uintptr_t>(_ReturnAddress());
        const float along = p1hkRayPortal.fOriginal(ray, portal);
        if (along >= 0 || !s_CarryFromHand || caller != s_HeldRayReturn)
            return along;
        return 0;
    }

    bool __fastcall p1UpdateObject(void *ecx, void *edx, void *player, float error)
    {
        const bool before = s_VR->m_OverrideEyeAngles;
        const bool wasCarrying = IsOurServerPlayer(player);
        if (wasCarrying)
        {
            s_VR->m_OverrideEyeAngles = false;          // the player's own eye, not the hand
            Vector eye;
            p1hkEyePosition.fOriginal(player, &eye);
            const float at[3] = { eye.x, eye.y, eye.z };
            const float yaw = p1hkEyeAngles.fOriginal(player).y;
            static bool waited = false;
            const bool wait = s_CarryGuard.BodyAhead(at, s_TripTime, Millis());
            if (!wait)
            {
                s_CarryOffset = s_VR->GetRightControllerAbsPos(eye) - eye;
                s_CarryAngles = s_VR->GetRightControllerAbsAngleConst();
                s_CarryYaw = yaw;
            }
            else if (!waited)
            {
                // Your body is through and the hand is not turned yet: keep it where it was, turned with your body
                const float turn = remainderf(yaw - s_CarryYaw, 360.0f);
                VectorPivotXY(s_CarryOffset, { 0, 0, 0 }, turn);
                s_CarryAngles.y += turn;
            }
            waited = wait;
        }
        s_VR->m_OverrideEyeAngles = wasCarrying;
        s_CarryFromHand = wasCarrying;
        s_HaveFacing = false;
        if (wasCarrying)
        {
            s_Grab = ecx;
            s_Carrier = player;
            Vector eye;
            p1hkEyePosition.fOriginal(player, &eye);
            s_CarryHandAt = eye + s_CarryOffset;
            const uint32_t held = *reinterpret_cast<const uint32_t *>(static_cast<char *>(ecx) + p1room::kGrabAttached);
            p1room::heldIndex = held == 0xFFFFFFFFu ? -1 : static_cast<int>(held & 0xFFF);
            p1room::heldTick = GetTickCount();
        }
        // The fixed facing would be applied after ours, so it is hidden from this update and put back
        uint8_t &preferred = *(static_cast<uint8_t *>(ecx) + kHasPreferred);
        const uint8_t had = preferred;
        const bool takeOver = wasCarrying && s_FacingHooked;
        if (takeOver)
        {
            s_HasPreferred = had != 0;
            preferred = 0;
        }
        float &offset = *reinterpret_cast<float *>(static_cast<char *>(ecx) + kDistanceOffset);
        const float hadOffset = offset;
        if (wasCarrying && s_GapReady)
            offset = s_VR->m_HeldObjectGap - kGameReach;
        const bool result = p1hkCarry.fOriginal(ecx, player, error);
        if (wasCarrying && s_GapReady)
            offset = hadOffset;
        if (takeOver)
            preferred = had;
        s_CarryFromHand = false;
        s_VR->m_OverrideEyeAngles = before;
        return result;
    }

    // While something is carried, the game is told the hand is its eye. The hand is measured from the server's own
    // eye, not from the one on screen: that one trails behind, and just after a portal it is still at the entrance,
    // which put the held object across the room and lost it.
    template <class Call> Vector *FromHand(void *ecx, Vector *out, Call original)
    {
        const bool carrying = s_VR->m_OverrideEyeAngles;
        s_VR->m_OverrideEyeAngles = false;          // the game's own answer, also from anything it asks on the way
        Vector *result = original(ecx, out);
        s_VR->m_OverrideEyeAngles = carrying;
        if (carrying && s_VR->m_IsVREnabled && IsOurServerPlayer(ecx))
            *result = *result + s_CarryOffset;
        return result;
    }

    Vector *__fastcall p1ShootPosition(void *ecx, void *edx, Vector *out)
    {
        return FromHand(ecx, out, p1hkShootPosition.fOriginal);
    }

    Vector *__fastcall p1EyePosition(void *ecx, void *edx, Vector *out)
    {
        return FromHand(ecx, out, p1hkEyePosition.fOriginal);
    }

    QAngle &__fastcall p1EyeAngles(void *ecx, void *edx)
    {
        if (s_VR->m_OverrideEyeAngles && s_VR->m_IsVREnabled && IsOurServerPlayer(ecx))
            return s_CarryAngles;
        return p1hkEyeAngles.fOriginal(ecx);
    }

    // ---- the arm on the gun -------------------------------------------------------------------------------------
    // Portal's first person gun comes with an arm that ends in mid-air once the gun is in your hand. Its materials
    // are told not to draw. Numbers checked in Portal's MaterialSystem.dll and engine.dll.
    typedef void(__thiscall *tDrawModel)(void *, const void *state, const void *info, void *bones);
    Hook<tDrawModel> p1hkDrawModel;

    template <class F> F Method(void *object, int slot)
    {
        return reinterpret_cast<F>((*static_cast<void ***>(object))[slot]);
    }

    bool IsArmName(const std::string &name)
    {
        for (const char *word : { "arm", "hand", "chell", "glove", "skin" })
            if (name.find(word) != std::string::npos)
                return true;
        return false;
    }

    // studiohdr_t, as far as needed: the model's name and where its materials are listed
    void HideGunArm(const char *model)
    {
        static const char *lastModel = nullptr;
        static DWORD lastTime = 0;
        const DWORD now = Millis();
        if (model == lastModel && now - lastTime < 2000)        // again now and then: a new level loads them afresh
            return;
        lastModel = model;
        lastTime = now;

        void *materials = s_Game->m_MaterialSystem;
        const auto find = Method<void *(__thiscall *)(void *, const char *, const char *, bool, const char *)>(materials, 71);
        const int textureCount = *reinterpret_cast<const int *>(model + 0xCC);
        const char *textures = model + *reinterpret_cast<const int *>(model + 0xD0);
        const int pathCount = *reinterpret_cast<const int *>(model + 0xD4);
        const int *paths = reinterpret_cast<const int *>(model + *reinterpret_cast<const int *>(model + 0xD8));
        if (textureCount <= 0 || textureCount > 32 || pathCount <= 0 || pathCount > 16)
            return;

        for (int i = 0; i < textureCount; ++i)
        {
            const char *texture = textures + i * 64;
            const std::string name = texture + *reinterpret_cast<const int *>(texture);
            void *material = nullptr;
            bool missing = true;
            std::string full;
            for (int j = 0; j < pathCount && missing; ++j)
            {
                full = std::string(model + paths[j]) + name;
                material = find(materials, full.c_str(), "Model textures", false, nullptr);
                missing = !material || Method<bool(__thiscall *)(void *)>(material, 42)(material);
            }
            // A missing material is the purple one.
            const bool hide = material && (missing || IsArmName(name));
            if (hide)
                Method<void(__thiscall *)(void *, int, bool)>(material, 29)(material, 1 << 2 /* NO_DRAW */, true);
        }
    }

    // Where the beam starts: the gun model's "muzzle" attachment, kept relative to the gun so that VR::UpdateAim can
    // place it on the hand. Taken from the drawn skeleton, so it follows the recoil.
    void RememberMuzzle(const char *model, const void *info, const void *bones)
    {
        const int count = *reinterpret_cast<const int *>(model + 0x9C);
        const int attachments = *reinterpret_cast<const int *>(model + 0xF0);
        const char *list = model + *reinterpret_cast<const int *>(model + 0xF4);
        if (!bones || attachments < 0 || attachments > 64)
            return;
        for (int i = 0; i < attachments; ++i)
        {
            const char *attachment = list + i * 92;                     // mstudioattachment_t
            if (std::strcmp(attachment + *reinterpret_cast<const int *>(attachment), "muzzle"))
                continue;
            const int bone = *reinterpret_cast<const int *>(attachment + 8);
            if (bone < 0 || bone >= count)
                return;
            const float *local = reinterpret_cast<const float *>(attachment + 12);
            const float *m = static_cast<const float *>(bones) + bone * 12;
            const Vector &origin = *static_cast<const Vector *>(info);
            const QAngle &angles = *reinterpret_cast<const QAngle *>(static_cast<const char *>(info) + sizeof(Vector));
            float world[3];
            for (int r = 0; r < 3; ++r)
                world[r] = m[r * 4] * local[3] + m[r * 4 + 1] * local[7] + m[r * 4 + 2] * local[11] + m[r * 4 + 3];
            const Vector from(world[0] - origin.x, world[1] - origin.y, world[2] - origin.z);
            Vector forward, right, up;
            QAngle::AngleVectors(angles, &forward, &right, &up);
            s_VR->m_MuzzleOffset = Vector(DotProduct(from, forward), DotProduct(from, right), DotProduct(from, up));
            s_VR->m_GunDrawnTick = GetTickCount();
            return;
        }
    }

    // ---- the gun stays on the hand ------------------------------------------------------------------------------
    // out = a * b, both 3x4 (rotation and position)
    void Combine(const float *a, const float *b, float *out)
    {
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 4; ++c)
                out[r * 4 + c] = a[r * 4] * b[c] + a[r * 4 + 1] * b[4 + c] + a[r * 4 + 2] * b[8 + c]
                    + (c == 3 ? a[r * 4 + 3] : 0.0f);
    }

    void Invert(const float *m, float *out)
    {
        for (int r = 0; r < 3; ++r)
        {
            for (int c = 0; c < 3; ++c)
                out[r * 4 + c] = m[c * 4 + r];
            out[r * 4 + 3] = -(m[r] * m[3] + m[4 + r] * m[7] + m[8 + r] * m[11]);
        }
    }

    void Placement(const Vector &origin, const QAngle &angles, float *out)
    {
        Vector forward, right, up;
        QAngle::AngleVectors(angles, &forward, &right, &up);
        const float m[12] = { forward.x, -right.x, up.x, origin.x,
                              forward.y, -right.y, up.y, origin.y,
                              forward.z, -right.z, up.z, origin.z };
        std::memcpy(out, m, sizeof(m));
    }

    // The gun's skeleton can be worked out before the gun is moved to the hand, and is then drawn where it was.
    // One bone that holds still within the model shows how far off the whole gun is. In Portal's own gun that is the
    // first. Replacement models may start with an elbow that the animations move; theirs is the one called "root".
    void KeepGunOnHand(const char *model, const void *info, void *bones)
    {
        static float local[12], candidate[12];
        static int steady = 0;
        static bool known = false;
        const int count = *reinterpret_cast<const int *>(model + 0x9C);
        if (!bones || count < 1 || count > 128 || s_Game->m_VguiSurface->IsCursorVisible())
            return;
        int anchor = 0;
        const char *parts = model + *reinterpret_cast<const int *>(model + 0xA0);
        for (int i = 0; i < count && !anchor; ++i)
        {
            const char *part = parts + i * 216;
            if (!std::strcmp(part + *reinterpret_cast<const int *>(part), "root"))
                anchor = i;
        }
        float *all = static_cast<float *>(bones);
        float *bone = all + anchor * 12;
        const Vector &origin = *static_cast<const Vector *>(info);
        const QAngle &angles = *reinterpret_cast<const QAngle *>(static_cast<const char *>(info) + sizeof(Vector));
        float placed[12], back[12];
        Placement(origin, angles, placed);

        if (!known)         // learnt from a few frames that agree
        {
            float seen[12];
            Invert(placed, back);
            Combine(back, bone, seen);
            float difference = 0;
            for (int i = 0; i < 12; ++i)
                difference += std::fabs(seen[i] - candidate[i]);
            steady = difference < 0.05f ? steady + 1 : 0;
            std::memcpy(candidate, seen, sizeof(seen));
            if (steady >= 20)
            {
                known = true;
                std::memcpy(local, seen, sizeof(seen));
            }
            return;
        }

        const Vector away = origin - s_GunOrigin;
        if (DotProduct(away, away) > 100.0f * 100.0f)      // nothing placed it lately
            return;
        float wanted[12], should[12], move[12];
        Placement(s_GunOrigin, s_GunAngles, wanted);
        Combine(wanted, local, should);
        Invert(bone, back);
        Combine(should, back, move);
        for (int i = 0; i < count; ++i)
        {
            float moved[12];
            Combine(move, all + i * 12, moved);
            std::memcpy(all + i * 12, moved, sizeof(moved));
        }
    }

    // The copy at the other portal: every bone moved through (see p1DrawViewModels)
    void DrawMovedGun(void *ecx, const void *state, const void *info, const char *model, const void *bones)
    {
        const int count = *reinterpret_cast<const int *>(model + 0x9C);
        static float moved[256 * 12];
        if (!bones || count < 1 || count > 256)
            return;
        for (int i = 0; i < count; ++i)
            Combine(s_Exit.m, static_cast<const float *>(bones) + i * 12, moved + i * 12);
        p1hkDrawModel.fOriginal(ecx, state, info, moved);
    }

    // ---- the carried object is drawn at your hand (Portal 2 build: Hooks::DrawAtHand) ----------------------------
    // The real one is a physics body that follows your hand a few server ticks late and in uneven steps, which shows
    // as trailing and stutter. The start of ModelRenderInfo_t in this game's engine:
    struct P1ModelInfo
    {
        Vector origin;
        QAngle angles;
        const void *renderable;
        const void *model;
    };
    constexpr size_t kModelInfoSize = 0x48;

    void DrawAtHand(void *ecx, const void *state, const void *info, const P1ModelInfo &base, const Vector &target,
        const QAngle *turn, void *bones)
    {
        const char *studio = state ? *static_cast<const char *const *>(state) : nullptr;
        const int count = studio ? *reinterpret_cast<const int *>(studio + 0x9C) : 0;
        if (!bones || count < 1 || count > 256)
            return p1hkDrawModel.fOriginal(ecx, state, info, bones);

        float from[12], to[12], back[12], change[12];
        Placement(base.origin, base.angles, from);
        Placement(target, turn ? *turn : base.angles, to);
        Invert(from, back);
        Combine(to, back, change);
        static float moved[256 * 12];
        for (int i = 0; i < count; ++i)
            Combine(change, static_cast<const float *>(bones) + i * 12, moved + i * 12);

        alignas(4) uint8_t there[kModelInfoSize];
        std::memcpy(there, info, sizeof(there));
        reinterpret_cast<P1ModelInfo *>(there)->origin = target + (static_cast<const P1ModelInfo *>(info)->origin - base.origin);
        p1hkDrawModel.fOriginal(ecx, state, there, moved);
    }

    // True when this model belongs to what you carry, and it has been drawn here
    bool DrawCarried(void *ecx, const void *state, const void *info, void *bones)
    {
        if (!s_VR->m_HeldRenderable || !info)
            return false;
        const P1ModelInfo &model = *static_cast<const P1ModelInfo *>(info);
        static Vector carriedAt;
        static const void *carried = nullptr;
        static const void *carriedModel = nullptr;
        static bool carriedFar = false;     // the game has it on the other side of the portal from your hand
        const auto squaredTo = [](const Vector &a, const Vector &b) {
            const Vector d = a - b;
            return d.x * d.x + d.y * d.y + d.z * d.z;
        };
        const auto draw = [&](const P1ModelInfo &base, bool beyond) {
            if (Hooks::m_DrawingZoom)
                return true;                // what you carry would fill the zoomed view
            const Vector &to = beyond ? s_VR->m_HeldFarAt : s_VR->m_HeldDrawAt;
            const QAngle *turn = !s_VR->m_HeldDrawTurned ? nullptr
                : beyond ? &s_VR->m_HeldFarAngles : &s_VR->m_HeldDrawAngles;
            DrawAtHand(ecx, state, info, base, to, turn, bones);
            return true;
        };

        if (model.renderable == s_VR->m_HeldRenderable)
        {
            carriedAt = model.origin;
            carried = s_VR->m_HeldRenderable;
            carriedModel = model.model;
            carriedFar = s_VR->m_HeldPortalValid
                && squaredTo(model.origin, s_VR->m_HeldFarAt) < squaredTo(model.origin, s_VR->m_HeldDrawAt);
            if (!carriedFar && !s_VR->m_HeldReachesPortal)
                s_VR->m_HeldPortalValid = false;    // back on your side
            return draw(model, carriedFar);
        }
        if (carried != s_VR->m_HeldRenderable)
            return false;
        // The game's second copy of an object that is halfway through a portal: exactly where the portal puts it.
        if (s_VR->m_HeldPortalValid && model.model == carriedModel)
        {
            const Vector there = s_VR->m_HeldPortal * carriedAt;
            if (squaredTo(model.origin, there) < 8.0f * 8.0f
                || squaredTo(s_VR->m_HeldPortal * model.origin, carriedAt) < 8.0f * 8.0f)
                return draw(model, !carriedFar);
        }
        if (squaredTo(model.origin, carriedAt) < 1.0f)     // sits exactly on it, so it belongs to it
        {
            P1ModelInfo base = model;
            base.origin = carriedAt;
            return draw(base, carriedFar);
        }
        return false;
    }

    void __fastcall p1DrawModel(void *ecx, void *edx, const void *state, const void *info, void *bones)
    {
        const char *model = state ? *static_cast<const char *const *>(state) : nullptr;    // DrawModelState_t
        if (s_DrawingCopy)          // only the gun, only where it comes out
        {
            if (model && std::strstr(model + 0xC, "v_portalgun"))
            {
                HideGunArm(model);
                DrawMovedGun(ecx, state, info, model, bones);
            }
            return;
        }
        if (model && s_VR->m_IsVREnabled && std::strstr(model + 0xC, "v_portalgun"))
        {
            HideGunArm(model);
            // Only without InvalidateBoneCache: this holds one bone still, which also cancels the recoil
            if (!p1InvalidateBones)
                KeepGunOnHand(model, info, bones);
            RememberMuzzle(model, info, bones);
        }
        if (DrawCarried(ecx, state, info, bones))
            return;
        p1hkDrawModel.fOriginal(ecx, state, info, bones);
    }
}

Hooks::Hooks(Game *game)
{
    if (MH_Initialize() != MH_OK)
    {
        Game::errorMsg("Failed to init MinHook");
        return;
    }
    m_Game = s_Game = game;
    m_VR = s_VR = game->m_VR;
    initSourceHooks();
}

int Hooks::initSourceHooks()
{
    const Offsets &at = *m_Game->m_Offsets;
    void *views = m_Game->GetInterface("engine.dll", "VEngineRenderView014");
    void **table = views ? *static_cast<void ***>(views) : nullptr;

    p1SetOrigin = reinterpret_cast<tSetOrigin>(at.SetLocalOrigin.address);
    p1SetAngles = reinterpret_cast<tSetAngles>(at.SetLocalAngles.address);
    // An extra: without it the gun is kept on the hand the older way (KeepGunOnHand)
    p1InvalidateBones = reinterpret_cast<tInvalidateBones>(SigScanner::FindUnique("client.dll",
        "A1 ? ? ? ? 48 C7 81 20 08 00 00 FF FF 7F FF 89 81 5C 05 00 00 C3"));
    if (!p1InvalidateBones)
        modLog("mod", "bone cache function not found");

    // All or nothing: half a set of hooks would leave the game in a state nobody has thought about.
    const bool made = table
        && Make(p1hkRenderView, at.RenderView.address, &p1RenderView)
        && Make(p1hkPush3DDepth, reinterpret_cast<uintptr_t>(table[37]), &p1Push3DDepth)
        && Make(p1hkPush3D, reinterpret_cast<uintptr_t>(table[38]), &p1Push3D)
        && Make(p1hkMove, at.CreateMove.address, &p1CreateMove)
        && Make(p1hkViewModel, at.CalcViewModelView.address, &p1CalcViewModelView)
        && Make(p1hkPlace, at.ViewModelPlace.address, &p1PlaceViewModel)
        && Make(p1hkFov, at.GetViewModelFOV.address, &p1ViewModelFov)
        && Make(p1hkPortalled, at.PlayerPortalled.address, &p1PlayerPortalled)
        && Make(p1hkFirePortal, at.TraceFirePortal.address, &p1TraceFirePortal)
        && Make(p1hkCarry, at.UpdateObject.address, &p1UpdateObject)
        && Make(p1hkShootPosition, at.ShootPosition.address, &p1ShootPosition)
        && Make(p1hkEyePosition, at.EyePosition.address, &p1EyePosition)
        && Make(p1hkEyeAngles, at.EyeAngles.address, &p1EyeAngles);
    // Without it VR runs, but an object held across a portal stays at the other side.
    if (made)
    {
        const bool hooked = Make(p1hkRayPortal, FindHeldRay(at.UpdateObject.address), &p1RayPortal);
        if (!hooked)
            modLog("mod", "carrying across portals: ray test not found");
        if (!KeepCarryLevel(at.UpdateObject.address))
            modLog("mod", "held object height: game code not as expected");
        // addss xmm3, [esi+2064h]: the offset is where it is expected
        const uint8_t addsOffset[] = { 0xF3, 0x0F, 0x58, 0x9E, 0x64, 0x20, 0x00, 0x00 };
        s_GapReady = !std::memcmp(reinterpret_cast<const void *>(at.UpdateObject.address + 0x651), addsOffset, sizeof(addsOffset));
        if (!s_GapReady)
            modLog("mod", "HeldObjectGap: game code not as expected");
        if (!AllowOverhead(at.UpdateObject.address))
            modLog("mod", "held object overhead: game code not as expected");
        s_FacingHooked = Make(p1hkFacing, FindFacing(at.UpdateObject.address), &p1Facing);
        if (!s_FacingHooked)
            modLog("mod", "held object turning: game code not found");
        const bool inHand = Make(p1hkSetTarget, FindSetTarget(at.UpdateObject.address), &p1SetTarget);
        if (inHand)
            GetHeldObject = &p1HeldObject;
        if (!inHand)
            modLog("mod", "held object position: game code not found");
    }
    // Only looks, so VR runs without it.
    if (made && m_Game->m_ModelRender)
        Make(p1hkDrawModel, reinterpret_cast<uintptr_t>((*reinterpret_cast<void ***>(m_Game->m_ModelRender))[19]),
            &p1DrawModel);
    // An extra, so VR runs without it.
    if (made)
    {
        void *format = SigScanner::FindUnique("client.dll",
            "55 8B EC 83 EC 14 8B 0D ? ? ? ? 56 57 8B 01 FF 50 30 8B F0 8B 7D 08 D9 46 38 DD 05 ? ? ? ? DC C9 DD 05");
        const bool hooked = Make(p1hkAttachment, reinterpret_cast<uintptr_t>(format), &p1FormatViewModelAttachment);
        if (!hooked)
            modLog("mod", "gun effect points: function not found");
    }
    // Looking, shooting and walking through portals in your room. An extra: without it VR runs, portals in your
    // room are walls. CProp_Portal's UTIL_Portal_FirstAlongRay, in client.dll.
    if (made)
    {
        UTIL_Portal_FirstAlongRay = reinterpret_cast<tUTIL_Portal_FirstAlongRay>(SigScanner::FindUnique("client.dll",
            "55 8B EC 83 EC 10 8B 0D ? ? ? ? 33 C0 89 45 FC 89 4D F4 85 C9 0F 84"));
        if (!UTIL_Portal_FirstAlongRay)
            modLog("room", "portals in your room: function not found");
    }
    // Your body where you stand while you peek. An extra, so VR runs without it.
    if (made && !HookOwnBody())
        modLog("room", "peeking: body functions not found");
    // The gun at the other portal. An extra, so VR runs without it.
    if (made && p1hkDrawModel.pTarget)
    {
        void *viewModels = SigScanner::FindUnique("client.dll",
            "55 8B EC 81 EC 0C 01 00 00 8B 15 ? ? ? ? 53 56 33 F6 8B D9 89 75 C0 89 75 C4");
        const bool hooked = Make(p1hkViewModels, reinterpret_cast<uintptr_t>(viewModels), &p1DrawViewModels);
        if (!hooked)
            modLog("mod", "gun at the other portal: function not found");
    }
    // Room-scale. An extra: without these two VR runs, and walking in your room only moves the camera.
    if (made)
    {
        p1room::setAbsOrigin = reinterpret_cast<p1room::tSetAbsOrigin>(SigScanner::FindUnique("server.dll",
            "55 8B EC 83 EC 40 56 57 8B F1 E8 ? ? ? ? 8B 7D 08 F3 0F 10 07 0F 2E 86 7C 02 00 00"));
        void *commands = SigScanner::FindUnique("server.dll",
            "55 8B EC B8 54 15 00 00 E8 ? ? ? ? BA 3F 00 00 00 8D 8D F4 EA FF FF");
        const bool hooked = p1room::setAbsOrigin
            && Make(p1hkUsercmds, reinterpret_cast<uintptr_t>(commands), &p1ProcessUsercmds);
        if (!hooked)
            p1room::setAbsOrigin = nullptr;
        if (!hooked)
            modLog("room", "room-scale: server functions not found");
    }
    // Walking past what you carry. An extra: without it the object blocks you as in the flat game.
    if (made)
    {
        const bool server = Make(p1hkServerHit, reinterpret_cast<uintptr_t>(SigScanner::FindUnique("server.dll",
            "55 8B EC 53 8B 5D 0C 56 8B 75 08 57 53 56 8B F9 E8 ? ? ? ? 83 C4 08 84 C0 74 7E 8B 47 04")), &p1ServerHit);
        const bool client = server && Make(p1hkClientHit, reinterpret_cast<uintptr_t>(SigScanner::FindUnique("client.dll",
            "55 8B EC 53 8B 5D 0C 56 8B 75 08 57 53 56 8B F9 E8 ? ? ? ? 83 C4 08 84 C0 75 09 5F 5E 32 C0")), &p1ClientHit);
        if (!client)
            modLog("mod", "movement filter not found: carried object blocks you");
    }
    // Your physics body and the carried object pass through each other. Needs the room-scale tick to switch it back.
    if (made && p1room::setAbsOrigin)
    {
        p1CollisionOff = reinterpret_cast<tPairCollision>(SigScanner::FindUnique("server.dll",
            "55 8B EC 56 8B 75 08 85 F6 74 27 57 8B 7D 0C 85 FF 74 1E 8B 0D ? ? ? ? 57 56 8B 01 FF 50 04"));
        p1CollisionOn = reinterpret_cast<tPairCollision>(SigScanner::FindUnique("server.dll",
            "55 8B EC 56 8B 75 08 85 F6 74 27 57 8B 7D 0C 85 FF 74 1E 8B 0D ? ? ? ? 57 56 8B 01 FF 50 08"));
        if (!p1CollisionOn)
            p1CollisionOff = nullptr;
        if (!p1CollisionOff)
            modLog("mod", "collision switch not found: carried object pushes you");
        const bool kept = p1CollisionOff && Make(p1hkGrabError, reinterpret_cast<uintptr_t>(SigScanner::FindUnique("server.dll",
            "53 8B DC 83 EC 08 83 E4 F0 83 C4 04 55 8B 6B 04 89 6C 24 04 8B EC F3 0F 10 0D ? ? ? ? 81 EC A8 00 00 00 56 8B F1 57 0F 2F 4E 38")), &p1GrabError);
        if (!kept)
            modLog("mod", "grip check not found");
    }
    // Subtitles. An extra, so VR runs without it.
    if (made)
    {
        void *caption = SigScanner::FindUnique("client.dll",
            "55 8B EC B8 0C 24 00 00 E8 ? ? ? ? 80 7D 18 00 53 8B D9 89 5D FC 75");
        const bool hooked = Make(p1hkCaption, reinterpret_cast<uintptr_t>(caption), &p1Caption);
        if (!hooked)
            modLog("captions", "caption function not found, no subtitles");
    }
    if (!made || MH_EnableHook(MH_ALL_HOOKS) != MH_OK)
    {
        Game::errorMsg("Portal 1 VR could not install its hooks. See pvr_mod.log.");
        MH_DisableHook(MH_ALL_HOOKS);
        return 0;
    }
    modLog("mod", "Portal 1 hooks installed");
    return 1;
}

Hooks::~Hooks()
{
    MH_DisableHook(MH_ALL_HOOKS);
    MH_Uninitialize();
}

// Portal 2's separate gun lights; nothing to do here.
void Hooks::UpdateHandGunEffects(void *player, void *weapon) {}

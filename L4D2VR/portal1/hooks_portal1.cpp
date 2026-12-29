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
#include "portal_turn.h"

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
            modLog("portal", ok ? "looking through a portal: the game's own view move is followed"
                                : "looking through a portal: this client.dll is not known, not followed");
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
        for (void *&gun : s_Guns)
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
            gun = nullptr;
        }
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
        {
            // A jump of the game's own eye position: how a trip through a portal looks from here
            static Vector last;
            const Vector moved = position - last;
            if (DotProduct(moved, moved) > 30.0f * 30.0f)
            {
                char line[200];
                sprintf_s(line, sizeof(line), "eye jumped at %lu: %.0f %.0f %.0f -> %.0f %.0f %.0f, looking %.0f",
                    Millis(), last.x, last.y, last.z, position.x, position.y, position.z, setup.angles.y);
                modLog("portal", line);
            }
            last = position;
        }
        // The game's eye may already be through a portal. Work everything out on your body's side of it.
        void *player = LocalPlayer();
        const PortalView view = ReadPortalView(player);
        view.Unmap(&position.x);
        {
            static bool was = false;
            if (view.on != was)
            {
                was = view.on;
                char line[220];
                sprintf_s(line, sizeof(line), "view %s a portal at %lu: game eye %.0f %.0f %.0f, your side %.0f %.0f %.0f",
                    was ? "moved through" : "back from", Millis(), setup.origin.x, setup.origin.y, setup.origin.z,
                    position.x, position.y, position.z);
                modLog("portal", line);
            }
        }
        {
            float eye[3] = { position.x, position.y, position.z };
            // With the game's view move followed, its own frames are right and none needs replacing
            const bool changed = !PortalViewKnown() && s_Bounce.Correct(eye, Millis());
            if (Millis() - s_TripTime < 700)
            {
                char line[220];
                sprintf_s(line, sizeof(line), "after trip %lu: game eye %.0f %.0f %.0f, drawn from %.0f %.0f %.0f",
                    Millis() - s_TripTime, position.x, position.y, position.z, eye[0], eye[1], eye[2]);
                modLog("portal", line);
            }
            if (changed)
                position = Vector(eye[0], eye[1], eye[2]);
        }
        s_LastEye = position;
        s_VR->m_SetupOrigin = position;
        const float drawn[3] = { position.x, position.y, position.z };
        const float turnBack = PortalViewKnown() ? 0.0f : s_Bounce.StillTurned(drawn, Millis());
        GunToEye(position, turnBack, view);

        const Vector head = s_VR->GetViewAngle();
        QAngle angles(head.x, head.y, head.z);
        s_Game->m_EngineClient->SetViewAngles(angles);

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
        const QAngle seen = Through(view, QAngle(eye.angles.x, eye.angles.y, eye.angles.z));
        eye.angles = Vector(seen.x, seen.y, seen.z);

        // The HUD would be drawn flat across each eye.
        const int eyeDraw = whatToDraw & ~RENDERVIEW_DRAWHUD;
        CViewSetup left = eye, right = eye;
        QAngle turned(angles.x, angles.y - turnBack, angles.z);
        const Vector leftEye = position + TurnedBack(s_VR->GetViewOriginLeft(position) - position, turnBack);
        const Vector rightEye = position + TurnedBack(s_VR->GetViewOriginRight(position) - position, turnBack);
        if (view.on)
        {
            // Half way through a portal the wall it sits on would count as in the way
            left.origin = Through(view, leftEye);
            right.origin = Through(view, rightEye);
        }
        else
        {
            left.origin = s_VR->TraceEye(static_cast<uint32_t *>(player), position, leftEye, turned);
            right.origin = s_VR->TraceEye(static_cast<uint32_t *>(player), position, rightEye, turned);
        }

        DrawEye(ecx, left, s_VR->m_LeftEyeTexture, VR::Texture_LeftEye, clearFlags, eyeDraw);
        DrawEye(ecx, right, s_VR->m_RightEyeTexture, VR::Texture_RightEye, clearFlags, eyeDraw);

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

        // Use what the gun points at: while use is held the game is told you look from your eyes to the aim point.
        // Movement is turned so you keep walking the same way. (Same as the Portal 2 build.)
        if (s_VR->m_HeldCommands & (1u << VR::Held_Use))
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
        char line[200];
        sprintf_s(line, sizeof(line), "through at %lu: turn %.0f, up of the way in %.2f %.2f %.2f, head pitch %.0f", Millis(), turn,
            matrix[2], matrix[6], matrix[10], s_VR->m_HmdAngAbs.x);
        modLog("portal", line);
        const float lastEye[3] = { s_LastEye.x, s_LastEye.y, s_LastEye.z };
        s_Bounce.Begin(lastEye, turn, Millis());
        s_TripTime = Millis();
        s_VR->m_RotationOffset.y += turn;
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
        const Vector handStart = s_VR->GetRightControllerAbsPos();
        const Vector handDirection = s_VR->m_RightControllerForward;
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
    // Where CPortal_Player keeps "the held object is on the other side of a portal from you", read out of the
    // instruction in CGrabController::UpdateObject that tests it: cmp byte ptr [eax+offset], 0.
    uint32_t s_AcrossOffset = 0;
    constexpr uintptr_t kAcrossTest = 0x387;

    void FindAcrossFlag(uintptr_t updateObject)
    {
        const uint8_t *test = reinterpret_cast<const uint8_t *>(updateObject + kAcrossTest);
        if (test[0] == 0x80 && test[1] == 0xB8 && !test[6])
            std::memcpy(&s_AcrossOffset, test + 2, sizeof(s_AcrossOffset));
        else
            modLog("mod", "carrying across portals: flag not found");
    }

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

    CarryGuard s_CarryGuard;
    bool s_CarryFromHand = false;       // inside our own carry update, with the hand as the eye
    Vector s_CarryOffset;               // the hand the game is told of: from your eye, and which way it points
    QAngle s_CarryAngles;
    float s_CarryYaw = 0;               // which way your body faced when those were read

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
                char line[120];
                sprintf_s(line, sizeof(line), "held object: body went through first, hand turned %.0f", turn);
                modLog("portal", line);
            }
            waited = wait;

            static bool wasAcross = false;
            const bool across = s_AcrossOffset && static_cast<const uint8_t *>(player)[s_AcrossOffset];
            if (across != wasAcross)
            {
                wasAcross = across;
                modLog("portal", across ? "held object across a portal: carried through it from your hand"
                                        : "held object on your side");
            }
        }
        s_VR->m_OverrideEyeAngles = wasCarrying;
        s_CarryFromHand = wasCarrying;
        const bool result = p1hkCarry.fOriginal(ecx, player, error);
        s_CarryFromHand = false;
        s_VR->m_OverrideEyeAngles = before;
        if (wasCarrying && !result)
        {
            char line[120];
            sprintf_s(line, sizeof(line), "let go of the held object, %lu ms after the last trip", Millis() - s_TripTime);
            modLog("portal", line);
        }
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
        const bool firstLook = model != lastModel;
        if (!firstLook && now - lastTime < 2000)        // again now and then: a new level loads them afresh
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
            if (firstLook)
                modLog("mod", "gun material " + full + (missing ? " (missing)" : "") + (hide ? ", hidden" : ""));
        }
    }

    // Where the parts of the gun model sit from its origin, in the terms of ViewmodelPosCustomOffset (forward, right,
    // up). Logged twice, so the hand's place can be read off instead of tried out.
    void LogGunParts(const char *model, const void *info, const void *bones)
    {
        static int logged = 0;
        static DWORD first = 0;
        const DWORD now = Millis();
        if (!bones || logged >= 2 || (logged == 1 && now - first < 10000))
            return;
        first = now;
        ++logged;

        const Vector &origin = *static_cast<const Vector *>(info);      // ModelRenderInfo_t starts with these two
        const QAngle &angles = *reinterpret_cast<const QAngle *>(static_cast<const char *>(info) + sizeof(Vector));
        Vector forward, right, up;
        QAngle::AngleVectors(angles, &forward, &right, &up);

        const int count = *reinterpret_cast<const int *>(model + 0x9C);
        const char *parts = model + *reinterpret_cast<const int *>(model + 0xA0);
        for (int i = 0; i < count && i < 96; ++i)
        {
            const char *part = parts + i * 216;                         // mstudiobone_t
            const float *m = static_cast<const float *>(bones) + i * 12;
            const Vector from(m[3] - origin.x, m[7] - origin.y, m[11] - origin.z);
            char line[200];
            sprintf_s(line, sizeof(line), "gun part %d %.48s: %.1f %.1f %.1f", i,
                part + *reinterpret_cast<const int *>(part), DotProduct(from, forward), DotProduct(from, right),
                DotProduct(from, up));
            modLog("mod", line);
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
                modLog("mod", "gun skeleton learnt");
            }
            return;
        }

        const Vector away = origin - s_GunOrigin;
        if (DotProduct(away, away) > 100.0f * 100.0f)      // nothing placed it lately
            return;
        float wanted[12], should[12], move[12];
        Placement(s_GunOrigin, s_GunAngles, wanted);
        Combine(wanted, local, should);
        const float x = should[3] - bone[3], y = should[7] - bone[7], z = should[11] - bone[11];
        const float off = std::sqrt(x * x + y * y + z * z);
        Invert(bone, back);
        Combine(should, back, move);
        for (int i = 0; i < count; ++i)
        {
            float moved[12];
            Combine(move, all + i * 12, moved);
            std::memcpy(all + i * 12, moved, sizeof(moved));
        }

        static DWORD lastLine = 0;
        static int lines = 0;
        const DWORD now = Millis();
        if (off > 0.5f && lines < 40 && now - lastLine > 1000)
        {
            lastLine = now;
            ++lines;
            char line[120];
            sprintf_s(line, sizeof(line), "gun was drawn %.1f units from the hand, moved onto it", off);
            modLog("mod", line);
        }
    }

    void __fastcall p1DrawModel(void *ecx, void *edx, const void *state, const void *info, void *bones)
    {
        const char *model = state ? *static_cast<const char *const *>(state) : nullptr;    // DrawModelState_t
        if (model && s_VR->m_IsVREnabled && std::strstr(model + 0xC, "v_portalgun"))
        {
            HideGunArm(model);
            LogGunParts(model, info, bones);
            // Only without InvalidateBoneCache: this holds one bone still, which also cancels the recoil
            if (!p1InvalidateBones)
                KeepGunOnHand(model, info, bones);
            RememberMuzzle(model, info, bones);
        }
        p1hkDrawModel.fOriginal(ecx, state, info, bones);
    }

    template <class T, class F> bool Make(Hook<T> &hook, uintptr_t target, F detour)
    {
        return target && !hook.createHook(reinterpret_cast<LPVOID>(target), reinterpret_cast<LPVOID>(detour));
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

    char line[200];
    sprintf_s(line, sizeof(line), "Portal 1: creating hooks: RenderView %p, offsets %p, game %p, sizes %u %u",
        reinterpret_cast<void *>(at.RenderView.address), static_cast<const void *>(&at), static_cast<void *>(m_Game),
        static_cast<unsigned>(sizeof(Game)), static_cast<unsigned>(sizeof(VR)));
    modLog("mod", line);

    p1SetOrigin = reinterpret_cast<tSetOrigin>(at.SetLocalOrigin.address);
    p1SetAngles = reinterpret_cast<tSetAngles>(at.SetLocalAngles.address);
    // An extra: without it the gun is kept on the hand the older way (KeepGunOnHand)
    p1InvalidateBones = reinterpret_cast<tInvalidateBones>(SigScanner::FindUnique("client.dll",
        "A1 ? ? ? ? 48 C7 81 20 08 00 00 FF FF 7F FF 89 81 5C 05 00 00 C3"));
    modLog("mod", p1InvalidateBones ? "gun skeleton is rebuilt on the hand" : "bone cache function not found");
    if (at.UpdateObject.address)
        FindAcrossFlag(at.UpdateObject.address);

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
        modLog("mod", hooked ? "carrying across portals follows the hand" : "carrying across portals: ray test not found");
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
        modLog("mod", hooked ? "gun effect points left where the gun is" : "gun effect points: function not found");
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

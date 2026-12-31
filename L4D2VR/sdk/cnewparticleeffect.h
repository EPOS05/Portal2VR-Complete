#pragma once

#include <math.h>
#include "game.h"
#include "offsets.h"

class Game;

class CNewParticleEffect
{
public:
	inline void SetControlPoint(int nWhichPoint, const Vector& v) {
#ifndef P2VR_PORTAL1	// the laser is Portal 2 only
		typedef int(__thiscall* tSetControlPoint)(void* thisptr, int nWhichPoint, const Vector& v);
		static tSetControlPoint oSetControlPoint = (tSetControlPoint)(g_Game->m_Offsets->SetControlPoint.address);

		oSetControlPoint(this, nWhichPoint, v);
#endif
	};

	inline void StopEmission(bool bInfiniteOnly = false, bool bRemoveAllParticles = false, bool bWakeOnStop = false, bool bPlayEndCap = false) {
#ifndef P2VR_PORTAL1	// the laser is Portal 2 only
		typedef int(__thiscall* tStopEmission)(void* thisptr, bool bInfiniteOnly, bool bRemoveAllParticles, bool bWakeOnStop, bool bPlayEndCap);
		static tStopEmission oStopEmission = (tStopEmission)(g_Game->m_Offsets->StopEmission.address);

		oStopEmission(this, bInfiniteOnly, bRemoveAllParticles, bWakeOnStop, bPlayEndCap);
#endif
	};
};

class CPortal_Base2D
{
public:
	inline VMatrix MatrixThisToLinked() {
#ifdef P2VR_PORTAL1
		return *(VMatrix*)((uintptr_t)this + 0x864);	// C_Prop_Portal, client.dll
#else
		return *(VMatrix*)((uintptr_t)this + 0x4C4);
#endif
	};
};
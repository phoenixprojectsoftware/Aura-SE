/****
*
* Copyright (c) 2021-2026 The Phoenix Project Software. Some Rights Reserved.
*
* AURA
*
* Penguin 2.0
*
*
****/

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "monsters.h"
#include "schedule.h"
#include "soundent.h"
#include "decals.h"

#define PENGUIN_SPEED 28.31f
#define PENGUIN_YAW_SPEED 90.0f
#define PENGUIN_THINK_INTERVAL 0.1f

#define PENGUIN_IDLE_MIN 2.0f
#define PENGUIN_IDLE_MAX 6.0f

#define PENGUIN_WALK_MIN 4.0f
#define PENGUIN_WALK_MAX 12.0f

#define PENGUIN_STEP_HEIGHT 16.0f
#define PENGUIN_MAX_DROP 24.0f

static char* g_szPenguinSounds[] =
{
	"penguin/idle1.wav",
	"penguin/idle2.wav",
	"penguin/idle3.wav",
	"penguin/idle4.wav"
};

enum
{
	PENGUIN_IDLE = 0,
	PENGUIN_WANDER,
	PENGUIN_FIDGET
};

class CPenguin2 : public CBaseAnimating
{
public:
	void Spawn(void);
	void Precache(void);

	void EXPORT PenguinThink(void);

	void SetAnimation(const char* pszSequence);
	void StartIdle(void);
	void StartWandering(void);
	void StartFidget(void);

	BOOL TryMove(float flInterval);
	void UpdateYaw(float flInterval);

	void IdleSound(void);

	int Classify(void)
	{
		return CLASS_NONE;
	}

	int TakeDamage(entvars_t* pevInflictor, entvars_t* pevAttacker, float flDamage, int bitsDamageType)
	{
		return 0;
	}

	void Killed(entvars_t* pevAttacker, int iGib)
	{
		// No.
	}

	int Save(CSave& save);
	int Restore(CRestore& restore);

	static TYPEDESCRIPTION m_SaveData[];

private:
	int m_iState;

	float m_flNextStateTime;
	float m_flNextTurnTime;
	float m_flNextSoundTime;
};

LINK_ENTITY_TO_CLASS(monster_penguin2, CPenguin2);

TYPEDESCRIPTION CPenguin2::m_SaveData[] =
{
	DEFINE_FIELD(CPenguin2, m_iState, FIELD_INTEGER),
	DEFINE_FIELD(CPenguin2, m_flNextStateTime, FIELD_TIME),
	DEFINE_FIELD(CPenguin2, m_flNextTurnTime, FIELD_TIME),
	DEFINE_FIELD(CPenguin2, m_flNextSoundTime, FIELD_TIME)
};

IMPLEMENT_SAVERESTORE(CPenguin2, CBaseAnimating);

void CPenguin2::Precache(void)
{
	PRECACHE_MODEL("models/penguin.mdl");

	for (int i = 0; i < ARRAYSIZE(g_szPenguinSounds); i++)
	{
		PRECACHE_SOUND(g_szPenguinSounds[i]);
	}
}

void CPenguin2::Spawn(void)
{
	Precache();

	SET_MODEL(ENT(pev), "models/penguin.mdl");

	UTIL_SetSize(pev, Vector(-8, -8, 0), Vector(8, 8, 25));

	pev->solid = SOLID_NOT;
	pev->movetype = MOVETYPE_NONE;

	pev->takedamage = DAMAGE_NO;
	pev->deadflag = DEAD_NO;
	pev->health = 1;
	pev->max_health = 1;

	pev->effects = 0;
	pev->framerate = 1.0f;

	pev->yaw_speed = PENGUIN_YAW_SPEED;
	pev->ideal_yaw = pev->angles.y;

	// do not behave like a combat monster
	ClearBits(pev->flags, FL_MONSTER);
	SetBits(pev->flags, FL_NOTARGET);

	// place the penguin on't ground
	TraceResult tr;

	UTIL_TraceLine(pev->origin + Vector(0, 0, 16), pev->origin - Vector(0, 0, 256), ignore_monsters, ENT(pev), &tr);

	if (!tr.fStartSolid && !tr.fAllSolid && tr.flFraction < 1.0f)
	{
		UTIL_SetOrigin(pev, tr.vecEndPos + Vector(0, 0, 1));
	}

	StartIdle();

	SetThink(&CPenguin2::PenguinThink);

	pev->nextthink = gpGlobals->time + PENGUIN_THINK_INTERVAL;
	m_flNextSoundTime = gpGlobals->time + RANDOM_FLOAT(10, 30);
}

void CPenguin2::SetAnimation(const char* pszSequence)
{
	int iSequence = LookupSequence(pszSequence);

	if (iSequence < 0)
	{
		ALERT(at_console, "Penguin: missing sequence '%s' \n", pszSequence);
		return;
	}

	pev->sequence = iSequence;
	pev->frame = 0;
	pev->framerate = 1.0f;

	ResetSequenceInfo();
}

void CPenguin2::StartIdle(void)
{
	m_iState = PENGUIN_IDLE;

	SetAnimation("idle");

	m_flNextStateTime = gpGlobals->time + RANDOM_FLOAT(PENGUIN_IDLE_MIN, PENGUIN_IDLE_MAX);
}

void CPenguin2::StartWandering(void)
{
	m_iState = PENGUIN_WANDER;

	pev->ideal_yaw = RANDOM_FLOAT(0, 360);

	SetAnimation("run");

	m_flNextStateTime = gpGlobals->time + RANDOM_FLOAT(PENGUIN_IDLE_MIN, PENGUIN_IDLE_MAX);

	m_flNextTurnTime = gpGlobals->time + RANDOM_FLOAT(2, 5);
}

void CPenguin2::StartFidget(void)
{
	m_iState = PENGUIN_FIDGET;

	SetAnimation("fidget");
}

void CPenguin2::UpdateYaw(float flInterval)
{
	float flCurrentYaw = UTIL_AngleMod(pev->angles.y);

	float flDelta = UTIL_AngleMod(pev->ideal_yaw) - flCurrentYaw;

	if (flDelta > 180.0f)
		flDelta -= 360.0f;

	if (flDelta < -180.0f)
		flDelta += 360.0f;

	float flMaxTurn = PENGUIN_YAW_SPEED * flInterval;

	if (flDelta > flMaxTurn)
		flDelta = flMaxTurn;

	if (flDelta < -flMaxTurn)
		flDelta = -flMaxTurn;

	pev->angles.y = UTIL_AngleMod(flCurrentYaw + flDelta);
}

void CPenguin2::IdleSound(void)
{
	int iSound = RANDOM_LONG(0, ARRAYSIZE(g_szPenguinSounds) - 1);

	EMIT_SOUND_DYN(ENT(pev), CHAN_VOICE, g_szPenguinSounds[iSound], RANDOM_FLOAT(0.3f, 0.5f), ATTN_IDLE, 0, RANDOM_LONG(95, 105));

	m_flNextSoundTime = gpGlobals->time + RANDOM_FLOAT(15, 45);
}

BOOL CPenguin2::TryMove(float flInterval)
{
	UTIL_MakeVectors(Vector(0, pev->angles.y, 0));

	Vector vecForward = gpGlobals->v_forward;
	Vector vecRight = gpGlobals->v_right;

	float flMoveDist = PENGUIN_SPEED * flInterval;

	Vector vecDest = pev->origin + vecForward * flMoveDist;

	TraceResult tr;

	// check for walls at two different heights.
	// including the sides of the penguin.
	for (int iSide = -1; iSide <= 1; iSide++)
	{
		Vector vecOffset = vecRight * (iSide * 8.0f);

		for (int iHeight = 0; iHeight < 2; iHeight++)
		{
			float flHeight = iHeight ? 22.0f : 5.0f;

			Vector vecHeight(0, 0, flHeight);

			Vector vecStart = pev->origin + vecOffset + vecHeight;

			Vector vecEnd = vecDest + vecOffset + vecHeight + vecForward * 12.0f;

			UTIL_TraceLine(vecStart, vecEnd, ignore_monsters, ENT(pev), &tr);

			if (tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1.0f)
			{
				return FALSE;
			}
		}
	}

	// find the floor at the intended destination.
	// do not allow walking off large drops

	UTIL_TraceLine(vecDest + Vector(0, 0, PENGUIN_STEP_HEIGHT), vecDest - Vector(0, 0, PENGUIN_MAX_DROP), ignore_monsters, ENT(pev), & tr);

	if (tr.fStartSolid || tr.fAllSolid || tr.flFraction == 1.0f)
	{
		return FALSE;
	}

	// avoid steep surfaces
	if (tr.vecPlaneNormal.z < 0.7f)
		return FALSE;

	vecDest.z = tr.vecEndPos.z + 1.0f;

	UTIL_SetOrigin(pev, vecDest);

	return TRUE;
}

void CPenguin2::PenguinThink(void)
{
	float flInterval = StudioFrameAdvance();

	if (flInterval > 0.2f)
	{
		flInterval = 0.2f;
	}

	if (gpGlobals->time >= m_flNextSoundTime)
		IdleSound();

	switch (m_iState)
	{
	case PENGUIN_IDLE:
	{
		if (gpGlobals->time >= m_flNextStateTime)
		{
			if (RANDOM_LONG(0, 3) == 0)
				StartFidget();
			else
				StartWandering();
		}

		break;
	}
	case PENGUIN_FIDGET:
	{
		if (m_fSequenceFinished)
			StartIdle();

		break;
	}
	case PENGUIN_WANDER:
	{
		if (gpGlobals->time >= m_flNextStateTime)
		{
			pev->ideal_yaw = UTIL_AngleMod(pev->ideal_yaw + RANDOM_FLOAT(-60, 60));

			m_flNextTurnTime = gpGlobals->time + RANDOM_FLOAT(2, 5);
		}

		UpdateYaw(flInterval);

		if (!TryMove(flInterval))
		{
			float flTurn = RANDOM_FLOAT(90, 180);

			if (RANDOM_LONG(0, 1))
				flTurn = -flTurn;

			pev->ideal_yaw = UTIL_AngleMod(pev->angles.y + flTurn);

			m_flNextTurnTime = gpGlobals->time + RANDOM_FLOAT(2, 4);
		}

		break;
	}

	default:
		StartIdle();
		break;
	}

	pev->nextthink = gpGlobals->time + PENGUIN_THINK_INTERVAL;
}

/****
*
* Copyright (c) 2021-2026 The Phoenix Project Software. Some Rights Reserved.
*
* This program uses code originally revised from JK-BOTTI 1.70 by JUSSI KIVILINNA.
* (c) 2017-2026 Bots United. Used by The Phoenix Project Software under licence.
*
* AURA
*
* Bot Auto Waypoint
*
*
****/

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "agglobal.h"
#include "agbot_waypoint.h"
#include "agbot_autowaypoint.h"

#include <cstring>
#include <vector>

#ifdef _DEBUG
bool isDbgOn = true;
#else
bool isDbgOn = false;
#endif

namespace AgBotAutoWaypoint
{
	struct ObserverState
	{
		bool sampled = false;
		int serial = 0;
		int userId = 0;
		int waypoint = -1;

		Vector lastPosition;
	};

	static cvar_t sv_bot_autowaypoint = { "sv_bot_autowaypoint", "1" };
	static cvar_t sv_bot_autowaypoint_debug = { "sv_bot_autowaypoint_debug", isDbgOn ? "1" : "0"};

	static std::vector<ObserverState> g_Observers;

	static bool g_bLevelActive = false;
	static bool g_bWasEnabled = false;
	static bool g_bSeedComplete = false;
	static bool g_bSeedTurn = true;

	static unsigned int g_iGeneration = 0;

	static int g_iSeedCursor = 0;
	static int g_iNextPlayer = 1;
	static int g_iSeedNodes = 0;
	static int g_iSeedLinks = 0;

	static float g_flNextUpdate = 0.0f;
	static float g_flLastTime = 0.0f;

	void RegisterCommands()
	{
		CVAR_REGISTER(&sv_bot_autowaypoint);
		CVAR_REGISTER(&sv_bot_autowaypoint_debug);
	}

	void LevelInit()
	{
		g_bLevelActive = true;
		g_bWasEnabled = false;

		g_Observers.clear();
	}

	void LevelShutdown()
	{
		g_bLevelActive = false;
		g_bWasEnabled = false;

		g_Observers.clear();
	}

	static void ResetLearning(float now)
	{
		g_Observers.assign(gpGlobals->maxClients + 1, ObserverState());

		g_iGeneration = AgBotWaypoint::Generation();
		g_iSeedCursor = gpGlobals->maxClients + 1;
		g_iNextPlayer = 1;
		g_iSeedNodes = 0;
		g_iSeedLinks = 0;

		g_bSeedComplete = false;
		g_bSeedTurn = true;

		g_flNextUpdate = now + 0.5f;
		g_flLastTime = now;
	}

	static bool IsStableGround(edict_t* pGround)
	{
		if (!pGround || pGround->free)
			return false;

		if (ENTINDEX(pGround) == 0)
			return true;

		if (!pGround->v.classname)
			return false;

		return pGround->v.solid == SOLID_BSP && std::strcmp(STRING(pGround->v.classname), "func_wall") == 0;
	}

	static bool IsDryPosition(const Vector& position)
	{
		const int contents = POINT_CONTENTS(position - Vector(0, 0, 30));

		return contents != CONTENTS_WATER && contents != CONTENTS_SLIME && contents != CONTENTS_LAVA;
	}

	static bool IsSeedEntity(edict_t* pEntity)
	{
		if (!pEntity || pEntity->free || !pEntity->v.classname)
			return false;

		const char* classname = STRING(pEntity->v.classname);

		if (std::strcmp(classname, "info_player_deathmatch") == 0 ||
			std::strcmp(classname, "info_player_start") == 0 ||
			std::strncmp(classname, "info_player_team", 16) == 0 ||
			std::strncmp(classname, "info_player_ctf_", 16) == 0)
		{
			return true;
		}

		if (pEntity->v.owner || pEntity->v.aiment || pEntity->v.movetype == MOVETYPE_FOLLOW)
			return false;

		return std::strncmp(classname, "weapon_", 7) == 0 ||
			std::strncmp(classname, "ammo_", 5) == 0 ||
			std::strncmp(classname, "item_health", 11) == 0 ||
			std::strcmp(classname, "item_battery") == 0 ||
			std::strcmp(classname, "item_longjump") == 0;
	}

	static bool ProjectSeed(edict_t* pEntity, Vector& position)
	{
		const Vector origin = pEntity->v.origin;

		TraceResult tr = {};

		UTIL_TraceHull(origin + Vector(0, 0, 24), origin - Vector(0, 0, 64), ignore_monsters, head_hull, pEntity, &tr);

		if (tr.fStartSolid || tr.fAllSolid || tr.flFraction >= 1.0f || tr.vecPlaneNormal.z < 0.7f || !IsStableGround(tr.pHit))
			return false;

		position = tr.vecEndPos + Vector(0, 0, 19);

		return IsDryPosition(position);
	}

	static void SeedMapStep()
	{
		if (g_bSeedComplete)
			return;

		int scanned = 0;
		int seeds = 0;

		while (g_iSeedCursor < gpGlobals->maxEntities && scanned < 64 && seeds < 2)
		{
			edict_t* pEntity = INDEXENT(g_iSeedCursor++);

			++scanned;

			if (!IsSeedEntity(pEntity))
				continue;

			++seeds;

			Vector position;

			if (!ProjectSeed(pEntity, position))
				continue;

			bool created = false;

			const int index = AgBotWaypoint::FindOrCreate(position, 48.0f, created);

			if (index < 0 || !created)
				continue;

			++g_iSeedNodes;

			g_iSeedLinks += AgBotWaypoint::ConnectNearby(index);

			if (sv_bot_autowaypoint_debug.value > 0.0f)
				ALERT(at_console, "AgBotAutoWaypoint: seeded %d from %s\n", index, STRING(pEntity->v.classname));
		}

		if (g_iSeedCursor >= gpGlobals->maxEntities)
		{
			g_bSeedComplete = true;

			ALERT(at_console, "AgBotAutoWaypoint: seed scan complete, %d new nodes, %d links (%d total)\n", g_iSeedNodes, g_iSeedLinks, AgBotWaypoint::Count());
		}
	}

	static bool CanObserve(CBasePlayer* pPlayer)
	{
		if (!pPlayer || !pPlayer->m_bIsConnected || pPlayer->IsProxy() || pPlayer->IsSpectator() || !pPlayer->IsAlive() || !pPlayer->IsIngame())
			return false;

		if (pPlayer->pev->flags & (FL_FAKECLIENT | FL_DUCKING | FL_FROZEN))
			return false;

		return (pPlayer->pev->flags & FL_ONGROUND) != 0 && pPlayer->pev->movetype == MOVETYPE_WALK && pPlayer->pev->waterlevel == 0 && IsStableGround(pPlayer->pev->groundentity);
	}

	static void ObservePlayer(CBasePlayer* pPlayer, int slot)
	{
		ObserverState& state = g_Observers[slot];

		const int serial = pPlayer->edict()->serialnumber;
		const int userId = GETPLAYERUSERID(pPlayer->edict());

		if (state.serial != serial || state.userId != userId)
		{
			state = ObserverState();

			state.serial = serial;
			state.userId = userId;
		}

		const Vector position = pPlayer->pev->origin;

		if (!IsDryPosition(position))
			return;

		if (state.sampled)
		{
			const float distance = (position - state.lastPosition).Length();

			if (distance < 32.0f)
				return;

			if (distance < 96.0f && state.waypoint >= 0 && AgBotWaypoint::CanReachWaypoint(position, state.waypoint))
				return;
		}

		state.sampled = true;
		state.lastPosition = position;

		bool created = false;

		const int index = AgBotWaypoint::FindOrCreate(position, 64.0f, created);

		if (index < 0)
		{
			state.waypoint = -1;
			return;
		}

		int links = 0;

		if (index != state.waypoint || created)
		{
			if (state.waypoint >= 0)
			{
				if (AgBotWaypoint::TryAddLink(state.waypoint, index))
					++links;

				if (AgBotWaypoint::TryAddLink(index, state.waypoint))
					++links;
			}

			links += AgBotWaypoint::ConnectNearby(index);
		}

		state.waypoint = index;

		if (sv_bot_autowaypoint_debug.value > 0.0f && (created || links > 0))
			ALERT(at_console, "AgBotAutoWaypoint: %s %s node %d, added %d link(s)\n", pPlayer->GetName(), created ? "learned" : "reused", index, links);
	}

	static void ObservePlayers()
	{
		int observed = 0;
		int scanned = 0;

		while (scanned < gpGlobals->maxClients && observed < 2)
		{
			const int slot = g_iNextPlayer;

			++g_iNextPlayer;

			if (g_iNextPlayer > gpGlobals->maxClients)
				g_iNextPlayer = 1;

			++scanned;

			CBasePlayer* pPlayer = AgPlayerByIndex(slot);

			if (!CanObserve(pPlayer))
			{
				g_Observers[slot] = ObserverState();
				continue;
			}

			ObservePlayer(pPlayer, slot);

			++observed;
		}
	}

	void Frame()
	{
		if (!g_bLevelActive)
			return;

		if (sv_bot_autowaypoint.value <= 0.0f)
		{
			g_bWasEnabled = false;
			return;
		}

		const float now = gpGlobals->time;

		if (!g_bWasEnabled || g_iGeneration != AgBotWaypoint::Generation() || now < g_flLastTime)
		{
			ResetLearning(now);

			g_bWasEnabled = true;
		}

		g_flLastTime = now;

		if (now < g_flNextUpdate)
			return;

		g_flNextUpdate = now + 0.1f;

		if (!g_bSeedComplete && g_bSeedTurn)
		{
			SeedMapStep();

			g_bSeedTurn = false;
		}
		else
		{
			ObservePlayers();

			g_bSeedTurn = true;
		}
	}
}

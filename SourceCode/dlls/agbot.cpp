/****
*
* Copyright (c) 2021-2026 The Phoenix Project Software. Some Rights Reserved.
*
* AURA
*
* Bots
*
*
****/

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "gamerules.h"
#include "client.h"
#include "agglobal.h"
#include "player_name_filter.h"
#include "in_buttons.h"
#include "agbot.h"

#include "bots/agbot_autowaypoint.h"
#include "bots/agbot_movement.h"
#include "bots/agbot_waypoint.h"

#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <climits>

#ifdef _DEBUG
bool botDbgOn = true;
#else
bool botDbgOn = false;
#endif

namespace AgBot
{
	static bool g_bLevelActive = false;
	static double g_flLastUpdate = 0.0;
	static double g_flRemainder = 0.0;

	static cvar_t sv_bot_testmove = { "sv_bot_testmove", "0" };
	static cvar_t sv_bot_ai = { "sv_bot_ai", "1" };
	static cvar_t sv_bot_debug = { "sv_bot_debug", botDbgOn ? "1" : "0" };

	static CBasePlayer* GetBot(int index)
	{
		CBasePlayer* pPlayer = AgPlayerByIndex(index);

		if (!pPlayer || !pPlayer->m_bIsConnected || pPlayer->IsProxy())
			return nullptr;

		if (!(pPlayer->pev->flags & FL_FAKECLIENT))
			return nullptr;

		return pPlayer;
	}

	static void QueueKick(edict_t* pEntity)
	{
		int userId = GETPLAYERUSERID(pEntity);

		if (userId <= 0)
		{
			ALERT(at_console, "AgBot: unable to remove bot, invalid userid\n");
			return;
		}

		SERVER_COMMAND(UTIL_VarArgs("kick #%d\n", userId));
	}

	static void AddBotCommand()
	{
		if (CMD_ARGC() != 2)
		{
			ALERT(at_console, "Usage: sv_addbot <bot_name>\n");
			return;
		}

		if (!g_bLevelActive || !g_pGameRules || g_fGameOver || !g_pGameRules->IsMultiplayer())
		{
			ALERT(at_console, "AgBot: no active mp game\n");
			return;
		}

		const char* name = CMD_ARGV(1);

		if (!name || !name[0] || std::strlen(name) > 31 || !NameFilter::IsReady() || NameFilter::IsBlocked(name))
		{
			ALERT(at_console, "AgBot: invalid or prohibited bot name\n");
			return;
		}

		edict_t* pEntity = g_engfuncs.pfnCreateFakeClient(name);

		if (!pEntity)
		{
			ALERT(at_console, "AgBot: unable to create fake client (server full?)\n");
			return;
		}

		pEntity->v.flags |= FL_FAKECLIENT;

		char reject[128] = {};

		if (!ClientConnect(pEntity, STRING(pEntity->v.netname), "127.0.0.1", reject))
		{
			ALERT(at_console, "AgBot: connection rejected: %s\n", reject);
			QueueKick(pEntity);
			return;
		}

		ClientPutInServer(pEntity);

		// set player model to a ROBOT !
		g_engfuncs.pfnSetClientKeyValue(ENTINDEX(pEntity), g_engfuncs.pfnGetInfoKeyBuffer(pEntity), "model", "robo");

		ALERT(at_console, "AgBot: created %s (slot %d, userid %d)\n", STRING(pEntity->v.netname), ENTINDEX(pEntity), GETPLAYERUSERID(pEntity));
	}

	static void ListBotsCommand()
	{
		if (!g_bLevelActive)
			return;

		int count = 0;

		for (int i = 1; i <= gpGlobals->maxClients; ++i)
		{
			CBasePlayer* pBot = GetBot(i);

			if (!pBot)
				continue;

			const char* state = pBot->IsSpectator() ? "spectator" : (pBot->IsAlive() ? "alive" : "dead");

			ALERT(at_console, "AgBot: #%d %s (slot %d, %s)\n", GETPLAYERUSERID(pBot->edict()), pBot->GetName(), i, state);

			++count;
		}

		ALERT(at_console, "AgBot: %d bot(s)\n", count);
	}

	static void RemoveBotCommand()
	{
		if (CMD_ARGC() != 2)
		{
			ALERT(at_console, "Usage: sv_removebot <userid>\n");
			return;
		}

		if (!g_bLevelActive)
			return;

		const char* arg = CMD_ARGV(1);
		char* end = nullptr;
		errno = 0;

		long id = std::strtol(arg, &end, 10);

		if (errno == ERANGE || end == arg || *end || id <= 0 || id > INT_MAX)
		{
			ALERT(at_console, "AgBot: invalid userid\n");
			return;
		}

		for (int i = 1; i <= gpGlobals->maxClients; ++i)
		{
			CBasePlayer* pBot = GetBot(i);

			if (!pBot || GETPLAYERUSERID(pBot->edict()) != id)
				continue;

			ALERT(at_console, "AgBot: removing #%d %s\n", static_cast<int>(id), pBot->GetName());

			QueueKick(pBot->edict());
			return;
		}

		ALERT(at_console, "AgBot: bot not found\n");
	}

	void RegisterCommands()
	{
		ADD_SERVER_COMMAND("sv_addbot", AddBotCommand);
		ADD_SERVER_COMMAND("sv_botlist", ListBotsCommand);
		ADD_SERVER_COMMAND("sv_removebot", RemoveBotCommand);

		CVAR_REGISTER(&sv_bot_testmove);
		CVAR_REGISTER(&sv_bot_ai);
		CVAR_REGISTER(&sv_bot_debug);

		AgBotAutoWaypoint::RegisterCommands();
		AgBotWaypoint::RegisterCommands();
		AgBotMovement::RegisterCommands();
	}

	void OnPlayerSpawn(int index)
	{
		AgBotMovement::ResetSlot(index);
	}

	void LevelInit()
	{
		AgBotAutoWaypoint::LevelInit();
		AgBotMovement::LevelInit(gpGlobals->maxClients);
		AgBotWaypoint::LevelInit();

		g_bLevelActive = true;
		g_flLastUpdate = gpGlobals->time;
		g_flRemainder = 0.0;
	}

	void LevelShutdown()
	{
		AgBotAutoWaypoint::LevelShutdown();
		AgBotMovement::LevelShutdown();
		AgBotWaypoint::LevelShutdown();

		g_bLevelActive = false;
		g_flLastUpdate = 0.0;
		g_flRemainder = 0.0;
	}

	void Frame()
	{
		if (!g_bLevelActive || !g_pGameRules || g_fGameOver)
			return;

		AgBotAutoWaypoint::Frame();

		const double now = gpGlobals->time;
		const double delta = now - g_flLastUpdate;

		g_flLastUpdate = now;

		if (delta < 0.0)
		{
			AgBotMovement::LevelInit(gpGlobals->maxClients);

			g_flRemainder = 0.0;
			return;
		}

		double elapsed = delta * 1000.0 + g_flRemainder;

		if (elapsed > 250.0)
			elapsed = 250.0;

		const int milliseconds = static_cast<int>(elapsed);

		g_flRemainder = elapsed - milliseconds;

		if (milliseconds == 0)
			return;

		const legacy_byte msec = static_cast<legacy_byte>(milliseconds);

		for (int i = 1; i <= gpGlobals->maxClients && !g_fGameOver; ++i)
		{
			CBasePlayer* pBot = GetBot(i);

			if (!pBot)
			{
				AgBotMovement::ResetSlot(i);
				continue;
			}

			Vector angles = pBot->pev->v_angle;
			float forwardmove = 0.0f;
			unsigned short buttons = 0;

			if (pBot->IsSpectator() || !pBot->IsIngame())
			{
				AgBotMovement::ResetSlot(i);
			}
			else if (!pBot->IsAlive())
			{
				AgBotMovement::ResetSlot(i);

				if (pBot->pev->deadflag == DEAD_RESPAWNABLE && g_pGameRules->FPlayerCanRespawn(pBot))
					buttons = IN_ATTACK;
			}
			else if (sv_bot_testmove.value > 0.0f)
			{
				AgBotMovement::ResetSlot(i);

				forwardmove = 180.0f;
				buttons = IN_FORWARD;
			}
			else if (sv_bot_ai.value > 0.0f)
			{
				AgBotMovement::BuildCommand(pBot, milliseconds, sv_bot_debug.value > 0.0f, angles, forwardmove, buttons);
			}
			else
			{
				AgBotMovement::ResetSlot(i);
			}

			g_engfuncs.pfnRunPlayerMove(pBot->edict(), angles, forwardmove, 0.0f, 0.0f, buttons, 0, msec);
		}
	}
}

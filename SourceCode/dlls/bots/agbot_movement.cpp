/****
*
* Copyright (c) 2021-2026 The Phoenix Project Software. Some Rights Reserved.
*
* AURA
*
* Bot Movement
*
*
****/

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "in_buttons.h"
#include "agbot_movement.h"
#include "agbot_waypoint.h"

#include <cmath>
#include <vector>

namespace AgBotMovement
{
	struct MovementState
	{
		bool initialized = false;
		int serial = 0;
		int userId = 0;

		float currentYaw = 0.0f;
		float goalYaw = 0.0f;
		float nextThink = 0.0f;
		float nextWander = 0.0f;
		float nextJump = 0.0f;
		float nextStuckCheck = 0.0f;

		float nextDebug = 0.0f;

		Vector lastOrigin;

		bool move = false;
		bool jump = false;
		bool wasMoving = false;

		std::vector<int> route;
		int routeCursor = 0;
		unsigned int routeGeneration = 0;

		float nextRoute = 0.0f;
		float routeDeadline = 0.0f;
		float blockedSince = -1.0f;
		float moveSpeed = 180.0f;
	};

	static std::vector<MovementState> g_States;
	static cvar_t sv_bot_nav = { "sv_bot_nav", "1" };
	static float g_flNextRoutePlan = 0.0f;

	void LevelInit(int maxClients)
	{
		g_States.assign(maxClients + 1, MovementState());
	}

	void LevelShutdown()
	{
		g_States.clear();
	}

	void ResetSlot(int index)
	{
		if (index > 0 && index < static_cast<int>(g_States.size()) && g_States[index].initialized)
			g_States[index] = MovementState();
	}

	static Vector DirectionFromYaw(float yaw)
	{
		const float radians = yaw * 0.01745329252f;

		return Vector(std::cos(radians), std::sin(radians), 0.0f);
	}

	static bool TraceClear(const TraceResult& tr)
	{
		return !tr.fStartSolid && !tr.fAllSolid && tr.flFraction >= 1.0f;
	}

	static bool HasFloor(CBasePlayer* pBot, const Vector& position, float rise, int hull)
	{
		TraceResult tr;

		const Vector start = position + Vector(0.0f, 0.0f, rise);
		const Vector end = position - Vector(0.0f, 0.0f, 48.0f);

		UTIL_TraceHull(start, end, ignore_monsters, hull, pBot->edict(), &tr);

		return !tr.fStartSolid && !tr.fAllSolid && tr.flFraction < 1.0f && tr.vecPlaneNormal.z >= 0.7f;
	}

	static bool CanTraverse(CBasePlayer* pBot, float yaw, float rise, float distance = 64.0f)
	{
		const int hull = (pBot->pev->flags & FL_DUCKING) ? head_hull : human_hull;

		const Vector direction = DirectionFromYaw(yaw);
		const Vector origin = pBot->pev->origin;
		const Vector start = origin + Vector(0.0f, 0.0f, 1.0f);
		const Vector raised = origin + Vector(0.0f, 0.0f, rise);

		TraceResult tr;

		if (rise > 1.0f)
		{
			UTIL_TraceHull(start, raised, dont_ignore_monsters, hull, pBot->edict(), &tr);

			if (!TraceClear(tr))
				return false;
		}

		UTIL_TraceHull(raised, raised + direction * distance, dont_ignore_monsters, hull, pBot->edict(), &tr);

		if (!TraceClear(tr))
			return false;

		return HasFloor(pBot, origin + direction * (distance * 0.5f), rise, hull) && HasFloor(pBot, origin + direction * distance, rise, hull);
	}

	static bool CanWalk(CBasePlayer* pBot, float yaw, float distance = 64.0f)
	{
		return CanTraverse(pBot, yaw, 1.0f, distance) || CanTraverse(pBot, yaw, 19.0f, distance);
	}

	static void ChooseDirection(CBasePlayer* pBot, MovementState& state, float yaw, bool debug, const char* reason)
	{
		const float sign = RANDOM_LONG(0, 1) ? 1.0f : -1.0f;
		const float offsets[] = { 60.0f, -60.0f, 120.0f, -120.0f, 180.0f };

		state.move = false;
		state.jump = false;

		for (float offset : offsets)
		{
			const float candidate = UTIL_AngleMod(yaw + offset * sign);

			if (!CanWalk(pBot, candidate))
				continue;

			state.goalYaw = candidate;

			if (debug)
				ALERT(at_console, "AgBot: %s turning (%.0f -> %.0f, %s)\n", pBot->GetName(), yaw, candidate, reason);

			return;
		}

		// No clear route found. Turn and try again.
		state.goalYaw = UTIL_AngleMod(yaw + 90.0f * sign);

		if (debug)
			ALERT(at_console, "AgBot: %s no clear route (%s)\n", pBot->GetName(), reason);
	}

	static void ClearRoute(CBasePlayer* pBot, MovementState& state, float now, bool debug, const char* reason)
	{
		if (!state.route.empty() && debug)
			ALERT(at_console, "AgBotNav: %s route ended (%s)\n", pBot->GetName(), reason);

		state.route.clear();

		state.routeCursor = 0;
		state.routeDeadline = 0.0f;
		state.blockedSince = -1.0f;
		state.nextRoute = now + RANDOM_FLOAT(0.75f, 1.5f);

		state.move = false;
		state.jump = false;
		state.moveSpeed = 180.0f;
	}

	static bool TryStartRoute(CBasePlayer* pBot, MovementState& state, float now, bool debug)
	{
		if (now < state.nextRoute || now < g_flNextRoutePlan || AgBotWaypoint::Count() < 2 || (pBot->pev->flags & FL_DUCKING))
			return false;

		g_flNextRoutePlan = now + 0.05f;
		state.nextRoute = now + RANDOM_FLOAT(1.5f, 3.0f);

		const int start = AgBotWaypoint::FindRouteStart(pBot->pev->origin);
		const int goal = AgBotWaypoint::FindRandomGoal(start);

		if (start < 0 || goal < 0 || !AgBotWaypoint::FindRoute(start, goal, state.route))
			return false;

		state.routeCursor = 0;
		state.routeGeneration = AgBotWaypoint::Generation();
		state.routeDeadline = now + 6.0f;
		state.blockedSince = -1.0f;

		state.move = false;
		state.jump = false;

		if (debug)
			ALERT(at_console, "AgBotNav: %s route %d -> %d (%d nodes)\n", pBot->GetName(), start, goal, static_cast<int>(state.route.size()));

		return true;
	}

	static bool FollowRoute(CBasePlayer* pBot, MovementState& state, float now, bool stuck, bool debug)
	{
		if (state.route.empty())
			return false;

		if (stuck)
		{
			ClearRoute(pBot, state, now, debug, "stuck");
			return false;
		}

		while (state.routeCursor < static_cast<int>(state.route.size()))
		{
			const int index = state.route[state.routeCursor];

			Vector position;

			if (!AgBotWaypoint::GetPosition(index, position))
			{
				ClearRoute(pBot, state, now, debug, "invalid waypoint");
				return false;
			}

			const Vector delta = position - pBot->pev->origin;
			const float distance = delta.Length2D();

			if (distance <= 18.0f && std::fabs(delta.z) <= 18.0f)
			{
				if (debug)
					ALERT(at_console, "AgBotNav: %s reached waypoint %d\n", pBot->GetName(), index);

				++state.routeCursor;

				state.routeDeadline = now + 6.0f;
				state.blockedSince = -1.0f;

				continue;
			}

			if (now >= state.routeDeadline)
			{
				ClearRoute(pBot, state, now, debug, "waypoint timeout");
				return false;
			}

			state.goalYaw = UTIL_AngleMod(UTIL_VecToYaw(delta));

			state.move = false;
			state.jump = false;

			if (std::fabs(UTIL_AngleDiff(state.goalYaw, state.currentYaw)) > 8.0f)
				return true;

			const float lookAhead = distance < 64.0f ? distance : 64.0f;

			if (!CanWalk(pBot, state.goalYaw, lookAhead))
			{
				if (state.blockedSince < 0.0f)
				{
					state.blockedSince = now;
				}
				else if (now - state.blockedSince >= 1.25f)
				{
					ClearRoute(pBot, state, now, debug, "route blocked");
					return false;
				}

				return true;
			}

			state.blockedSince = -1.0f;
			state.move = true;

			state.moveSpeed = distance * 3.5f;

			if (state.moveSpeed > 180.0f)
				state.moveSpeed = 180.0f;
			else if (state.moveSpeed < 70.0f)
				state.moveSpeed = 70.0f;

			return true;
		}

		ClearRoute(pBot, state, now, debug, "destination reached");

		return false;
	}

	void BuildCommand(CBasePlayer* pBot, int milliseconds, bool debug, Vector& angles, float& forwardmove, unsigned short& buttons)
	{
		const int index = ENTINDEX(pBot->edict());

		if (index <= 0 || index >= static_cast<int>(g_States.size()))
			return;

		if ((pBot->pev->flags & FL_FROZEN) || pBot->pev->movetype != MOVETYPE_WALK || pBot->pev->waterlevel >= 2)
		{
			ResetSlot(index);
			return;
		}

		MovementState& state = g_States[index];

		const float now = gpGlobals->time;
		const int serial = pBot->edict()->serialnumber;
		const int userId = GETPLAYERUSERID(pBot->edict());

		// Initialise new bots and handle reused player slots.
		if (!state.initialized || state.serial != serial || state.userId != userId)
		{
			state = MovementState();

			state.initialized = true;
			state.serial = serial;
			state.userId = userId;
			state.currentYaw = UTIL_AngleMod(angles.y);
			state.goalYaw = state.currentYaw;

			state.nextThink = now + (index % 10) * 0.01f;
			state.nextWander = now + RANDOM_FLOAT(3.0f, 7.0f);
			state.nextStuckCheck = now + 0.5f;
			state.lastOrigin = pBot->pev->origin;
			state.nextRoute = now + RANDOM_FLOAT(0.1f, 0.6f);
			state.routeGeneration = AgBotWaypoint::Generation();

			if (debug)
				ALERT(at_console, "AgBot: %s movement initialised (slot %d)\n", pBot->GetName(), index);
		}

		const bool navigation = sv_bot_nav.value > 0.0f;
		const unsigned int generation = AgBotWaypoint::Generation();

		if (generation != state.routeGeneration)
		{
			ClearRoute(pBot, state, now, debug, "graph changed");

			state.routeGeneration = generation;
		}
		else if (!navigation && !state.route.empty())
		{
			ClearRoute(pBot, state, now, debug, "navigation disabled");
		}

		const float yaw = state.currentYaw;
		const bool onGround = (pBot->pev->flags & FL_ONGROUND) != 0;

		// do not count intentional stops or airborne movement as being stuck
		if (!state.wasMoving || !onGround)
		{
			state.lastOrigin = pBot->pev->origin;
			state.nextStuckCheck = now + 0.5f;
		}

		if (onGround && now >= state.nextThink)
		{
			state.nextThink = now + 0.1f;
			state.jump = false;

			bool stuck = false;

			if (state.wasMoving && now >= state.nextStuckCheck)
			{
				stuck = (pBot->pev->origin - state.lastOrigin).Length2D() < 12.0f;

				state.lastOrigin = pBot->pev->origin;
				state.nextStuckCheck = now + 0.5f;
			}

			if (navigation && state.route.empty() && !stuck)
			{
				TryStartRoute(pBot, state, now, debug);
			}

			const bool following = FollowRoute(pBot, state, now, stuck, debug);

			if (!following && std::fabs(UTIL_AngleDiff(state.goalYaw, yaw)) <= 8.0f)
			{
				state.moveSpeed = 180.0f;

				if (stuck || now >= state.nextWander)
				{
					ChooseDirection(pBot, state, yaw, debug, stuck ? "stuck" : "wander");

					state.nextWander = now + RANDOM_FLOAT(3.0f, 7.0f);
				}
				else if (CanWalk(pBot, yaw))
				{
					state.move = true;
				}
				else if (now >= state.nextJump && CanTraverse(pBot, yaw, 42.0f))
				{
					state.move = true;
					state.jump = true;
				}
				else
				{
					ChooseDirection(pBot, state, yaw, debug, "obstacle or drop");

					state.nextWander = now + RANDOM_FLOAT(3.0f, 7.0f);
				}
			}
		}

		// Smooth turning, independent of the AI decision frequency.
		float turn = UTIL_AngleDiff(state.goalYaw, state.currentYaw);

		const float maxTurn = 240.0f * milliseconds * 0.001f;

		if (turn > maxTurn)
			turn = maxTurn;
		else if (turn < -maxTurn)
			turn = -maxTurn;

		state.currentYaw = UTIL_AngleMod(state.goalYaw + turn);

		angles.x = 0.0f;
		angles.y = state.currentYaw;
		angles.z = 0.0f;

		pBot->pev->v_angle = angles;
		pBot->pev->angles = angles;
		pBot->pev->fixangle = 0;

		state.wasMoving = state.move && std::fabs(UTIL_AngleDiff(state.goalYaw, angles.y)) <= 8.0f;

		if (state.wasMoving)
		{
			forwardmove = state.moveSpeed;
			buttons |= IN_FORWARD;

			if (state.jump && onGround)
			{
				buttons |= IN_JUMP;

				state.nextJump = now + 1.0f;

				if (debug)
					ALERT(at_console, "AgBot: %s jumping\n", pBot->GetName());
			}
		}

		state.jump = false;

		if (debug && now >= state.nextDebug)
		{
			ALERT(at_console, "AgBot: %s yaw=%.1f goal=%.1f speed=%.1f grounded=%d\n", pBot->GetName(), state.currentYaw, state.goalYaw, pBot->pev->velocity.Length2D(), onGround);

			state.nextDebug = now + 1.0f;
		}
	}

	void RegisterCommands()
	{
		CVAR_REGISTER(&sv_bot_nav);
	}
}

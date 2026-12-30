/****
*
* Copyright (c) 2021-2026 The Phoenix Project Software. Some Rights Reserved.
*
* AURA
*
* Bot Waypoint
*
*
****/

#include "extdll.h"
#include "util.h"
#include "cbase.h"
#include "player.h"
#include "agglobal.h"
#include "agbot_waypoint.h"

#include <algorithm>
#include <queue>
#include <cmath>
#include <cstdlib>
#include <cerrno>
#include <climits>
#include <cfloat>

namespace AgBotWaypoint
{
	static constexpr int MAX_WAYPOINTS = 1024;
	static constexpr int MAX_LINKS = 16;
	static constexpr float MAX_LINK_DISTANCE = 256.0f;
	static constexpr float MIN_NODE_DISTANCE = 24.0f;

	struct Waypoint
	{
		Vector position;
		std::vector<int> links;
	};

	struct SearchEntry
	{
		int index;
		float score;

		bool operator<(const SearchEntry& other) const
		{
			return score > other.score;
		}
	};

	static std::vector<Waypoint> g_Waypoints;
	static bool g_bLevelActive = false;
	static unsigned int g_iGeneration = 0;

	int Count()
	{
		return static_cast<int>(g_Waypoints.size());
	}

	unsigned int Generation()
	{
		return g_iGeneration;
	}

	static bool IsValid(int index)
	{
		return index >= 0 && index < Count();
	}

	bool GetPosition(int index, Vector& position)
	{
		if (!IsValid(index))
			return false;

		position = g_Waypoints[index].position;

		return true;
	}

	static void Clear()
	{
		g_Waypoints.clear();
		++g_iGeneration;
	}

	void LevelInit()
	{
		Clear();

		g_Waypoints.reserve(MAX_WAYPOINTS);
		g_bLevelActive = true;
	}

	void LevelShutdown()
	{
		g_bLevelActive = false;

		Clear();
	}

	static bool ParseIndex(const char* text, int& index)
	{
		if (!text || !text[0])
			return false;

		char* end = nullptr;
		errno = 0;

		const long value = std::strtol(text, &end, 10);

		if (errno == ERANGE || end == text || *end || value < 0 || value > INT_MAX)
			return false;

		index = static_cast<int>(value);

		return true;
	}

	static bool HasFloor(const Vector& position)
	{
		TraceResult tr = {};

		UTIL_TraceHull(position + Vector(0, 0, 2), position - Vector(0, 0, 16), ignore_monsters, human_hull, nullptr, &tr);

		return !tr.fStartSolid && !tr.fAllSolid && tr.flFraction < 1.0f && tr.vecPlaneNormal.z >= 0.7f;
	}

	static bool CanLink(const Vector& from, const Vector& to)
	{
		const Vector delta = to - from;
		const float distance = delta.Length();

		if (distance < MIN_NODE_DISTANCE || distance > MAX_LINK_DISTANCE || std::fabs(delta.z) > 16.0f)
			return false;

		TraceResult tr = {};

		// check if a standing player can travel between both waypoints
		UTIL_TraceHull(from + Vector(0, 0, 2), to + Vector(0, 0, 2), ignore_monsters, human_hull, nullptr, &tr);

		if (tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1.0f)
			return false;

		// check for ground support
		const int samples = static_cast<int>(std::ceil(distance / 24.0f));

		for (int i = 0; i <= samples; ++i)
		{
			const Vector position = from + delta * (static_cast<float>(i) / samples);

			if (!HasFloor(position))
				return false;
		}

		return true;
	}

	bool FindRoute(int start, int goal, std::vector<int>& route)
	{
		route.clear();

		if (!g_bLevelActive || !IsValid(start) || !IsValid(goal))
			return false;

		std::vector<float> cost(Count(), FLT_MAX);
		std::vector<int> parent(Count(), -1);
		std::vector<bool> closed(Count(), false);

		std::priority_queue<SearchEntry> open;

		cost[start] = 0.0f;

		open.push({ start, (g_Waypoints[goal].position - g_Waypoints[start].position).Length() });

		while (!open.empty())
		{
			const int current = open.top().index;

			open.pop();

			if (closed[current])
				continue;

			closed[current] = true;

			if (current == goal)
			{
				for (int index = goal; index != -1; index = parent[index])
					route.push_back(index);

				std::reverse(route.begin(), route.end());

				return true;
			}

			for (int next : g_Waypoints[current].links)
			{
				if (!IsValid(next) || closed[next])
					continue;

				const float edgeCost = (g_Waypoints[next].position - g_Waypoints[current].position).Length();
				const float newCost = cost[current] + edgeCost;

				if (newCost >= cost[next])
					continue;

				cost[next] = newCost;
				parent[next] = current;

				const float heuristic = (g_Waypoints[goal].position - g_Waypoints[next].position).Length();

				open.push({ next, newCost + heuristic });
			}
		}

		return false;
	}

	static void AddCommand()
	{
		int slot = 0;

		if (!g_bLevelActive || CMD_ARGC() != 2 || !ParseIndex(CMD_ARGV(1), slot) || slot < 1 || slot > gpGlobals->maxClients)
		{
			ALERT(at_console, "Usage: sv_bot_wpadd <player_slot>\n");
			return;
		}

		CBasePlayer* pPlayer = AgPlayerByIndex(slot);

		if (!pPlayer || !pPlayer->m_bIsConnected || pPlayer->IsProxy() || pPlayer->IsSpectator() || !pPlayer->IsAlive())
		{
			ALERT(at_console, "AgBotWaypoint: invalid player\n");
			return;
		}

		if (!(pPlayer->pev->flags & FL_ONGROUND) || (pPlayer->pev->flags & FL_DUCKING) || pPlayer->pev->movetype != MOVETYPE_WALK || pPlayer->pev->waterlevel >= 2)
		{
			ALERT(at_console, "AgBotWaypoint: stand upright on dry ground\n");
			return;
		}

		const Vector position = pPlayer->pev->origin;

		if (!HasFloor(position) || Count() >= MAX_WAYPOINTS)
		{
			ALERT(at_console, "AgBotWaypoint: invalid ground or node limit reached\n");
			return;
		}

		for (int i = 0; i < Count(); ++i)
		{
			if ((g_Waypoints[i].position - position).Length() < MIN_NODE_DISTANCE)
			{
				ALERT(at_console, "AgBotWaypoint: too close to node %d\n", i);
				return;
			}
		}

		const int index = Count();

		Waypoint waypoint;
		waypoint.position = position;

		g_Waypoints.push_back(waypoint);

		++g_iGeneration;

		ALERT(at_console, "AgBotWaypoint: added %d at (%.1f %.1f %.1f)\n", index, position.x, position.y, position.z);
	}

	static void LinkCommand()
	{
		int from = 0;
		int to = 0;

		if (!g_bLevelActive || CMD_ARGC() != 3 || !ParseIndex(CMD_ARGV(1), from) || !ParseIndex(CMD_ARGV(2), to) || !IsValid(from) || !IsValid(to) || from == to)
		{
			ALERT(at_console, "Usage: sv_bot_wplink <from> <to>\n");
			return;
		}

		std::vector<int>& links = g_Waypoints[from].links;

		if (std::find(links.begin(), links.end(), to) != links.end())
		{
			ALERT(at_console, "AgBotWaypoint: link already exists\n");
			return;
		}

		if (static_cast<int>(links.size()) >= MAX_LINKS || !CanLink(g_Waypoints[from].position, g_Waypoints[to].position))
		{
			ALERT(at_console, "AgBotWaypoint: invalid or blocked link %d -> %d\n", from, to);
			return;
		}

		links.push_back(to);

		++g_iGeneration;

		ALERT(at_console, "AgBotWaypoint: linked %d -> %d\n", from, to);
	}

	static void ListCommand()
	{
		for (int i = 0; i < Count(); ++i)
		{
			const Waypoint& waypoint = g_Waypoints[i];

			ALERT(at_console, "AgBotWaypoint: %d (%.1f %.1f %.1f), %d outgoing link(s)\n", i, waypoint.position.x, waypoint.position.y, waypoint.position.z, static_cast<int>(waypoint.links.size()));
		}

		ALERT(at_console, "AgBotWaypoint: %d node(s), generation %u\n", Count(), g_iGeneration);
	}

	static void RouteCommand()
	{
		int start = 0;
		int goal = 0;

		if (CMD_ARGC() != 3 || !ParseIndex(CMD_ARGV(1), start) || !ParseIndex(CMD_ARGV(2), goal) || !IsValid(start) || !IsValid(goal))
		{
			ALERT(at_console, "Usage: sv_bot_wproute <start> <goal>\n");
			return;
		}

		std::vector<int> route;

		if (!FindRoute(start, goal, route))
		{
			ALERT(at_console, "AgBotWaypoint: no route from %d to %d\n", start, goal);
			return;
		}

		ALERT(at_console, "AgBotWaypoint: route %d -> %d (%d nodes)\n", start, goal, static_cast<int>(route.size()));

		for (int index : route)
			ALERT(at_console, "  %d\n", index);
	}

	static void ClearCommand()
	{
		if (!g_bLevelActive)
			return;

		Clear();

		ALERT(at_console, "AgBotWaypoint: graph cleared\n");
	}

	void RegisterCommands()
	{
		ADD_SERVER_COMMAND("sv_bot_wpadd", AddCommand);
		ADD_SERVER_COMMAND("sv_bot_wplink", LinkCommand);
		ADD_SERVER_COMMAND("sv_bot_wplist", ListCommand);
		ADD_SERVER_COMMAND("sv_bot_wproute", RouteCommand);
		ADD_SERVER_COMMAND("sv_bot_wpclear", ClearCommand);
	}
}

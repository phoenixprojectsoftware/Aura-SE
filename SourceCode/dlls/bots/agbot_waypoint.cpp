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
#include "weapons.h"
#include <utility>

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

	static float g_flNextShow = 0.0f;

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

	static unsigned int g_iRevision = 0;

	unsigned int Revision()
	{
		return g_iRevision;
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
		++g_iRevision;
	}

	void LevelInit()
	{
		Clear();
		g_flNextShow = 0.0f;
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

	static bool CanReachPosition(const Vector& from, const Vector& to)
	{
		const Vector delta = to - from;
		const float distance = delta.Length();

		if (distance > MAX_LINK_DISTANCE || std::fabs(delta.z) > 16.0f)
			return false;

		TraceResult tr = {};

		UTIL_TraceHull(from + Vector(0, 0, 2), to + Vector(0, 0, 2), ignore_monsters, human_hull, nullptr, &tr);

		if (tr.fStartSolid || tr.fAllSolid || tr.flFraction < 1.0)
			return false;

		int samples = static_cast<int>(std::ceil(distance / 24.0f));

		if (samples < 1)
			samples = 1;

		for (int i = 0; i <= samples; ++i)
		{
			const Vector position = from + delta * (static_cast<float>(i) / samples);

			if (!HasFloor(position))
				return false;
		}

		return true;
	}

	static bool CanLink(const Vector& from, const Vector& to)
	{
		return (to - from).Length() >= MIN_NODE_DISTANCE && CanReachPosition(from, to);
	}

	bool CanReachWaypoint(const Vector& position, int index)
	{
		return g_bLevelActive && IsValid(index) && CanReachPosition(position, g_Waypoints[index].position);
	}

	int FindOrCreate(const Vector& position, float reuseDistance, bool& created)
	{
		created = false;

		if (!g_bLevelActive || !CanReachPosition(position, position))
			return -1;

		std::vector<std::pair<float, int>> nearby;
		bool tooClose = false;

		for (int i = 0; i < Count(); ++i)
		{
			const Vector delta = g_Waypoints[i].position - position;
			const float distance = delta.Length();

			if (distance < MIN_NODE_DISTANCE)
				tooClose = true;

			if (distance <= reuseDistance && std::fabs(delta.z) <= 16.0f)
				nearby.emplace_back(distance, i);
		}

		std::sort(nearby.begin(), nearby.end());

		for (int i = 0; i < static_cast<int>(nearby.size()) && i < 8; ++i)
		{
			const int index = nearby[i].second;

			if (CanReachWaypoint(position, index))
				return index;
		}

		if (tooClose || Count() >= MAX_WAYPOINTS)
			return -1;

		const int index = Count();

		Waypoint waypoint;
		waypoint.position = position;

		g_Waypoints.push_back(waypoint);

		++g_iRevision;

		created = true;

		return index;
	}

	bool TryAddLink(int from, int to)
	{
		if (!g_bLevelActive || !IsValid(from) || !IsValid(to) || from == to)
			return false;

		std::vector<int>& links = g_Waypoints[from].links;

		if (static_cast<int>(links.size()) >= MAX_LINKS || std::find(links.begin(), links.end(), to) != links.end())
			return false;

		if (!CanLink(g_Waypoints[from].position, g_Waypoints[to].position))
			return false;

		links.push_back(to);

		++g_iRevision;

		return true;
	}

	int ConnectNearby(int index)
	{
		if (!g_bLevelActive || !IsValid(index))
			return 0;

		const Vector position = g_Waypoints[index].position;

		std::vector<std::pair<float, int>> nearby;

		for (int i = 0; i < Count(); ++i)
		{
			if (i == index)
				continue;

			const Vector delta = g_Waypoints[i].position - position;
			const float distance = delta.Length();

			if (distance >= MIN_NODE_DISTANCE && distance <= MAX_LINK_DISTANCE && std::fabs(delta.z) <= 16.0f)
				nearby.emplace_back(distance, i);
		}

		std::sort(nearby.begin(), nearby.end());

		int added = 0;

		for (int i = 0; i < static_cast<int>(nearby.size()) && i < 6; ++i)
		{
			const int other = nearby[i].second;

			if (TryAddLink(index, other))
				++added;

			if (TryAddLink(other, index))
				++added;
		}

		return added;
	}

	int FindRouteStart(const Vector& position)
	{
		if (!g_bLevelActive)
			return -1;

		std::vector<std::pair<float, int>> candidates;

		for (int i = 0; i < Count(); ++i)
		{
			const Waypoint& waypoint = g_Waypoints[i];

			if (waypoint.links.empty())
				continue;

			const Vector delta = waypoint.position - position;
			const float distance = delta.Length();

			if (distance <= MAX_LINK_DISTANCE && std::fabs(delta.z) <= 16.0f)
				candidates.emplace_back(distance, i);
		}

		std::sort(candidates.begin(), candidates.end());

		for (int i = 0; i < static_cast<int>(candidates.size()) && i < 8; ++i)
		{
			const int index = candidates[i].second;

			if (CanReachPosition(position, g_Waypoints[index].position))
				return index;
		}

		return -1;
	}

	int FindRandomGoal(int start)
	{
		if (!g_bLevelActive || !IsValid(start))
			return -1;

		std::vector<bool> visited(Count(), false);
		std::vector<int> reachable;

		visited[start] = true;
		reachable.push_back(start);

		for (int i = 0; i < static_cast<int>(reachable.size()); ++i)
		{
			for (int next : g_Waypoints[reachable[i]].links)
			{
				if (!IsValid(next) || visited[next])
					continue;

				visited[next] = true;
				reachable.push_back(next);
			}
		}

		if (reachable.size() < 2)
			return -1;

		return reachable[RANDOM_LONG(1, static_cast<int>(reachable.size()) - 1)];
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

		++g_iRevision;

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

		++g_iRevision;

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

	static void DrawBeam(CBasePlayer* pPlayer, const Vector& from, const Vector& to, int r, int g, int b)
	{
		if (!g_sModelIndexLaser)
			return;

		MESSAGE_BEGIN(MSG_ONE_UNRELIABLE, SVC_TEMPENTITY, nullptr, pPlayer->pev);
		WRITE_BYTE(TE_BEAMPOINTS);

		WRITE_COORD(from.x);
		WRITE_COORD(from.y);
		WRITE_COORD(from.z);

		WRITE_COORD(to.x);
		WRITE_COORD(to.y);
		WRITE_COORD(to.z);

		WRITE_SHORT(g_sModelIndexLaser);

		WRITE_BYTE(0);
		WRITE_BYTE(0);
		WRITE_BYTE(50); // lifetime: 5 seconds
		WRITE_BYTE(6);
		WRITE_BYTE(0);

		WRITE_BYTE(r);
		WRITE_BYTE(g);
		WRITE_BYTE(b);

		WRITE_BYTE(200);
		WRITE_BYTE(0);
		MESSAGE_END();
	}

	static void ShowCommand()
	{
		int slot = 0;

		if (!g_bLevelActive || CMD_ARGC() != 2 || !ParseIndex(CMD_ARGV(1), slot) || slot < 1 || slot > gpGlobals->maxClients)
		{
			ALERT(at_console, "Usage: sv_bot_wpshow <player_slot>\n");
			return;
		}

		CBasePlayer* pPlayer = AgPlayerByIndex(slot);

		if (!pPlayer || !pPlayer->m_bIsConnected || pPlayer->IsProxy() || (pPlayer->pev->flags & FL_FAKECLIENT))
			return;

		if (gpGlobals->time < g_flNextShow || !g_sModelIndexLaser)
			return;

		g_flNextShow = gpGlobals->time + 2.0f;

		std::vector<std::pair<float, int>> nearby;

		for (int i = 0; i < Count(); ++i)
		{
			const float distance = (g_Waypoints[i].position - pPlayer->pev->origin).Length();

			if (distance <= 768.0f)
				nearby.emplace_back(distance, i);
		}

		std::sort(nearby.begin(), nearby.end());

		int nodes = 0;
		int links = 0;

		for (const auto& entry : nearby)
		{
			if (nodes >= 12)
				break;

			const Waypoint& waypoint = g_Waypoints[entry.second];

			DrawBeam(pPlayer, waypoint.position - Vector(0, 0, 28), waypoint.position + Vector(0, 0, 28), 80, 255, 80);

			++nodes;

			for (int next : waypoint.links)
			{
				if (links <= 12)
					break;

				if (!IsValid(next))
					continue;

				DrawBeam(pPlayer, waypoint.position, g_Waypoints[next].position, 80, 160, 255);

				++links;
			}
		}

		ALERT(at_console, "AgBotWaypint: displayed %d nodes, %d links for slot %d\n", nodes, links, slot);
	}

	void RegisterCommands()
	{
		ADD_SERVER_COMMAND("sv_bot_wpadd", AddCommand);
		ADD_SERVER_COMMAND("sv_bot_wplink", LinkCommand);
		ADD_SERVER_COMMAND("sv_bot_wplist", ListCommand);
		ADD_SERVER_COMMAND("sv_bot_wproute", RouteCommand);
		ADD_SERVER_COMMAND("sv_bot_wpclear", ClearCommand);
		ADD_SERVER_COMMAND("sv_bot_wpshow", ShowCommand);
	}
}

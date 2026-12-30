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

#pragma once

#include <vector>

class Vector;

namespace AgBotWaypoint
{
	void RegisterCommands();
	void LevelInit();
	void LevelShutdown();

	int Count();
	unsigned int Generation();
	bool GetPosition(int index, Vector& position);
	bool FindRoute(int start, int goal, std::vector<int>& route);

	int FindRouteStart(const Vector& position);
	int FindRandomGoal(int start);

	unsigned int Revision();

	bool CanReachWaypoint(const Vector& position, int index);
	int FindOrCreate(const Vector& position, float reuseDistance, bool& created);
	bool TryAddLink(int from, int to);
	int ConnectNearby(int index);
}

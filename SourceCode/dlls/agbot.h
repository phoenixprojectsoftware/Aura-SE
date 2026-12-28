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

#pragma once

namespace AgBot
{
	void RegisterCommands();
	void LevelInit();
	void LevelShutdown();
	void Frame();
	void OnPlayerSpawn(int index);
}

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

#pragma once

class CBasePlayer;
class Vector;

namespace AgBotMovement
{
	void LevelInit(int maxClients);
	void LevelShutdown();
	void ResetSlot(int index);
	void BuildCommand(CBasePlayer* pBot, int milliseconds, bool debug, Vector& angles, float& forwardmove, unsigned short& buttons);
	void RegisterCommands();
}

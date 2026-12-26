//-------------------------------------------------------------------------
/*
Copyright (C) 2010-2019 EDuke32 developers and contributors
Copyright (C) 2019 sirlemonhead, Nuke.YKT

This file is part of PCExhumed.

PCExhumed is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License version 2
as published by the Free Software Foundation.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/
//-------------------------------------------------------------------------

#ifndef __status_h__
#define __status_h__

//extern short nMaskY;
extern short nCounterBullet;
extern short airpages;

void RefreshStatus();
void InitStatus();
void ResetStatusInventory();
void UnMaskStatus();
void MaskStatus();
void LoadStatus();
void SetPlayerItem(short nPlayer, short nItem);
void SetMagicFrame();
void SetMagicFrameKeepItem();   // NNBuild: the same, but an item's picture that is still the right one goes on moving
void SetHealthFrame(short nVal);
void SetAirFrame();
void MoveStatus();
void DrawSnakeCamStatus();
void DrawStatus();
int NetMessageFirstRow();
void DrawNetMessages(int row);
int BuildStatusAnim(int val, int nFlags);
void SetNextItem(int nPlayer);
void SetPrevItem(int nPlayer);
void SetCounter(short nVal);
void SetCounterImmediate(short nVal);

void ClearStatusMessage();
void StatusMessage(int messageTime, const char* fmt, ...);

void DrawScoreboard(void);   // NNBuild: the player list on Show_Scoreboard

#endif

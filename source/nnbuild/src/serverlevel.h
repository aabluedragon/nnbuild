#ifndef NNBUILD_SERVERLEVEL_H
#define NNBUILD_SERVERLEVEL_H

#include "osd.h"

bool Net_QueueServerLevel(const char *pack, const char *level);
bool Net_ServerLevelChangePending(void);
void Net_RunServerLevelChange(void);
int Net_LevelsCommand(const osdfuncparm_t *parm);
int Net_MapCycleCommand(const osdfuncparm_t *parm);
bool Net_SetMapCycleStart(const char *number);
const char *Net_ServerPackOverride(void);

void Net_SetServerLaunchFile(const char *path, bool probe);
bool Net_RestoreServerLaunch(void);
bool Net_IsContentLaunch(void);
bool Net_IsContentProbe(void);
bool Net_ApplyServerLaunchLevel(void);
bool Net_CheckLaunchMap(void);
void Net_RestoreServerSettings(void);

#endif

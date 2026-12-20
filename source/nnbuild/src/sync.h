#ifndef SYNC_H
#define SYNC_H

#define MAX_SYNC_TYPES 16

#define DEFINE_SYNCFUNC(funcname) { #funcname, funcname }
typedef struct
{
    const char* name;
    char (*func)(void);
} SyncType_t;

#include "nnbsynccheck.h"
#include "nnbpacket.h"
extern nnb_synccheck_t g_syncCheck;
void Net_SyncReset(int32_t start);

void initsynccrc(void);
void Net_GetSyncStat(void);
uint32_t Net_SyncCheckNow(void);
void Net_DisplaySyncMsg(void);
void Net_AddSyncInfoToPacket(nnb_writer_t *w);
void Net_GetSyncInfoFromPacket(nnb_reader_t *r, int otherconnectindex);

#endif
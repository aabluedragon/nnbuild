#pragma once
#include "mmulti.h"
#include "nnbmapfiles.h"
#include "nnbhttp.h"

// Shadow Warrior and PowerSlave stage files before their ordered level
// announcement. Poll the reply channel separately so an initial roster can
// wait for the files without consuming READY or other gameplay messages.
struct nnb_multifiles_t
{
    using finish_fn = void (*)(int, nnb_filebatch_t const &);
    nnb_filebatch_t batches[MAXMULTIPLAYERS];
    finish_fn finish = nullptr;

    void start(int slot, nnb_mapfiles_t const &files, nnb_sendfn send, uint8_t header, uint8_t chunk,
               char const *tag, finish_fn done, int level = 0)
    {
        if ((unsigned)slot >= MAXMULTIPLAYERS)
            return;
        finish = done;
        auto &batch = batches[slot];
        if (batch.begin(files, send, (void *)(intptr_t)slot, header, chunk, tag, mmulti_filechannel(slot), level))
            finish(slot, batch);
    }

    bool poll()
    {
        bool waiting = false;
        for (int i = 0; i < MAXMULTIPLAYERS; ++i)
        {
            auto &batch = batches[i];
            if (!batch.pending)
                continue;
            uint8_t reply[6];
            if (batch.expired(timerGetTicks()))
                mmulti_dropslot(i);
            if (!mmulti_slotconnected(i))
                batch.pending = false;
            else if (mmulti_takefilereply(i, reply) && batch.reply(reply, sizeof(reply)))
                finish(i, batch);
            waiting |= batch.pending;
        }
        return waiting;
    }

    // Only at startup. A running match polls at its regular tick rate.
    void wait()
    {
        while (poll() && !quitevent)
        {
            handleevents();
            int from;
            mmulti_getpacket(&from, nullptr);
            NNB_HttpNap();
        }
    }
};

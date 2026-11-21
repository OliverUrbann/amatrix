/* Feature: a gap in the timeline.  While we do not sync, the peer writes 35
 * messages, more than a /sync timeline holds (20): the server answers
 * "limited" and leaves the older ones out.  amx_sync fetches them
 * (prev_batch) and hands them out like live events: all 35 exactly once,
 * oldest first, before "gap done", none flagged as history. */
#include <ctype.h>
#include "mxtest.h"

void plat_sleep(int seconds);

#define N 35

static int have_body(void *b) { return mxt_find(AMX_EV_MESSAGE, NULL, NULL, (const char *)b) != NULL; }

int main(int argc, char **argv)
{
    MxtArgs a;
    AmxClient *c;
    MxtEvent *inv;
    char *room = NULL, want[16];
    int i, tries, seen[N + 1], order_ok = 1, last = 0, total = 0, done_at = -1, peer_done = 0;

    mxt_args(argc, argv, &a);
    c = mxt_client(&a);
    MXT_OK(mxt_sync_until(c, mxt_have_invite, NULL, 180), "invited");
    inv = mxt_find(AMX_EV_INVITE, NULL, NULL, NULL);
    MXT_OK(inv && amx_join(c, inv->room_id, &room) == 0, "joined");
    if (!room) return mxt_done();
    MXT_OK(mxt_sync_until(c, have_body, "gap start", 240), "live: 'gap start' arrived");
    MXT_OK(amx_send_text(c, room, "gap go", NULL) == 0, "sent 'gap go' (%s)", amx_error(c));

    /* no /sync now: look at the newest message of the room until the peer is done */
    for (tries = 0; tries < 120 && !peer_done; tries++) {
        int from = mxt_n_ev;
        plat_sleep(2);
        if (amx_load_history(c, room, 1, 1, NULL) < 0) continue;
        for (i = from; i < mxt_n_ev; i++)
            if (mxt_ev[i].body && !strcmp(mxt_ev[i].body, "gap done")) peer_done = 1;
    }
    MXT_OK(peer_done, "the peer wrote its messages while we did not sync");
    mxt_n_ev = 0;                                   /* only what /sync brings from here */

    MXT_OK(mxt_sync_until(c, have_body, "gap done", 300), "'gap done' arrived by sync");
    memset(seen, 0, sizeof seen);
    for (i = 0; i < mxt_n_ev; i++) {
        int k;
        if (mxt_ev[i].type != AMX_EV_MESSAGE || !mxt_ev[i].body) continue;
        if (!strcmp(mxt_ev[i].body, "gap done")) { if (done_at < 0) done_at = i; continue; }
        if (strncmp(mxt_ev[i].body, "gap ", 4) || !isdigit((unsigned char)mxt_ev[i].body[4])) continue;
        k = atoi(mxt_ev[i].body + 4);
        if (k < 1 || k > N) continue;
        if (mxt_ev[i].history || k <= last || done_at >= 0) order_ok = 0;
        last = k;
        seen[k]++;
        total++;
    }
    for (i = 1; i <= N; i++) if (seen[i] != 1) { snprintf(want, sizeof want, "gap %02d", i); break; }
    MXT_OK(i == N + 1, "all %d messages exactly once%s%s", N, i == N + 1 ? "" : ", missing/double: ",
           i == N + 1 ? "" : want);
    MXT_OK(order_ok && total == N, "oldest first, before 'gap done', as live events");
    MXT_OK(mxt_count(AMX_EV_UNDECRYPTABLE, room, NULL) == 0, "nothing undecryptable");
    amx_send_text(c, room, "gap ok", NULL);

    free(room);
    amx_client_free(c);
    amx_cleanup();
    return mxt_done();
}

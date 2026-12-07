#ifndef SUBSONICOFFLINE_H
#define SUBSONICOFFLINE_H
#include "subsonic.h"
typedef enum { SUBSONIC_OFFLINE_PENDING, SUBSONIC_OFFLINE_COMPLETE,
 SUBSONIC_OFFLINE_STOPPED, SUBSONIC_OFFLINE_FAILED } subsonic_offline_result_t;
// done and total count network downloads in the current sync.
typedef struct { bool running,removing; subsonic_offline_result_t result; int done,total; long long bytes; char message[256],source[33],path[512]; } subsonic_offline_status_t;
void subsonicoffline_set_notify(void (*notify)(void));
bool subsonicoffline_start(const subsonic_client_t *client,const char *root,bool refresh);
// Explicit removal checks account identity and deterministic cache paths.
bool subsonicoffline_remove(const subsonic_client_t *client,const char *root,const char *const *paths,int count,bool all);
void subsonicoffline_cancel(void);
void subsonicoffline_status(subsonic_offline_status_t *out);
void subsonicoffline_acknowledge_result(void);
bool subsonicoffline_busy(void);
unsigned subsonicoffline_revision(void);
void subsonicoffline_yield_begin(void);
void subsonicoffline_yield_end(void);
#endif

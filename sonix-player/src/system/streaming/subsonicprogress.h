#ifndef SUBSONICPROGRESS_H
#define SUBSONICPROGRESS_H
typedef enum {
    SUBSONIC_PROGRESS_CATALOG, SUBSONIC_PROGRESS_ARTWORK,
    SUBSONIC_PROGRESS_LIBRARY, SUBSONIC_PROGRESS_PLAYLISTS
} subsonic_progress_phase_t;
typedef struct { subsonic_progress_phase_t phase; int done,total; } subsonic_progress_t;
// The notifier may run on a worker; it must only queue a GUI event.
void subsonicprogress_set_notify(void (*notify)(void));
void subsonicprogress_report(subsonic_progress_phase_t phase,int done,int total);
void subsonicprogress_get(subsonic_progress_t *out);
#endif

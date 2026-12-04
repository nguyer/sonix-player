#include "subsonicprogress.h"
#include <pthread.h>
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static subsonic_progress_t status;
static void (*changed)(void);
void subsonicprogress_set_notify(void (*notify)(void)) {
    pthread_mutex_lock(&lock);changed=notify;pthread_mutex_unlock(&lock);
}
void subsonicprogress_report(subsonic_progress_phase_t phase,int done,int total) {
    pthread_mutex_lock(&lock);
    status=(subsonic_progress_t){phase,done,total};
    void (*notify)(void)=changed;
    pthread_mutex_unlock(&lock);
    if(notify)notify();
}
void subsonicprogress_get(subsonic_progress_t *out) {
    pthread_mutex_lock(&lock);*out=status;pthread_mutex_unlock(&lock);
}

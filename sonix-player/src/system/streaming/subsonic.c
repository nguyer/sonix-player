#include "src/system/core/lang.h"
#include "subsonic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <strings.h>
#include <pthread.h>
#include <time.h>
#include <limits.h>
#include "src/system/net/wifi.h"
#include <sys/statvfs.h>
#include "src/system/core/json.h"
#include "src/system/core/md5.h"
#include "src/system/net/http.h"
#include "src/system/decode/flacverify.h"
#ifndef HOST_BUILD
#include "src/system/device/sysinfo.h"
#endif

static pthread_mutex_t availability_lock=PTHREAD_MUTEX_INITIALIZER;
static struct {char server[512],username[128];bool available;} servers[4];
static unsigned server_slot,availability_revision;
unsigned subsonic_availability_revision(void){pthread_mutex_lock(&availability_lock);unsigned value=availability_revision;pthread_mutex_unlock(&availability_lock);return value;}
static void (*availability_notify)(void);
void subsonic_set_availability_notify(void (*notify)(void)){pthread_mutex_lock(&availability_lock);availability_notify=notify;pthread_mutex_unlock(&availability_lock);}
static void notify_availability(void){pthread_mutex_lock(&availability_lock);void (*notify)(void)=availability_notify;pthread_mutex_unlock(&availability_lock);if(notify)notify();}
#ifdef HOST_BUILD
static bool network_available=true;
#else
static bool network_available=false;
#endif
void subsonic_forget_server(const char *server,const char *username) {
 pthread_mutex_lock(&availability_lock);
 for(int i=0;i<4;++i)if(!strcmp(servers[i].server,server) && !strcmp(servers[i].username,username))servers[i].available=false;
 ++availability_revision;
 pthread_mutex_unlock(&availability_lock);notify_availability();
}
bool subsonic_network_available(void) {
 pthread_mutex_lock(&availability_lock);bool value=network_available;
 pthread_mutex_unlock(&availability_lock);return value;
}
void subsonic_set_network_available(bool available) {
 pthread_mutex_lock(&availability_lock);
 if(network_available!=available){for(int i=0;i<4;++i)servers[i].available=false;++availability_revision;}
 network_available=available;
 pthread_mutex_unlock(&availability_lock);notify_availability();
}
static void note_server(const subsonic_client_t *c,bool available) {
 pthread_mutex_lock(&availability_lock);unsigned previous=availability_revision;int slot=-1;
 for(int i=0;i<4;++i)if(!strcmp(servers[i].server,c->base_url) && !strcmp(servers[i].username,c->username))slot=i;
 if(slot<0){slot=(int)(server_slot++%4);++availability_revision;}
 if(servers[slot].available!=(available && network_available))++availability_revision;
 snprintf(servers[slot].server,sizeof(servers[slot].server),"%s",c->base_url);
 snprintf(servers[slot].username,sizeof(servers[slot].username),"%s",c->username);
 servers[slot].available=available && network_available;bool changed=previous!=availability_revision;pthread_mutex_unlock(&availability_lock);if(changed)notify_availability();
}
bool subsonic_server_available(const char *server,const char *username){
 pthread_mutex_lock(&availability_lock);bool available=false;
 for(int i=0;i<4;++i)if(!strcmp(servers[i].server,server) && !strcmp(servers[i].username,username))available=servers[i].available;
 pthread_mutex_unlock(&availability_lock);return available;
}

typedef struct download_writer download_writer_t;
static void download_writer_abort(download_writer_t *writer);
static download_writer_t *active_writer;
static pthread_mutex_t transfer_lock = PTHREAD_MUTEX_INITIALIZER;
static http_stream_t *active_stream;
static bool transfer_busy, transfer_cancelled;

bool subsonic_download_busy(void) {
	pthread_mutex_lock(&transfer_lock);
	bool busy = transfer_busy;
	pthread_mutex_unlock(&transfer_lock);
	return busy;
}

void subsonic_download_cancel(void) {
	pthread_mutex_lock(&transfer_lock);
	if (transfer_busy) transfer_cancelled = true;
    if(active_writer)download_writer_abort(active_writer);
	if (active_stream) http_stream_wake(active_stream);
	pthread_mutex_unlock(&transfer_lock);
}

static void transfer_close_stream(http_stream_t *stream) {
	pthread_mutex_lock(&transfer_lock);
	active_stream = NULL;
	pthread_mutex_unlock(&transfer_lock);
	http_stream_close(stream);
}

static bool fail(subsonic_client_t *c, const char *message) {
	snprintf(c->error, sizeof(c->error), "%s", message);
	return false;
}

void subsonic_client_clear(subsonic_client_t *c) {
	// Volatile writes prevent dead-store elimination of credential cleanup.
	volatile unsigned char *p = (volatile unsigned char *)c;
	for (size_t i = 0; i < sizeof(*c); ++i) p[i] = 0;
}

const char *subsonic_last_error(const subsonic_client_t *c) { return c->error; }

bool subsonic_client_init(subsonic_client_t *c, const char *url, const char *user, const char *password) {
	subsonic_client_clear(c);
	if (!url || !user || !password || !*user || !*password)
		return fail(c, tr("navidrome_server_username_and_password_are_required"));
	const char *authority;
	if (!strncmp(url, "https://", 8)) authority = url + 8;
	else if (!strncmp(url, "http://", 7)) authority = url + 7;
	else return fail(c, tr("navidrome_use_an_http_or_https_server_address"));
	if (!*authority || *authority == '/' || strpbrk(url, "?#@\r\n\t "))
		return fail(c, tr("navidrome_use_the_server_root_url_without_credentials_query_or_fragment"));
	if (strlen(url) >= sizeof(c->base_url) || strlen(user) >= sizeof(c->username) ||
		strlen(password) >= sizeof(c->password)) return fail(c, tr("navidrome_account_details_are_too_long"));
	strcpy(c->base_url, url);
	size_t n = strlen(c->base_url);
	while (n && c->base_url[n - 1] == '/') c->base_url[--n] = 0;
	strcpy(c->username, user);
	strcpy(c->password, password);
	return true;
}

// Authentication is sent as a POST form: http.c logs failing URL paths.
// A fresh random salt is required for every request (Subsonic API >= 1.13).
static bool auth_form(subsonic_client_t *c, const char *params, char *form, size_t size) {
	c->error[0] = 0;
	if (!c->base_url[0] || !c->username[0] || !c->password[0])
		return fail(c, tr("navidrome_configure_a_subsonic_account_first"));
	unsigned char random[16];
	FILE *rng = fopen("/dev/urandom", "rb");
	if (!rng) return fail(c, tr("navidrome_cannot_generate_authentication_salt"));
	size_t got = fread(random, 1, sizeof(random), rng);
	fclose(rng);
	if (got != sizeof(random)) return fail(c, tr("navidrome_cannot_generate_authentication_salt"));
	char salt[33], token[MD5_HEX_LEN], secret[sizeof(c->password) + 33];
	for (size_t i = 0; i < sizeof(random); ++i) snprintf(salt + 2 * i, 3, "%02x", random[i]);
	snprintf(secret, sizeof(secret), "%s%s", c->password, salt);
	md5_hex(secret, strlen(secret), token);
	volatile char *wipe = secret;
	for (size_t i = 0; i < sizeof(secret); ++i) wipe[i] = 0;
	char user[sizeof(c->username) * 3];
	http_url_encode(c->username, user, sizeof(user));
	int n = snprintf(form, size, "u=%s&t=%s&s=%s&v=1.16.1&c=SonixPlayer&f=json%s",
					 user, token, salt, params);
	if (n < 0 || (size_t)n >= size) return fail(c, tr("navidrome_request_is_too_long"));
	return true;
}

bool subsonic_api_call(subsonic_client_t *c, const char *method, const char *params,
				 char **body, json_doc_t *doc, int *response) {
	char url[640];
	size_t form_size = strlen(params) + 1400;
	if (form_size > 2 * 1024 * 1024) return fail(c, tr("navidrome_request_is_too_long"));
	char *form = malloc(form_size);
	if (!form) return fail(c, tr("navidrome_not_enough_memory_for_the_request"));
	if (!auth_form(c, params, form, form_size)) { free(form); return false; }
	snprintf(url, sizeof(url), "%s/rest/%s.view", c->base_url, method);
	http_req_t req = {.method = "POST", .body = form, .want_error_body = true};
	int status = 0;
	bool requested = http_request(url, &req, body, NULL, 2 * 1024 * 1024, 15, &status);
	free(form);
	if (!requested){note_server(c,false);return fail(c,tr("navidrome_cannot_reach_the_subsonic_server_check_the_address_and_connection"));}
	note_server(c,status<500 && status!=401 && status!=403);
	if (!json_parse(*body, doc)) {
		note_server(c,false);
		free(*body);
		return fail(c, tr("navidrome_invalid_json_response_from_the_subsonic_server"));
	}
	*response = json_get(doc, json_root(doc), "subsonic-response");
	char state[16];
	json_obj_str(doc, *response, "status", state, sizeof(state));
	if (status == 200 && !strcmp(state, "ok")) return true;
	// Do not echo arbitrary server messages: a proxy may reflect credentials.
	long code = json_obj_long(doc, json_get(doc, *response, "error"), "code", 0);
	if (code == 40 || status == 401) {note_server(c,false);fail(c, tr("navidrome_the_server_rejected_the_username_or_password"));}
	else if (code == 50 || status == 403) fail(c, tr("navidrome_this_account_cannot_access_the_requested_resource"));
	else snprintf(c->error, sizeof(c->error), tr("navidrome_request_failed"), status, code);
	json_free(doc);
	free(*body);
	return false;
}

bool subsonic_ping(subsonic_client_t *c) {
	char *body;
	json_doc_t doc;
	int response;
	if (!subsonic_api_call(c, "ping", "", &body, &doc, &response)) return false;
	json_free(&doc);
	free(body);
	return true;
}

bool subsonic_cover(subsonic_client_t *c, const char *id, char **data, size_t *size) {
	*data = NULL;
	*size = 0;
	if (!id || !*id || strlen(id) >= 128) return fail(c, tr("navidrome_invalid_cover_id"));
	char encoded[384], params[420], form[4096], url[640];
	http_url_encode(id, encoded, sizeof(encoded));
	snprintf(params, sizeof(params), "&id=%s&size=512", encoded);
	if (!auth_form(c, params, form, sizeof(form))) return false;
	snprintf(url, sizeof(url), "%s/rest/getCoverArt.view", c->base_url);
	http_req_t req = {.method="POST", .body=form};
	int status = 0;
	const size_t limit = 2 * 1024 * 1024;
	if (!http_request(url, &req, data, size, limit, 15, &status)) return fail(c, tr("navidrome_cannot_fetch_album_artwork"));
	bool jpeg = *size >= 4 && !memcmp(*data, "\xff\xd8", 2) && !memcmp(*data + *size - 2, "\xff\xd9", 2);
	bool png = *size >= 20 && !memcmp(*data, "\x89PNG\r\n\x1a\n", 8) &&
		!memcmp(*data + *size - 12, "\0\0\0\0IEND", 8);
	if (status != 200 || *size >= limit || (!jpeg && !png)) {
		free(*data); *data = NULL; *size = 0;
		return fail(c, tr("navidrome_server_returned_invalid_or_oversized_album_artwork"));
	}
	return true;
}

int subsonic_search_songs(subsonic_client_t *c, const char *query, int offset,
						 subsonic_song_t *songs, int capacity) {
	if (!query || strlen(query) > 512 || offset < 0 || !songs || capacity < 1 || capacity > 500) {
		fail(c, tr("navidrome_invalid_song_search_parameters"));
		return -1;
	}
	char encoded[1537], params[1664];
	http_url_encode(query, encoded, sizeof(encoded));
	snprintf(params, sizeof(params), "&query=%s&songOffset=%d&songCount=%d&artistCount=0&albumCount=0",
			 encoded, offset, capacity);
	char *body;
	json_doc_t doc;
	int response;
	if (!subsonic_api_call(c, "search3", params, &body, &doc, &response)) return -1;
	int result = json_get(&doc, response, "searchResult3");
	int array = json_get(&doc, result, "song");
	int count = json_len(&doc, array);
	if (result < 0 || doc.toks[result].type != JSON_OBJECT ||
		(array >= 0 && doc.toks[array].type != JSON_ARRAY) || count > capacity) {
		fail(c, tr("navidrome_invalid_song_search_response"));
		count = -1;
	}
	for (int i = 0; i < count; ++i) {
		int item = json_at(&doc, array, i);
		subsonic_song_t *s = &songs[i];
		memset(s, 0, sizeof(*s));
		int id = json_get(&doc, item, "id");
		// Truncated IDs could associate playback events with the wrong song.
		if (id < 0 || doc.toks[id].type != JSON_STRING ||
			doc.toks[id].end - doc.toks[id].start >= (int)sizeof(s->id) ||
			!json_str(&doc, id, s->id, sizeof(s->id)) || !s->id[0]) {
			fail(c, tr("navidrome_server_returned_an_invalid_or_oversized_song_id"));
			count = -1;
			break;
		}
		json_obj_str(&doc, item, "albumId", s->album_id, sizeof(s->album_id));
		json_obj_str(&doc, item, "title", s->title, sizeof(s->title));
		json_obj_str(&doc, item, "artist", s->artist, sizeof(s->artist));
		json_obj_str(&doc, item, "album", s->album, sizeof(s->album));
		json_obj_str(&doc, item, "coverArt", s->cover_id, sizeof(s->cover_id));
		json_obj_str(&doc, item, "suffix", s->suffix, sizeof(s->suffix));
		json_obj_str(&doc, item, "albumArtist", s->album_artist, sizeof(s->album_artist));
		json_obj_str(&doc, item, "genre", s->genre, sizeof(s->genre));
		s->size_bytes=json_obj_llong(&doc,item,"size",0);
		json_obj_str(&doc,item,"created",s->created,sizeof(s->created));
		s->year = (int)json_obj_long(&doc, item, "year", 0);
		s->disc = (int)json_obj_long(&doc, item, "discNumber", 1);
		long duration = json_obj_long(&doc, item, "duration", 0);
		long track = json_obj_long(&doc, item, "track", 0);
		s->duration = duration >= 0 && duration <= 2147483647L ? (int)duration : 0;
		s->track = track >= 0 && track <= 2147483647L ? (int)track : 0;
        subsonic_song_normalize(s);
	}
	json_free(&doc);
	free(body);
	return count;
}

bool subsonic_download(subsonic_client_t *c,const char *id,const char *path) {
 return subsonic_download_limited(c,id,path,512LL*1024*1024,0,NULL);
}

static long long download_nanos(clockid_t clock) {
    struct timespec t;
    if(clock_gettime(clock,&t)!=0)return -1;
    return (long long)t.tv_sec*1000000000+t.tv_nsec;
}
static long long download_millis(void) {
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
    return (long long)t.tv_sec*1000+t.tv_nsec/1000000;
}
// Four fixed blocks let receive calls overlap SD writes without unbounded
// allocation or concurrent downloads. A slot stays occupied until its write
// finishes, so the producer can never overwrite data still being consumed.
#define DOWNLOAD_BLOCK (64*1024)
#define DOWNLOAD_BLOCKS 4
struct download_writer {
    pthread_mutex_t lock;
    pthread_cond_t ready,room;
    pthread_t thread;
    FILE *file;
    http_stream_t *stream;
    unsigned head,tail,count;
    size_t lengths[DOWNLOAD_BLOCKS];
    unsigned char blocks[DOWNLOAD_BLOCKS][DOWNLOAD_BLOCK];
    long long queued_bytes,write_ns,cpu_ns,wait_ns;
    size_t block_offset;
    bool finished,aborted,failed,expect_flac,invalid_flac;
};
static void download_writer_abort(download_writer_t *w) {
    pthread_mutex_lock(&w->lock);
    w->aborted=true;
    pthread_cond_broadcast(&w->ready);pthread_cond_broadcast(&w->room);
    pthread_mutex_unlock(&w->lock);
}
static bool download_writer_failed(download_writer_t *w) {
    pthread_mutex_lock(&w->lock);bool failed=w->failed;
    pthread_mutex_unlock(&w->lock);return failed;
}
static long long download_writer_pending(download_writer_t *w) {
    pthread_mutex_lock(&w->lock);long long bytes=w->queued_bytes;
    pthread_mutex_unlock(&w->lock);return bytes;
}
static bool download_writer_has_block(download_writer_t *w) {
    pthread_mutex_lock(&w->lock);
    while (!w->count && !w->finished && !w->aborted)
        pthread_cond_wait(&w->ready, &w->lock);
    bool ready = !w->aborted && w->count;
    pthread_mutex_unlock(&w->lock);
    return ready;
}

static void download_writer_fail(download_writer_t *w, bool invalid_flac) {
    pthread_mutex_lock(&w->lock);
    if (!w->aborted) {
        w->failed = true;
        w->invalid_flac = invalid_flac;
        w->aborted = true;
        pthread_cond_broadcast(&w->room);
    }
    pthread_mutex_unlock(&w->lock);
    http_stream_wake(w->stream);
}

// Write each queued block once and retain it until the verifier consumes it.
static size_t download_writer_read(void *arg, void *output, size_t requested) {
    download_writer_t *w = arg;
    size_t read = 0;
    while (read < requested) {
        if (!w->block_offset && !download_writer_has_block(w)) break;
        unsigned index = w->head;
        size_t length = w->lengths[index];
        if (!w->block_offset) {
            long long phase = download_nanos(CLOCK_MONOTONIC);
            bool written = fwrite(w->blocks[index], 1, length, w->file) == length;
            w->write_ns += download_nanos(CLOCK_MONOTONIC) - phase;
            if (!written) {
                download_writer_fail(w, false);
                break;
            }
        }
        size_t count = length - w->block_offset;
        if (count > requested - read) count = requested - read;
        if (output) memcpy((unsigned char *)output + read, w->blocks[index] + w->block_offset, count);
        read += count;
        w->block_offset += count;
        if (w->block_offset == length) {
            w->block_offset = 0;
            pthread_mutex_lock(&w->lock);
            w->queued_bytes -= (long long)length;
            w->head = (w->head + 1) % DOWNLOAD_BLOCKS;
            --w->count;
            pthread_cond_broadcast(&w->room);
            pthread_mutex_unlock(&w->lock);
        }
    }
    return read;
}

static void *download_writer_worker(void *arg) {
    download_writer_t *w = arg;
    long long began = download_nanos(CLOCK_THREAD_CPUTIME_ID);
    if (download_writer_has_block(w)) {
        bool native_flac = w->lengths[w->head] >= 4 && !memcmp(w->blocks[w->head], "fLaC", 4);
        if (w->expect_flac || native_flac) {
            if (!flac_verify_stream(download_writer_read, w)) download_writer_fail(w, true);
        } else {
            while (download_writer_read(w, NULL, DOWNLOAD_BLOCK)) {}
        }
    }
    long long phase=download_nanos(CLOCK_MONOTONIC);
    bool closed=fclose(w->file)==0;
    w->write_ns+=download_nanos(CLOCK_MONOTONIC)-phase;
    pthread_mutex_lock(&w->lock);
    if(!closed)w->failed=true;
    pthread_mutex_unlock(&w->lock);
    long long ended=download_nanos(CLOCK_THREAD_CPUTIME_ID);
    w->cpu_ns=began>=0 && ended>=0?ended-began:-1;
    return NULL;
}
static download_writer_t *download_writer_start(FILE *file,http_stream_t *stream,bool expect_flac) {
    download_writer_t *w=calloc(1,sizeof(*w));if(!w)return NULL;
    if(pthread_mutex_init(&w->lock,NULL)){free(w);return NULL;}
    if(pthread_cond_init(&w->ready,NULL)){
        pthread_mutex_destroy(&w->lock);free(w);return NULL;
    }
    if(pthread_cond_init(&w->room,NULL)){
        pthread_cond_destroy(&w->ready);pthread_mutex_destroy(&w->lock);free(w);return NULL;
    }
    w->file=file;w->stream=stream;w->expect_flac=expect_flac;
    if(pthread_create(&w->thread,NULL,download_writer_worker,w)){
        pthread_cond_destroy(&w->room);pthread_cond_destroy(&w->ready);
        pthread_mutex_destroy(&w->lock);free(w);return NULL;
    }
    pthread_mutex_lock(&transfer_lock);
    active_writer=w;
    if(transfer_cancelled)download_writer_abort(w);
    pthread_mutex_unlock(&transfer_lock);
    return w;
}
static unsigned char *download_writer_buffer(download_writer_t *w) {
    long long began=download_nanos(CLOCK_MONOTONIC);
    pthread_mutex_lock(&w->lock);
    while(w->count==DOWNLOAD_BLOCKS && !w->aborted)
        pthread_cond_wait(&w->room,&w->lock);
    unsigned char *buffer=w->aborted?NULL:w->blocks[w->tail];
    pthread_mutex_unlock(&w->lock);
    w->wait_ns+=download_nanos(CLOCK_MONOTONIC)-began;
    return buffer;
}
static bool download_writer_commit(download_writer_t *w,size_t length) {
    pthread_mutex_lock(&w->lock);
    bool ok=!w->aborted;
    if(ok) {
        w->lengths[w->tail]=length;w->tail=(w->tail+1)%DOWNLOAD_BLOCKS;
        ++w->count;w->queued_bytes+=(long long)length;
        pthread_cond_signal(&w->ready);
    }
    pthread_mutex_unlock(&w->lock);return ok;
}
static bool download_writer_finish(download_writer_t *w,bool keep,
    long long *write_ns,long long *cpu_ns,long long *wait_ns,bool *invalid_flac) {
    // Detach before joining/freeing: cancellation holds transfer_lock before
    // touching the writer, and must never see a pointer after it is freed.
    pthread_mutex_lock(&transfer_lock);active_writer=NULL;pthread_mutex_unlock(&transfer_lock);
    pthread_mutex_lock(&w->lock);
    w->finished=true;if(!keep)w->aborted=true;
    pthread_cond_broadcast(&w->ready);pthread_cond_broadcast(&w->room);
    pthread_mutex_unlock(&w->lock);
    pthread_join(w->thread,NULL);
    bool ok=!w->failed;
    *write_ns=w->write_ns;*cpu_ns=w->cpu_ns;*wait_ns=w->wait_ns;
    *invalid_flac=w->invalid_flac;
    pthread_cond_destroy(&w->room);pthread_cond_destroy(&w->ready);
    pthread_mutex_destroy(&w->lock);free(w);return ok;
}
typedef enum {
    DOWNLOAD_NO_RETRY,
    DOWNLOAD_RETRY_CORRUPT_FLAC,
    DOWNLOAD_RETRY_INTERRUPTED_FLAC,
} download_retry_t;

static const char *flac_integrity_error(void) {
    const char *key = "navidrome_download_failed_flac_integrity_check";
    const char *message = tr(key);
    // An SD-card developer executable can run against older firmware catalogs.
    return strcmp(message, key) ? message : "Downloaded FLAC was corrupted. Try again.";
}

static bool download_attempt(subsonic_client_t *c,const char *params,const char *path,
                             long long allowance,long long reserve,const atomic_bool *cancel,
                             int read_limit,download_retry_t *retry) {
    *retry = DOWNLOAD_NO_RETRY;
    char form[4096], url[640];
    if (!auth_form(c, params, form, sizeof(form))) return false;
    snprintf(url, sizeof(url), "%s/rest/download.view", c->base_url);
    long long began=download_millis();
    long long cpu_began=download_nanos(CLOCK_THREAD_CPUTIME_ID);
    long long process_began=download_nanos(CLOCK_PROCESS_CPUTIME_ID);
    long long receive_ns=0,write_ns=0,space_ns=0,writer_cpu_ns=0,queue_wait_ns=0;
    unsigned reads=0;
	http_stream_t stream;
	int tcp_mss = 0;
#ifndef HOST_BUILD
	// Smaller segments avoided FLAC corruption on the R1's Wi-Fi path in testing.
	if (!strcmp(sysinfo_device_name(), "HiBy R1")) {
		tcp_mss = 1200;
	}
#endif
	if (!http_stream_post_open_with_mss(&stream, url, form, 15, tcp_mss)) {
		note_server(c,false);
		transfer_close_stream(&stream);
		return fail(c, tr("navidrome_cannot_download_the_song_check_access_and_use_the_final_server_url"));
	}
	note_server(c,true);
    long long connected_at=download_millis();
	pthread_mutex_lock(&transfer_lock);
	active_stream = &stream;
	bool cancelled = transfer_cancelled;
	pthread_mutex_unlock(&transfer_lock);
	// API failures can be HTTP 200. Never hand a JSON/XML/HTML error to a decoder.
    bool flac_type = !strncasecmp(stream.content_type, "audio/flac", 10) ||
                     !strncasecmp(stream.content_type, "audio/x-flac", 12) ||
                     !strncasecmp(stream.content_type, "application/flac", 16);
	bool audio = flac_type || !strncasecmp(stream.content_type, "audio/", 6) ||
		!strncasecmp(stream.content_type, "application/ogg", 15) ||
		!strncasecmp(stream.content_type, "application/octet-stream", 24);
 long long budget=allowance;
 if(cancel && atomic_load(cancel)){transfer_close_stream(&stream);return fail(c,tr("navidrome_download_interrupted"));}
 char parent[600];snprintf(parent,sizeof(parent),"%s",path);
 char *slash=strrchr(parent,'/');if(slash)*slash=0;else strcpy(parent,".");
 struct statvfs space;
 if(reserve>0){
  long long phase=download_nanos(CLOCK_MONOTONIC);
  int checked=statvfs(parent,&space);space_ns+=download_nanos(CLOCK_MONOTONIC)-phase;
  if(checked!=0){transfer_close_stream(&stream);return fail(c,tr("navidrome_cannot_check_free_storage"));}
  long long available=(long long)space.f_bavail*(long long)space.f_frsize-reserve;
  if(available<budget)budget=available;
 }
 const long long max_bytes=budget;
 if(max_bytes<=0){transfer_close_stream(&stream);return fail(c,tr("navidrome_offline_storage_limit_or_free_space_reserve_reached"));}
	if (cancelled || !audio || stream.content_length64 < 0 || stream.content_length64 > max_bytes) {
		transfer_close_stream(&stream);
		return fail(c, tr("navidrome_song_exceeds_the_download_storage_limit_or_the_server_returned_an"));
	}
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0) { transfer_close_stream(&stream); return fail(c, tr("navidrome_cannot_create_the_song_cache_file")); }
	FILE *file = fdopen(fd, "wb");
	if (!file) { close(fd); unlink(path); transfer_close_stream(&stream); return fail(c, tr("navidrome_cannot_open_the_song_cache_file")); }
    setvbuf(file,NULL,_IOFBF,DOWNLOAD_BLOCK);
    size_t path_len = strlen(path);
    bool expect_flac = flac_type ||
                       (path_len >= 10 && !strcasecmp(path + path_len - 10, ".flac.part")) ||
                       (path_len >= 5 && !strcasecmp(path + path_len - 5, ".flac"));
    download_writer_t *writer=download_writer_start(file,&stream,expect_flac);
    if(!writer) {
        fclose(file);unlink(path);transfer_close_stream(&stream);
        return fail(c,tr("navidrome_not_enough_memory_for_the_request"));
    }
    unsigned char *buffer=NULL;
    size_t filled=0;
    long long next_space_check=1024*1024;
    long long total=0;
    bool ok=true, stream_interrupted=false;
    for(;;) {
        if(stream.content_length64 && total==stream.content_length64)break;
        pthread_mutex_lock(&transfer_lock);cancelled=transfer_cancelled;pthread_mutex_unlock(&transfer_lock);
        if(cancel && atomic_load(cancel))cancelled=true;
        if(cancelled){ok=false;break;}
        if(reserve>0 && total>=next_space_check) {
            long long pending=download_writer_pending(writer);
            long long phase=download_nanos(CLOCK_MONOTONIC);
            int checked=statvfs(parent,&space);space_ns+=download_nanos(CLOCK_MONOTONIC)-phase;
            if(checked!=0 || (long long)space.f_bavail*(long long)space.f_frsize<
                reserve+pending+DOWNLOAD_BLOCK){ok=false;break;}
            next_space_check=total>LLONG_MAX-1024*1024?LLONG_MAX:total+1024*1024;
        }
        if(!buffer) {
            buffer=download_writer_buffer(writer);
            if(!buffer){ok=false;break;}
        }
        long long phase=download_nanos(CLOCK_MONOTONIC);
        int want=DOWNLOAD_BLOCK-(int)filled;
        int n=http_stream_read(&stream,buffer+filled,want<read_limit?want:read_limit);
        receive_ns+=download_nanos(CLOCK_MONOTONIC)-phase;++reads;
        if(n<=0) {
            pthread_mutex_lock(&transfer_lock);cancelled=transfer_cancelled;pthread_mutex_unlock(&transfer_lock);
            if(cancel && atomic_load(cancel))cancelled=true;
            stream_interrupted=!cancelled && !download_writer_failed(writer) &&
                               (n<0 || (stream.content_length64 && total!=stream.content_length64));
            if(stream_interrupted)note_server(c,false);
            if(n<0)ok=false;
            break;
        }
        if(total>max_bytes-n || (stream.content_length64 && n>stream.content_length64-total)){
            ok=false;break;
        }
        total+=n;filled+=(size_t)n;
        if(filled==DOWNLOAD_BLOCK || (stream.content_length64 && total==stream.content_length64)) {
            if(!download_writer_commit(writer,filled)){ok=false;break;}
            buffer=NULL;filled=0;
        }
    }
    if(!total || (stream.content_length64 && total!=stream.content_length64))ok=false;
    if(ok && filled && !download_writer_commit(writer,filled))ok=false;
    bool invalid_flac;
    if(!download_writer_finish(writer,ok,&write_ns,&writer_cpu_ns,&queue_wait_ns,&invalid_flac))ok=false;
    pthread_mutex_lock(&transfer_lock);
    cancelled=transfer_cancelled || (cancel && atomic_load(cancel));
    pthread_mutex_unlock(&transfer_lock);
    long long expected_bytes=stream.content_length64;
    transfer_close_stream(&stream);
    if (!ok || cancelled) {
        unlink(path);
        if(cancelled)return fail(c,tr("navidrome_download_interrupted"));
        if(stream_interrupted){
            fprintf(stderr,"Navidrome download: response interrupted after %lld of %lld bytes\n",
                    total,expected_bytes);
            if(expect_flac){
                *retry=DOWNLOAD_RETRY_INTERRUPTED_FLAC;
                return fail(c,tr("navidrome_download_interrupted"));
            }
        }
        if(invalid_flac){
            *retry=DOWNLOAD_RETRY_CORRUPT_FLAC;
            return fail(c,flac_integrity_error());
        }
        return fail(c,tr("navidrome_song_download_was_interrupted_or_storage_is_full_try_again"));
    }
    long long elapsed=download_millis()-began;
    fprintf(stderr,"Navidrome download: %lld bytes, %lld ms (%lld KiB/s), connection %lld ms\n",
        total,elapsed,(long long)total*1000/(elapsed>0?elapsed:1)/1024,connected_at-began);
    long long cpu_end=download_nanos(CLOCK_THREAD_CPUTIME_ID);
    long long process_end=download_nanos(CLOCK_PROCESS_CPUTIME_ID);
    fprintf(stderr,"Navidrome transfer timing: receive %lld ms, write %lld ms, space checks %lld ms, "
        "queue wait %lld ms, download CPU %lld ms, player CPU %lld ms, %u reads (average %lld bytes)\n",
        receive_ns/1000000,write_ns/1000000,space_ns/1000000,queue_wait_ns/1000000,
        cpu_began>=0 && cpu_end>=0 && writer_cpu_ns>=0?(cpu_end-cpu_began+writer_cpu_ns)/1000000:-1,
        process_began>=0 && process_end>=0?(process_end-process_began)/1000000:-1,
        reads,reads?total/reads:0);
	return true;
}

bool subsonic_download_limited(subsonic_client_t *c,const char *id,const char *path,
 long long allowance,long long reserve,const atomic_bool *cancel) {
    c->download_failed_integrity=false;
	if (!id || !*id || strlen(id) >= 128 || !path || !*path)
		return fail(c, tr("navidrome_invalid_song_download_parameters"));
	char encoded[384], params[400];
	http_url_encode(id, encoded, sizeof(encoded));
	snprintf(params, sizeof(params), "&id=%s", encoded);
	pthread_mutex_lock(&transfer_lock);
	if (transfer_busy) {
		pthread_mutex_unlock(&transfer_lock);
		return fail(c, tr("navidrome_another_song_download_is_still_running"));
	}
	transfer_busy = true;
	transfer_cancelled = false;
	pthread_mutex_unlock(&transfer_lock);
    wifi_bulk_transfer_begin();

    bool ok = false;
    download_retry_t retry = DOWNLOAD_NO_RETRY;
    int read_limit = DOWNLOAD_BLOCK;
    for (int attempt = 0; attempt < 3; ++attempt) {
        pthread_mutex_lock(&transfer_lock);
        bool cancelled = transfer_cancelled;
        pthread_mutex_unlock(&transfer_lock);
        if (cancelled || (cancel && atomic_load(cancel))) {
            retry = DOWNLOAD_NO_RETRY;
            fail(c, tr("navidrome_download_interrupted"));
            break;
        }
        ok = download_attempt(c, params, path, allowance, reserve, cancel, read_limit, &retry);
        if (ok || retry == DOWNLOAD_NO_RETRY) break;
        // Change the socket read pattern after a checksum failure. Clean
        // transfers still use the normal 64 KiB download buffer.
        if (retry == DOWNLOAD_RETRY_CORRUPT_FLAC) read_limit = 4096;
        fprintf(stderr, "Navidrome download: %s (attempt %d/3)\n",
                retry == DOWNLOAD_RETRY_CORRUPT_FLAC ? "FLAC integrity check failed" : "FLAC transfer interrupted",
                attempt + 1);
    }

    c->download_failed_integrity = !ok && retry == DOWNLOAD_RETRY_CORRUPT_FLAC;
    pthread_mutex_lock(&transfer_lock);
    transfer_busy = false;
    pthread_mutex_unlock(&transfer_lock);
    wifi_bulk_transfer_end();
    return ok;
}

void subsonic_clean_text(char *text){
 if(!text)return;
 for(char *p=text;*p;++p)if((unsigned char)*p<0x20 || (unsigned char)*p==0x7f)*p=' ';
 size_t length=strlen(text);while(length && text[length-1]==' ')text[--length]=0;
 size_t lead=0;while(text[lead]==' ')++lead;if(lead)memmove(text,text+lead,length-lead+1);
}
void subsonic_song_normalize(subsonic_song_t *song){
 subsonic_clean_text(song->title);subsonic_clean_text(song->artist);
 subsonic_clean_text(song->album_artist);subsonic_clean_text(song->album);subsonic_clean_text(song->genre);
}

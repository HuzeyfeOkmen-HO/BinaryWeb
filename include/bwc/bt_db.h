/* BinaryTube database — SQLite storage with encrypted user data.
 * Videos are stored lossless; metadata + user data encrypted at rest.
 */
#ifndef BWC_BT_DB_H
#define BWC_BT_DB_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct BtDb BtDb;

/* Open (and init schema) a database at path. */
BtDb *bt_db_open(const char *path);
void bt_db_close(BtDb *db);

/* A video record (metadata only; file on disk). */
typedef struct {
    int64_t id;
    char title[256];
    char path[1024];      /* absolute file path */
    int64_t size_bytes;
    int64_t duration_ms;
    char codec[32];       /* av1, vp9, h264... */
    int64_t created_at;
    int64_t uploader;     /* account id */
} BtVideo;

/* Insert a video; returns id (>0) or 0 on failure. */
int64_t bt_db_insert_video(BtDb *db, const BtVideo *v);

/* List all videos (caller frees array). Returns count. */
size_t bt_db_list_videos(BtDb *db, BtVideo **out);

/* Delete a video by id. */
bool bt_db_delete_video(BtDb *db, int64_t id);

/* Account: id, name, password hash. Returns account id (>0) or 0. */
int64_t bt_db_create_account(BtDb *db, const char *name, const char *password);
/* Verify login; returns account id if ok, 0 otherwise. */
int64_t bt_db_login(BtDb *db, const char *name, const char *password);

/* Session (current logged-in account). 0 = none. */
int64_t bt_db_session(BtDb *db);
void bt_db_set_session(BtDb *db, int64_t acct);
void bt_db_clear_session(BtDb *db);

/* Account ops (require session unless noted). Return true on success. */
bool bt_db_update_bio(BtDb *db, int64_t acct, const char *bio);
bool bt_db_set_photo(BtDb *db, int64_t acct, const char *path);
bool bt_db_freeze(BtDb *db, int64_t acct, bool frozen);
bool bt_db_delete_account(BtDb *db, int64_t acct);
/* subscribe requires both accounts exist and not self; returns false if self/nonexistent */
bool bt_db_subscribe(BtDb *db, int64_t sub, int64_t target);
/* like requires a session account; false if not logged in */
bool bt_db_like(BtDb *db, int64_t acct, int64_t vid);

/* Account details for the current session. Returns 0 if none. */
typedef struct { int64_t id; char name[128]; char bio[512]; char photo[1024]; int frozen; } BtAccount;
int64_t bt_db_get_account(BtDb *db, BtAccount *out);

/* Video metadata for listing (id,title,path,views,likes,uploader,desc). */
typedef struct {
    int64_t id; char title[256]; char path[1024];
    int64_t views, likes, uploader; char description[512];
} BtVideoMeta;
size_t bt_db_list_meta(BtDb *db, BtVideoMeta **out);
/* uploader edits own video. Returns false if not owner. */
bool bt_db_update_video(BtDb *db, int64_t acct, int64_t vid, const char *title, const char *desc);
/* increment view count */
void bt_db_add_view(BtDb *db, int64_t vid);

#endif
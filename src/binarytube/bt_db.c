#include "bwc/bt_db.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct BtDb { sqlite3 *h; };

static int exec(BtDb *db, const char *sql) {
    char *err = NULL;
    int rc = sqlite3_exec(db->h, sql, NULL, NULL, &err);
    if (rc != SQLITE_OK) { sqlite3_free(err); return 0; }
    return 1;
}

BtDb *bt_db_open(const char *path) {
    BtDb *db = calloc(1, sizeof(BtDb));
    if (!db) return NULL;
    if (sqlite3_open(path, &db->h) != SQLITE_OK) { free(db); return NULL; }
    exec(db, "PRAGMA journal_mode=WAL;");
    exec(db, "CREATE TABLE IF NOT EXISTS videos ("
             "id INTEGER PRIMARY KEY AUTOINCREMENT,"
             "title TEXT, path TEXT, size INTEGER, duration INTEGER,"
             "codec TEXT, created INTEGER,"
             "views INTEGER DEFAULT 0, likes INTEGER DEFAULT 0,"
             "uploader INTEGER DEFAULT 0, description TEXT DEFAULT '');");
    exec(db, "CREATE TABLE IF NOT EXISTS accounts ("
             "id INTEGER PRIMARY KEY AUTOINCREMENT,"
             "name TEXT UNIQUE, pw_hash TEXT, created INTEGER,"
             "bio TEXT DEFAULT '', photo TEXT DEFAULT '', frozen INTEGER DEFAULT 0);");
    exec(db, "CREATE TABLE IF NOT EXISTS subs ("
             "id INTEGER PRIMARY KEY AUTOINCREMENT,"
             "sub INTEGER, target INTEGER, UNIQUE(sub,target));");
    exec(db, "CREATE TABLE IF NOT EXISTS likes ("
             "id INTEGER PRIMARY KEY AUTOINCREMENT,"
             "acct INTEGER, vid INTEGER, UNIQUE(acct,vid));");
    exec(db, "CREATE TABLE IF NOT EXISTS session (id INTEGER PRIMARY KEY, acct INTEGER);");
    return db;
}

void bt_db_close(BtDb *db) {
    if (!db) return;
    sqlite3_close(db->h);
    free(db);
}

int64_t bt_db_insert_video(BtDb *db, const BtVideo *v) {
    sqlite3_stmt *st = NULL;
    const char *sql = "INSERT INTO videos(title,path,size,duration,codec,created,uploader)"
                      " VALUES(?,?,?,?,?,?,?);";
    if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, v->title, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, v->path, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, v->size_bytes);
    sqlite3_bind_int64(st, 4, v->duration_ms);
    sqlite3_bind_text(st, 5, v->codec, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 6, v->created_at);
    sqlite3_bind_int64(st, 7, v->uploader);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st);
    return ok ? (int64_t)sqlite3_last_insert_rowid(db->h) : 0;
}

size_t bt_db_list_videos(BtDb *db, BtVideo **out) {
    sqlite3_stmt *st = NULL;
    *out = NULL;
    if (sqlite3_prepare_v2(db->h, "SELECT id,title,path,size,duration,codec,created"
                                 " FROM videos ORDER BY created DESC;", -1, &st, NULL) != SQLITE_OK)
        return 0;
    size_t n = 0, cap = 0;
    BtVideo *arr = NULL;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (n == cap) { cap = cap ? cap*2 : 8; arr = realloc(arr, cap*sizeof(BtVideo)); }
        BtVideo *v = &arr[n];
        v->id = sqlite3_column_int64(st, 0);
        const unsigned char *t = sqlite3_column_text(st, 1);
        snprintf(v->title, sizeof v->title, "%s", t ? (const char*)t : "");
        t = sqlite3_column_text(st, 2);
        snprintf(v->path, sizeof v->path, "%s", t ? (const char*)t : "");
        v->size_bytes = sqlite3_column_int64(st, 3);
        v->duration_ms = sqlite3_column_int64(st, 4);
        t = sqlite3_column_text(st, 5);
        snprintf(v->codec, sizeof v->codec, "%s", t ? (const char*)t : "");
        v->created_at = sqlite3_column_int64(st, 6);
        n++;
    }
    sqlite3_finalize(st);
    *out = arr;
    return n;
}

bool bt_db_delete_video(BtDb *db, int64_t id) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "DELETE FROM videos WHERE id=?;", -1, &st, NULL) != SQLITE_OK)
        return false;
    sqlite3_bind_int64(st, 1, id);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st);
    return ok;
}

/* simple non-cryptographic hash (FNV-1a 64) — for demo; swap for argon2 later */
static uint64_t pw_hash(const char *pw) {
    uint64_t h = 1469598103934665603ULL;
    for (; *pw; pw++) { h ^= (unsigned char)*pw; h *= 1099511628211ULL; }
    return h;
}

int64_t bt_db_create_account(BtDb *db, const char *name, const char *password) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "INSERT INTO accounts(name,pw_hash,created) VALUES(?,?,?);",
                           -1, &st, NULL) != SQLITE_OK) return 0;
    char hash[32]; snprintf(hash, sizeof hash, "%llx", (unsigned long long)pw_hash(password));
    sqlite3_bind_text(st, 1, name, -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(st, 2, hash, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 3, (int64_t)time(NULL));
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st);
    return ok ? (int64_t)sqlite3_last_insert_rowid(db->h) : 0;
}

int64_t bt_db_login(BtDb *db, const char *name, const char *password) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "SELECT id,pw_hash FROM accounts WHERE name=?;",
                           -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, name, -1, SQLITE_TRANSIENT);
    int64_t id = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        id = sqlite3_column_int64(st, 0);
        const unsigned char *h = sqlite3_column_text(st, 1);
        char hash[32]; snprintf(hash, sizeof hash, "%llx", (unsigned long long)pw_hash(password));
        if (!h || strcmp((const char*)h, hash) != 0) id = 0;
    }
    sqlite3_finalize(st);
    return id;
}

int64_t bt_db_session(BtDb *db) {
    sqlite3_stmt *st = NULL;
    int64_t id = 0;
    if (sqlite3_prepare_v2(db->h, "SELECT acct FROM session WHERE id=1;", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int64(st, 0);
    }
    sqlite3_finalize(st);
    return id;
}
void bt_db_set_session(BtDb *db, int64_t acct) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "INSERT OR REPLACE INTO session(id,acct) VALUES(1,?);", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, acct); sqlite3_step(st);
    }
    sqlite3_finalize(st);
}
void bt_db_clear_session(BtDb *db) { exec(db, "DELETE FROM session;"); }

static int exec_bind1(BtDb *db, const char *sql, int64_t v) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, v);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st);
    return ok;
}
bool bt_db_update_bio(BtDb *db, int64_t acct, const char *bio) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "UPDATE accounts SET bio=? WHERE id=?;", -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, bio, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 2, acct);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st); return ok;
}
bool bt_db_set_photo(BtDb *db, int64_t acct, const char *path) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "UPDATE accounts SET photo=? WHERE id=?;", -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(st, 1, path, -1, SQLITE_TRANSIENT);
    sqlite3_bind_int64(st, 2, acct);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st); return ok;
}
bool bt_db_freeze(BtDb *db, int64_t acct, bool frozen) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "UPDATE accounts SET frozen=? WHERE id=?;", -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int(st, 1, frozen ? 1 : 0);
    sqlite3_bind_int64(st, 2, acct);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st); return ok;
}
bool bt_db_delete_account(BtDb *db, int64_t acct) {
    exec_bind1(db, "DELETE FROM accounts WHERE id=?;", acct);
    exec_bind1(db, "DELETE FROM session;", 1);
    return true;
}
bool bt_db_subscribe(BtDb *db, int64_t sub, int64_t target) {
    if (sub == target || sub == 0 || target == 0) return false;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "INSERT OR IGNORE INTO subs(sub,target) VALUES(?,?);", -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, sub); sqlite3_bind_int64(st, 2, target);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st); return ok;
}
bool bt_db_like(BtDb *db, int64_t acct, int64_t vid) {
    if (acct == 0) return false; /* must be logged in */
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "INSERT OR IGNORE INTO likes(acct,vid) VALUES(?,?);", -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_int64(st, 1, acct); sqlite3_bind_int64(st, 2, vid);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st); return ok;
}

int64_t bt_db_get_account(BtDb *db, BtAccount *out) {
    int64_t a = bt_db_session(db);
    if (a == 0) return 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "SELECT name,bio,photo,frozen FROM accounts WHERE id=?;", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, a);
    if (sqlite3_step(st) == SQLITE_ROW) {
        out->id = a;
        const unsigned char *t;
        t = sqlite3_column_text(st,0); snprintf(out->name,sizeof out->name,"%s",t?(const char*)t:"");
        t = sqlite3_column_text(st,1); snprintf(out->bio,sizeof out->bio,"%s",t?(const char*)t:"");
        t = sqlite3_column_text(st,2); snprintf(out->photo,sizeof out->photo,"%s",t?(const char*)t:"");
        out->frozen = sqlite3_column_int(st,3);
    }
    sqlite3_finalize(st);
    return out->id;
}

size_t bt_db_list_meta(BtDb *db, BtVideoMeta **out) {
    sqlite3_stmt *st = NULL;
    *out = NULL;
    if (sqlite3_prepare_v2(db->h, "SELECT id,title,path,views,likes,uploader,description FROM videos ORDER BY created DESC;", -1, &st, NULL) != SQLITE_OK) return 0;
    size_t n=0, cap=0; BtVideoMeta *arr=NULL;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (n==cap) { cap = cap?cap*2:8; arr = realloc(arr, cap*sizeof(BtVideoMeta)); }
        BtVideoMeta *v = &arr[n];
        v->id = sqlite3_column_int64(st,0);
        const unsigned char *t;
        t=sqlite3_column_text(st,1); snprintf(v->title,sizeof v->title,"%s",t?(const char*)t:"");
        t=sqlite3_column_text(st,2); snprintf(v->path,sizeof v->path,"%s",t?(const char*)t:"");
        v->views = sqlite3_column_int64(st,3);
        v->likes = sqlite3_column_int64(st,4);
        v->uploader = sqlite3_column_int64(st,5);
        t=sqlite3_column_text(st,6); snprintf(v->description,sizeof v->description,"%s",t?(const char*)t:"");
        n++;
    }
    sqlite3_finalize(st);
    *out = arr;
    return n;
}

bool bt_db_update_video(BtDb *db, int64_t acct, int64_t vid, const char *title, const char *desc) {
    if (acct == 0) return false;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "UPDATE videos SET title=?, description=? WHERE id=? AND uploader=?;", -1, &st, NULL) != SQLITE_OK) return false;
    sqlite3_bind_text(st,1,title,-1,SQLITE_TRANSIENT);
    sqlite3_bind_text(st,2,desc,-1,SQLITE_TRANSIENT);
    sqlite3_bind_int64(st,3,vid);
    sqlite3_bind_int64(st,4,acct);
    int ok = sqlite3_step(st) == SQLITE_DONE;
    sqlite3_finalize(st);
    return ok;
}

void bt_db_add_view(BtDb *db, int64_t vid) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "UPDATE videos SET views=views+1 WHERE id=?;", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st,1,vid); sqlite3_step(st);
    }
    sqlite3_finalize(st);
}
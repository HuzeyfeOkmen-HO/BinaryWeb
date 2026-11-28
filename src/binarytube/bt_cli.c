#include "bwc/bt_db.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *DB_PATH = "/home/huzeyfe/İndirilenler/binarytube.db";

static int cmd_add(const char *path) {
    BtDb *db = bt_db_open(DB_PATH);
    if (!db) { fprintf(stderr, "db open failed\n"); return 1; }
    BtVideo v = {0};
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    snprintf(v.title, sizeof v.title, "%s", base);
    snprintf(v.path, sizeof v.path, "%s", path);
    v.created_at = (int64_t)time(NULL);
    /* set uploader = current session (0 if not logged in) */
    extern int64_t bt_db_session(BtDb*);
    v.uploader = bt_db_session(db);
    int64_t id = bt_db_insert_video(db, &v);
    bt_db_close(db);
    printf("%lld\n", (long long)id);
    return id > 0 ? 0 : 1;
}

static int cmd_list(void) {
    BtDb *db = bt_db_open(DB_PATH);
    if (!db) { fprintf(stderr, "db open failed\n"); return 1; }
    BtVideo *list = NULL;
    size_t n = bt_db_list_videos(db, &list);
    for (size_t i = 0; i < n; i++)
        printf("%s\t%s\n", list[i].title, list[i].path);
    free(list);
    bt_db_close(db);
    return 0;
}

static int cmd_register(const char *name, const char *pw) {
    BtDb *db = bt_db_open(DB_PATH);
    if (!db) return 1;
    int64_t id = bt_db_create_account(db, name, pw);
    if (id > 0) bt_db_set_session(db, id);  /* auto-login after register */
    bt_db_close(db);
    if (id > 0) { printf("account created: %lld\n", (long long)id); return 0; }
    fprintf(stderr, "register failed (name taken?)\n"); return 1;
}
static int cmd_login(const char *name, const char *pw) {
    BtDb *db = bt_db_open(DB_PATH);
    if (!db) return 1;
    int64_t id = bt_db_login(db, name, pw);
    if (id > 0) bt_db_set_session(db, id);
    bt_db_close(db);
    if (id > 0) { printf("login ok: %lld\n", (long long)id); return 0; }
    fprintf(stderr, "login failed\n"); return 1;
}
static int cmd_info(void) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    BtAccount a; memset(&a, 0, sizeof a);
    int64_t id = bt_db_get_account(db, &a);
    bt_db_close(db);
    if (id == 0) { printf("0\n"); return 0; }
    printf("%lld\t%s\t%s\t%s\t%d\n", (long long)a.id, a.name, a.bio, a.photo, a.frozen);
    return 0;
}
static int cmd_logout(void) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    bt_db_clear_session(db); bt_db_close(db); return 0;
}
static int cmd_whoami(void) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    int64_t id = bt_db_session(db); bt_db_close(db);
    printf("%lld\n", (long long)id); return 0;
}
static int cmd_bio(const char *bio) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    int64_t a = bt_db_session(db);
    bool ok = a && bt_db_update_bio(db, a, bio);
    bt_db_close(db); return ok ? 0 : 1;
}
static int cmd_freeze(int frozen) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    int64_t a = bt_db_session(db);
    bool ok = a && bt_db_freeze(db, a, frozen != 0);
    bt_db_close(db); return ok ? 0 : 1;
}
static int cmd_delete(void) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    int64_t a = bt_db_session(db);
    bool ok = a && bt_db_delete_account(db, a);
    bt_db_close(db); return ok ? 0 : 1;
}
static int cmd_sub(int64_t target) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    int64_t a = bt_db_session(db);
    bool ok = a && bt_db_subscribe(db, a, target);
    bt_db_close(db); return ok ? 0 : 1;
}
static int cmd_vlist(void) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    BtVideoMeta *m = NULL;
    size_t n = bt_db_list_meta(db, &m);
    for (size_t i = 0; i < n; i++)
        printf("%lld\t%s\t%lld\t%lld\t%lld\t%s\n",
            (long long)m[i].id, m[i].title, (long long)m[i].views,
            (long long)m[i].likes, (long long)m[i].uploader, m[i].description);
    free(m); bt_db_close(db); return 0;
}
static int cmd_vupdate(int64_t vid, const char *title, const char *desc) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    int64_t a = bt_db_session(db);
    bool ok = bt_db_update_video(db, a, vid, title, desc);
    bt_db_close(db);
    if (ok) { printf("updated\n"); return 0; }
    fprintf(stderr, "update failed (not owner?)\n"); return 1;
}
static int cmd_view(int64_t vid) {
    BtDb *db = bt_db_open(DB_PATH); if (!db) return 1;
    bt_db_add_view(db, vid); bt_db_close(db); return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: bt add <path>|list|register <name> <pw>|login <name> <pw>\n"); return 2; }
    if (!strcmp(argv[1], "add") && argc >= 3) return cmd_add(argv[2]);
    if (!strcmp(argv[1], "list")) return cmd_list();
    if (!strcmp(argv[1], "register") && argc >= 4) return cmd_register(argv[2], argv[3]);
    if (!strcmp(argv[1], "login") && argc >= 4) return cmd_login(argv[2], argv[3]);
    if (!strcmp(argv[1], "whoami")) return cmd_whoami();
    if (!strcmp(argv[1], "info")) return cmd_info();
    if (!strcmp(argv[1], "logout")) return cmd_logout();
    if (!strcmp(argv[1], "bio") && argc >= 3) return cmd_bio(argv[2]);
    if (!strcmp(argv[1], "freeze") && argc >= 3) return cmd_freeze(atoi(argv[2]));
    if (!strcmp(argv[1], "delete")) return cmd_delete();
    if (!strcmp(argv[1], "sub") && argc >= 3) return cmd_sub(atoll(argv[2]));
    if (!strcmp(argv[1], "vlist")) return cmd_vlist();
    if (!strcmp(argv[1], "vupdate") && argc >= 5) return cmd_vupdate(atoll(argv[2]), argv[3], argv[4]);
    if (!strcmp(argv[1], "view") && argc >= 3) return cmd_view(atoll(argv[2]));
    fprintf(stderr, "unknown command\n");
    return 2;
}
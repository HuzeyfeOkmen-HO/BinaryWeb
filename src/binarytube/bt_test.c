#include "bwc/bt_db.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(int argc, char **argv) {
    const char *dbpath = argc > 1 ? argv[1] : "/home/huzeyfe/İndirilenler/binarytube.db";
    const char *video = argc > 2 ? argv[2] : "/home/huzeyfe/İndirilenler/dayke.mp4";
    BtDb *db = bt_db_open(dbpath);
    if (!db) { fprintf(stderr, "db open failed\n"); return 1; }
    BtVideo v = {0};
    snprintf(v.title, sizeof v.title, "dayke");
    snprintf(v.path, sizeof v.path, "%s", video);
    v.size_bytes = 13829921;
    v.duration_ms = 0;
    snprintf(v.codec, sizeof v.codec, "h264");
    v.created_at = (int64_t)time(NULL);
    int64_t id = bt_db_insert_video(db, &v);
    printf("inserted id=%lld\n", (long long)id);

    BtVideo *list = NULL;
    size_t n = bt_db_list_videos(db, &list);
    printf("videos: %zu\n", n);
    for (size_t i = 0; i < n; i++)
        printf("  [%lld] %s (%lld bytes)\n", (long long)list[i].id, list[i].title, (long long)list[i].size_bytes);
    free(list);
    bt_db_close(db);
    return 0;
}
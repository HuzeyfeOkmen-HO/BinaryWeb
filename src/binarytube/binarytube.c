#include "bwc/binarytube.h"
#include "bwc/util.h"
#include <mpv/client.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/stat.h>
#include <dirent.h>

#define BINARYTUBE_VERSION "0.3.0"
#define BINARYTUBE_VIDEO_DIR "/tmp/binarytube/videos"

struct BinaryTube {
    mpv_handle *mpv;
    BinaryTubeConfig config;
    char *video_path;
    bool playing;
};

static bool binarytube_mkdir_p(const char *path, mode_t mode) {
    char *p = strdup(path);
    if (!p) return false;
    char *q = p;
    if (*q == '/') q++;
    while (*q) {
        if (*q == '/') { *q = '\0'; if (strlen(p) && mkdir(p, mode) && errno != EEXIST) { free(p); return false; } *q = '/'; }
        q++;
    }
    if (strlen(p) && mkdir(p, mode) && errno != EEXIST) { free(p); return false; }
    free(p);
    return true;
}

static bool binarytube_ensure_dirs(void) { return binarytube_mkdir_p(BINARYTUBE_VIDEO_DIR, 0700); }

static char *binarytube_list_videos(void) {
    DIR *dir = opendir(BINARYTUBE_VIDEO_DIR);
    if (!dir) return strdup("[]");
    struct dirent *e;
    char *json = malloc(8192);
    if (!json) { closedir(dir); return strdup("[]"); }
    strcpy(json, "[");
    bool first = true;
    while ((e = readdir(dir))) {
        if (e->d_type != DT_REG) continue;
        char fp[512]; snprintf(fp, sizeof fp, "%s/%s", BINARYTUBE_VIDEO_DIR, e->d_name);
        struct stat st; if (stat(fp, &st)) continue;
        char *id = strdup(e->d_name); char *dot = strrchr(id, '.'); if (dot) *dot = 0;
        char ej[1024];
        snprintf(ej, sizeof ej, "%s{\"id\":\"%s\",\"filename\":\"%s\",\"size\":%ld}", first ? "" : ",", id, e->d_name, st.st_size);
        free(id);
        if (strlen(json) + strlen(ej) + 2 >= 8192) break;
        strcat(json, ej); first = false;
    }
    strcat(json, "]"); closedir(dir); return json;
}

static bool binarytube_setup_mpv(BinaryTube *tube) {
    tube->mpv = mpv_create();
    if (!tube->mpv) return false;
    mpv_set_option_string(tube->mpv, "vo", "gpu-next");
    mpv_set_option_string(tube->mpv, "gpu-api", "vulkan");
    mpv_set_option_string(tube->mpv, "gpu-context", "wayland");
    mpv_set_option_string(tube->mpv, "audio-api", "pipewire");
    mpv_set_option_string(tube->mpv, "hwdec", "vulkan");
    mpv_set_option_string(tube->mpv, "profile", "gpu-hq");
    mpv_set_property_string(tube->mpv, "idle", "yes");
    if (mpv_initialize(tube->mpv) < 0) {
        mpv_destroy(tube->mpv);
        tube->mpv = mpv_create();
        if (!tube->mpv) return false;
        mpv_set_option_string(tube->mpv, "vo", "gpu-next");
        mpv_set_option_string(tube->mpv, "gpu-api", "auto");
        mpv_set_option_string(tube->mpv, "gpu-context", "auto");
        mpv_set_option_string(tube->mpv, "audio-api", "auto");
        mpv_set_property_string(tube->mpv, "idle", "yes");
        if (mpv_initialize(tube->mpv) < 0) { mpv_destroy(tube->mpv); tube->mpv = NULL; return false; }
    }
    return true;
}

BinaryTube *binarytube_create(const BinaryTubeConfig *config) {
    if (!binarytube_ensure_dirs()) return NULL;
    BinaryTube *tube = calloc(1, sizeof(BinaryTube));
    if (!tube) return NULL;
    if (config) tube->config = *config;
    else { tube->config.width = 1280; tube->config.height = 720; tube->config.fullscreen = false; tube->config.title = "BinaryTube"; tube->config.backends = BINARYTUBE_BACKEND_MPV | BINARYTUBE_BACKEND_VULKAN | BINARYTUBE_BACKEND_WAYLAND | BINARYTUBE_BACKEND_PIPEWIRE | BINARYTUBE_BACKEND_LIBPLACEBO; }
    if (!binarytube_setup_mpv(tube)) { free(tube); return NULL; }
    return tube;
}

void binarytube_destroy(BinaryTube *tube) {
    if (!tube) return;
    if (tube->video_path) { free(tube->video_path); }
    if (tube->mpv) mpv_terminate_destroy(tube->mpv);
    free(tube);
}

bool binarytube_load_video(BinaryTube *tube, const char *path_or_url) {
    if (!tube || !path_or_url) return false;
    if (tube->video_path) { free(tube->video_path); tube->video_path = NULL; }
    tube->video_path = strdup(path_or_url);
    if (!tube->video_path) return false;
    const char *args[] = {"loadfile", tube->video_path, NULL};
    if (mpv_command(tube->mpv, args) < 0) return false;
    tube->playing = true;
    return true;
}

bool binarytube_play(BinaryTube *tube) { if (!tube || !tube->mpv) return false; return mpv_set_property_string(tube->mpv, "pause", "no") >= 0; }
bool binarytube_pause(BinaryTube *tube) { if (!tube || !tube->mpv) return false; return mpv_set_property_string(tube->mpv, "pause", "yes") >= 0; }
bool binarytube_seek(BinaryTube *tube, double s) { if (!tube || !tube->mpv) return false; mpv_set_property(tube->mpv, "time-pos", MPV_FORMAT_DOUBLE, &s); return true; }
bool binarytube_set_volume(BinaryTube *tube, float v) { if (!tube || !tube->mpv) return false; double d = v; return mpv_set_property(tube->mpv, "volume", MPV_FORMAT_DOUBLE, &d) >= 0; }
bool binarytube_set_fullscreen(BinaryTube *tube, bool fs) { if (!tube || !tube->mpv) return false; int i = fs; return mpv_set_property(tube->mpv, "fullscreen", MPV_FORMAT_FLAG, &i) >= 0; }
bool binarytube_step(BinaryTube *tube) { if (!tube) return false; mpv_event *e = mpv_wait_event(tube->mpv, 0); while (e && e->event_id != MPV_EVENT_NONE) { if (e->event_id == MPV_EVENT_SHUTDOWN) return false; e = mpv_wait_event(tube->mpv, 0); } return true; }

bool binarytube_has_vulkan_support(void) { return true; }
bool binarytube_has_wayland_support(void) { return true; }
bool binarytube_has_pipewire_support(void) { return true; }
bool binarytube_has_mpv_support(void) { return true; }
bool binarytube_has_libplacebo_support(void) { return true; }
const char *binarytube_version(void) { return BINARYTUBE_VERSION; }
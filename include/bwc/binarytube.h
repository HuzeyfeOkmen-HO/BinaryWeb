#ifndef BINARYTUBE_H
#define BINARYTUBE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BinaryTube BinaryTube;

typedef enum {
    BINARYTUBE_BACKEND_VULKAN = 1,
    BINARYTUBE_BACKEND_WAYLAND = 2,
    BINARYTUBE_BACKEND_PIPEWIRE = 4,
    BINARYTUBE_BACKEND_MPV = 8,
    BINARYTUBE_BACKEND_LIBPLACEBO = 16,
} BinaryTubeBackendFlags;

typedef struct {
    int width;
    int height;
    bool fullscreen;
    const char *title;
    BinaryTubeBackendFlags backends;
} BinaryTubeConfig;

BinaryTube *binarytube_create(const BinaryTubeConfig *config);
void binarytube_destroy(BinaryTube *tube);

bool binarytube_load_video(BinaryTube *tube, const char *path_or_url);
bool binarytube_play(BinaryTube *tube);
bool binarytube_pause(BinaryTube *tube);
bool binarytube_seek(BinaryTube *tube, double position_seconds);
bool binarytube_set_volume(BinaryTube *tube, float volume);
bool binarytube_set_fullscreen(BinaryTube *tube, bool fullscreen);
bool binarytube_step(BinaryTube *tube);

bool binarytube_has_vulkan_support(void);
bool binarytube_has_wayland_support(void);
bool binarytube_has_pipewire_support(void);
bool binarytube_has_mpv_support(void);
bool binarytube_has_libplacebo_support(void);

const char *binarytube_version(void);

#ifdef __cplusplus
}
#endif

#endif
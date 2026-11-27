#include "bwc/binarytube.h"
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <signal.h>
#include <string.h>

static volatile bool g_running = true;

static void signal_handler(int sig) {
    (void)sig;
    g_running = false;
}

int main(int argc, char **argv) {
    signal(SIGINT, signal_handler);
    signal(SIGTERM, signal_handler);

    if (argc < 2) {
        fprintf(stderr, "Usage: %s <video_file_path>\n", argv[0]);
        return 1;
    }

    BinaryTubeConfig config = {
        .width = 1280,
        .height = 720,
        .fullscreen = false,
        .title = "BinaryTube",
.backends = BINARYTUBE_BACKEND_MPV | BINARYTUBE_BACKEND_VULKAN |
                   BINARYTUBE_BACKEND_WAYLAND | BINARYTUBE_BACKEND_PIPEWIRE |
                   BINARYTUBE_BACKEND_LIBPLACEBO,
    };

    BinaryTube *tube = binarytube_create(&config);
    if (!tube) {
        fprintf(stderr, "Failed to create BinaryTube\n");
        return 1;
    }

    if (!binarytube_load_video(tube, argv[1])) {
        fprintf(stderr, "Failed to load video: %s\n", argv[1]);
        binarytube_destroy(tube);
        return 1;
    }

    if (!binarytube_play(tube)) {
        fprintf(stderr, "Failed to play video\n");
        binarytube_destroy(tube);
        return 1;
    }

    printf("Playing: %s\n", argv[1]);
    printf("Press Ctrl+C to quit\n");

    while (g_running && binarytube_step(tube)) {
        usleep(100000);
    }

    binarytube_destroy(tube);
    return 0;
}
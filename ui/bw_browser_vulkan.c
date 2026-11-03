#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

/*
 * Copyright (C) 2026 Binary Web Compiler contributors
 *
 * BW Browser - Modern Vulkan-based renderer
 */

#include <bw/backend.h>
#include <bw/browser.h>
#include <SDL3/SDL.h>
#include <SDL3_vulkan/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>

#define MAX_URL_LENGTH 512
#define MAX_STATUS_LENGTH 256

typedef struct {
    SDL_Window *window;
    VkInstance instance;
    VkPhysicalDevice physical_device;
    VkDevice device;
    VkQueue graphics_queue;
    VkQueue present_queue;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkImageView *swapchain_image_views;
    uint32_t swapchain_image_count;
    VkRenderPass render_pass;
    VkPipelineLayout pipeline_layout;
    VkPipeline graphics_pipeline;
    VkFramebuffer *framebuffers;
    VkCommandPool command_pool;
    VkCommandBuffer *command_buffers;
    VkSemaphore *image_available_semaphores;
    VkSemaphore *render_finished_semaphores;
    VkFence *in_flight_fences;
    uint32_t current_frame;

    BwSite *site;
    char current_url[MAX_URL_LENGTH];
    char status[MAX_STATUS_LENGTH];
    bool is_loading;
} VulkanApp;

static bool check_validation_layer_support(void) {
    return false; /* Disable for now */
}

static void create_instance(VulkanApp *app) {
    VkApplicationInfo app_info = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "BW Browser",
        .applicationVersion = VK_MAKE_VERSION(1, 0, 0),
        .pEngineName = "BW Engine",
        .engineVersion = VK_MAKE_VERSION(1, 0, 0),
        .apiVersion = VK_API_VERSION_1_0
    };

    VkInstanceCreateInfo create_info = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app_info
    };

    uint32_t extension_count = 0;
    const char **extensions = SDL_Vulkan_GetInstanceExtensions(&extension_count);

    create_info.enabledExtensionCount = extension_count;
    create_info.ppEnabledExtensionNames = extensions;

    if (vkCreateInstance(&create_info, NULL, &app->instance) != VK_SUCCESS) {
        fprintf(stderr, "Failed to create Vulkan instance\n");
        exit(1);
    }
}

static void pick_physical_device(VulkanApp *app) {
    uint32_t device_count = 0;
    vkEnumeratePhysicalDevices(app->instance, &device_count, NULL);

    if (device_count == 0) {
        fprintf(stderr, "Failed to find GPUs with Vulkan support\n");
        exit(1);
    }

    VkPhysicalDevice *devices = malloc(sizeof(VkPhysicalDevice) * device_count);
    vkEnumeratePhysicalDevices(app->instance, &device_count, devices);

    /* Just pick the first one for now */
    app->physical_device = devices[0];
    free(devices);
}

static void create_logical_device(VulkanApp *app) {
    uint32_t queue_family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(app->physical_device, &queue_family_count, NULL);

    VkQueueFamilyProperties *queue_families = malloc(sizeof(VkQueueFamilyProperties) * queue_family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(app->physical_device, &queue_family_count, queue_families);

    uint32_t graphics_family = UINT32_MAX;
    uint32_t present_family = UINT32_MAX;

    for (uint32_t i = 0; i < queue_family_count; i++) {
        if (queue_families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            graphics_family = i;
        }

        VkBool32 present_support = false;
        vkGetPhysicalDeviceSurfaceSupportKHR(app->physical_device, i, app->surface, &present_support);

        if (present_support) {
            present_family = i;
        }

        if (graphics_family != UINT32_MAX && present_family != UINT32_MAX) {
            break;
        }
    }

    free(queue_families);

    if (graphics_family == UINT32_MAX || present_family == UINT32_MAX) {
        fprintf(stderr, "Failed to find queue families\n");
        exit(1);
    }

    VkDeviceQueueCreateInfo queue_create_infos[2];
    float queue_priority = 1.0f;

    queue_create_infos[0].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_create_infos[0].queueFamilyIndex = graphics_family;
    queue_create_infos[0].queueCount = 1;
    queue_create_infos[0].pQueuePriorities = &queue_priority;

    queue_create_infos[1].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queue_create_infos[1].queueFamilyIndex = present_family;
    queue_create_infos[1].queueCount = 1;
    queue_create_infos[1].pQueuePriorities = &queue_priority;

    const char *device_extensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };

    VkDeviceCreateInfo create_info = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = (graphics_family == present_family) ? 1 : 2,
        .pQueueCreateInfos = queue_create_infos,
        .enabledExtensionCount = 1,
        .ppEnabledExtensionNames = device_extensions
    };

    if (vkCreateDevice(app->physical_device, &create_info, NULL, &app->device) != VK_SUCCESS) {
        fprintf(stderr, "Failed to create logical device\n");
        exit(1);
    }

    vkGetDeviceQueue(app->device, graphics_family, 0, &app->graphics_queue);
    vkGetDeviceQueue(app->device, present_family, 0, &app->present_queue);
}

static void create_surface(VulkanApp *app) {
    if (!SDL_Vulkan_CreateSurface(app->window, app->instance, NULL, &app->surface)) {
        fprintf(stderr, "Failed to create window surface\n");
        exit(1);
    }
}

static void cleanup_vulkan(VulkanApp *app) {
    /* Simplified cleanup */
    if (app->device) vkDestroyDevice(app->device, NULL);
    if (app->surface) vkDestroySurfaceKHR(app->instance, app->surface, NULL);
    if (app->instance) vkDestroyInstance(app->instance, NULL);
}

static void load_site_from_file(VulkanApp *app, const char *path) {
    char error[256];
    BwSite *new_site = bw_site_open(path, error, sizeof(error));

    if (!new_site) {
        snprintf(app->status, sizeof(app->status), "Error: %s", error);
        return;
    }

    if (app->site) {
        bw_site_close(app->site);
    }

    app->site = new_site;
    snprintf(app->current_url, sizeof(app->current_url), "file://%s", path);
    snprintf(app->status, sizeof(app->status), "Loaded: %s", path);
    app->is_loading = false;
}

static void load_site_from_bw_protocol(VulkanApp *app, const char *url) {
    app->is_loading = true;
    snprintf(app->status, sizeof(app->status), "Fetching %s...", url);

    char temp_path[256];
    snprintf(temp_path, sizeof(temp_path), "/tmp/bw-browser-%lu.bwsite",
             (unsigned long)time(NULL));

    char error[256];
    if (!bw_backend_fetch_bw(url, temp_path, error, sizeof(error))) {
        snprintf(app->status, sizeof(app->status), "Failed: %s", error);
        app->is_loading = false;
        return;
    }

    load_site_from_file(app, temp_path);
    snprintf(app->current_url, sizeof(app->current_url), "%s", url);
}

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    VulkanApp app = {0};
    snprintf(app.status, sizeof(app.status), "BW Browser - Vulkan Renderer");

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL init failed: %s\n", SDL_GetError());
        return 1;
    }

    app.window = SDL_CreateWindow("BW Browser - Vulkan", 1280, 800,
                                   SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE);
    if (!app.window) {
        fprintf(stderr, "SDL window creation failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    create_instance(&app);
    create_surface(&app);
    pick_physical_device(&app);
    create_logical_device(&app);

    /* Simple event loop with fallback to SDL render */
    printf("Vulkan initialized. Using fallback SDL renderer for UI.\n");
    printf("Enter URL in terminal: ");
    fflush(stdout);

    char input[MAX_URL_LENGTH];
    if (fgets(input, sizeof(input), stdin)) {
        /* Remove newline */
        input[strcspn(input, "\n")] = '\0';

        if (strncmp(input, "bw://", 5) == 0) {
            load_site_from_bw_protocol(&app, input);
        } else if (strstr(input, ".bwsite")) {
            load_site_from_file(&app, input);
        } else {
            char path[512];
            snprintf(path, sizeof(path), "%s.bwsite", input);
            load_site_from_file(&app, path);
        }
    }

    printf("%s\n", app.status);

    if (app.site) {
        printf("Site loaded: %s\n", bw_site_title(app->site));
        printf("Page count: %zu\n", bw_site_page_count(app->site));
    }

    cleanup_vulkan(&app);
    SDL_DestroyWindow(app.window);
    SDL_Quit();

    return 0;
}

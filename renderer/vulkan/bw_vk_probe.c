#define SDL_MAIN_USE_CALLBACKS 0
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAMES_IN_FLIGHT 2u
#define VK_CHECK(expr) do { VkResult _r=(expr); if(_r!=VK_SUCCESS){fprintf(stderr,"Vulkan failure %d at %s:%d: %s\n",(int)_r,__FILE__,__LINE__,#expr); goto fail;} } while(0)

typedef struct {
    SDL_Window *window;
    VkInstance instance;
    VkSurfaceKHR surface;
    VkPhysicalDevice physical;
    VkDevice device;
    uint32_t queue_family;
    VkQueue queue;
    VkSwapchainKHR swapchain;
    VkFormat format;
    VkExtent2D extent;
    VkImage *images;
    VkImageView *views;
    VkFramebuffer *framebuffers;
    uint32_t image_count;
    VkRenderPass render_pass;
    VkPipelineLayout pipeline_layout;
    VkPipeline pipeline;
    VkCommandPool command_pool;
    VkCommandBuffer *commands;
    VkSemaphore image_ready[FRAMES_IN_FLIGHT];
    VkSemaphore render_done[FRAMES_IN_FLIGHT];
    VkFence in_flight[FRAMES_IN_FLIGHT];
    uint32_t frame;
    bool resize_pending;
} BWVk;

#ifndef BW_SHADER_DIR
#define BW_SHADER_DIR "shaders"
#endif
static uint32_t *read_spv(const char *name, size_t *bytes) {
    char path[1024];
    if (snprintf(path, sizeof path, "%s/%s", BW_SHADER_DIR, name) >= (int)sizeof path) return NULL;
    FILE *f=fopen(path,"rb"); if(!f){fprintf(stderr,"Cannot open shader %s\n",path);return NULL;}
    if(fseek(f,0,SEEK_END)!=0){fclose(f);return NULL;} long n=ftell(f);
    if(n<20 || (n%4)!=0){fclose(f);fprintf(stderr,"Invalid SPIR-V size: %s\n",path);return NULL;}
    rewind(f); uint32_t *p=malloc((size_t)n); if(!p){fclose(f);return NULL;}
    if(fread(p,1,(size_t)n,f)!=(size_t)n){free(p);fclose(f);return NULL;} fclose(f); *bytes=(size_t)n; return p;
}
static bool supports_present(VkPhysicalDevice p, VkSurfaceKHR s, uint32_t *family) {
    uint32_t n=0; if(vkGetPhysicalDeviceQueueFamilyProperties(p,&n,NULL)!=VK_SUCCESS||!n)return false;
    VkQueueFamilyProperties *q=calloc(n,sizeof(*q)); if(!q)return false;
    (void)vkGetPhysicalDeviceQueueFamilyProperties(p,&n,q); bool found=false;
    for(uint32_t i=0;i<n;i++){VkBool32 present=VK_FALSE; if((q[i].queueFlags&VK_QUEUE_GRAPHICS_BIT)&&vkGetPhysicalDeviceSurfaceSupportKHR(p,i,s,&present)==VK_SUCCESS&&present){*family=i;found=true;break;}}
    free(q); return found;
}
static bool choose_device(BWVk *b) {
    uint32_t n=0; if(vkEnumeratePhysicalDevices(b->instance,&n,NULL)!=VK_SUCCESS||!n){fprintf(stderr,"No Vulkan physical devices found. Check Vulkan ICD/driver.\n");return false;}
    VkPhysicalDevice *list=calloc(n,sizeof(*list));if(!list)return false;
    if(vkEnumeratePhysicalDevices(b->instance,&n,list)!=VK_SUCCESS){free(list);return false;}
    int best=-1; VkPhysicalDevice selected=VK_NULL_HANDLE; uint32_t family=0;
    for(uint32_t i=0;i<n;i++){uint32_t qf=0;if(!supports_present(list[i],b->surface,&qf))continue;VkPhysicalDeviceProperties p;vkGetPhysicalDeviceProperties(list[i],&p);int score=p.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?300:p.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU?200:p.deviceType==VK_PHYSICAL_DEVICE_TYPE_CPU?50:100;if(score>best){best=score;selected=list[i];family=qf;}}
    free(list);if(selected==VK_NULL_HANDLE){fprintf(stderr,"No graphics queue that can present to the SDL window.\n");return false;}
    b->physical=selected;b->queue_family=family;VkPhysicalDeviceProperties p;vkGetPhysicalDeviceProperties(selected,&p);printf("BW Vulkan device: %s (API %u.%u.%u)\n",p.deviceName,VK_VERSION_MAJOR(p.apiVersion),VK_VERSION_MINOR(p.apiVersion),VK_VERSION_PATCH(p.apiVersion));return true;
}
static bool create_swapchain(BWVk *b) {
    VkSurfaceCapabilitiesKHR caps; if(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(b->physical,b->surface,&caps)!=VK_SUCCESS)return false;
    uint32_t fn=0,pn=0;vkGetPhysicalDeviceSurfaceFormatsKHR(b->physical,b->surface,&fn,NULL);vkGetPhysicalDeviceSurfacePresentModesKHR(b->physical,b->surface,&pn,NULL);if(!fn||!pn)return false;
    VkSurfaceFormatKHR *formats=calloc(fn,sizeof(*formats));VkPresentModeKHR *modes=calloc(pn,sizeof(*modes));if(!formats||!modes){free(formats);free(modes);return false;}
    vkGetPhysicalDeviceSurfaceFormatsKHR(b->physical,b->surface,&fn,formats);vkGetPhysicalDeviceSurfacePresentModesKHR(b->physical,b->surface,&pn,modes);
    VkSurfaceFormatKHR sf=formats[0];for(uint32_t i=0;i<fn;i++)if(formats[i].format==VK_FORMAT_B8G8R8A8_SRGB&&formats[i].colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR){sf=formats[i];break;}
    b->extent=caps.currentExtent;if(b->extent.width==UINT32_MAX){int w=0,h=0;SDL_GetWindowSizeInPixels(b->window,&w,&h);if(w<1||h<1){free(formats);free(modes);return false;}b->extent.width=(uint32_t)w;b->extent.height=(uint32_t)h;if(b->extent.width<caps.minImageExtent.width)b->extent.width=caps.minImageExtent.width;if(b->extent.width>caps.maxImageExtent.width)b->extent.width=caps.maxImageExtent.width;if(b->extent.height<caps.minImageExtent.height)b->extent.height=caps.minImageExtent.height;if(b->extent.height>caps.maxImageExtent.height)b->extent.height=caps.maxImageExtent.height;}
    VkPresentModeKHR pm=VK_PRESENT_MODE_FIFO_KHR;for(uint32_t i=0;i<pn;i++)if(modes[i]==VK_PRESENT_MODE_MAILBOX_KHR){pm=modes[i];break;}
    uint32_t count=caps.minImageCount+1;if(caps.maxImageCount&&count>caps.maxImageCount)count=caps.maxImageCount;
    VkSwapchainCreateInfoKHR ci={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,.surface=b->surface,.minImageCount=count,.imageFormat=sf.format,.imageColorSpace=sf.colorSpace,.imageExtent=b->extent,.imageArrayLayers=1,.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE,.preTransform=caps.currentTransform,.compositeAlpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,.presentMode=pm,.clipped=VK_TRUE,.oldSwapchain=VK_NULL_HANDLE};
    free(formats);free(modes);if(vkCreateSwapchainKHR(b->device,&ci,NULL,&b->swapchain)!=VK_SUCCESS)return false;b->format=sf.format;
    if(vkGetSwapchainImagesKHR(b->device,b->swapchain,&b->image_count,NULL)!=VK_SUCCESS||!b->image_count)return false;
    b->images=calloc(b->image_count,sizeof(*b->images));b->views=calloc(b->image_count,sizeof(*b->views));b->framebuffers=calloc(b->image_count,sizeof(*b->framebuffers));b->commands=calloc(b->image_count,sizeof(*b->commands));if(!b->images||!b->views||!b->framebuffers||!b->commands)return false;
    if(vkGetSwapchainImagesKHR(b->device,b->swapchain,&b->image_count,b->images)!=VK_SUCCESS)return false;
    for(uint32_t i=0;i<b->image_count;i++){VkImageViewCreateInfo vi={.sType=VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,.image=b->images[i],.viewType=VK_IMAGE_VIEW_TYPE_2D,.format=b->format,.components={VK_COMPONENT_SWIZZLE_IDENTITY,VK_COMPONENT_SWIZZLE_IDENTITY,VK_COMPONENT_SWIZZLE_IDENTITY,VK_COMPONENT_SWIZZLE_IDENTITY},.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};if(vkCreateImageView(b->device,&vi,NULL,&b->views[i])!=VK_SUCCESS)return false;}
    VkAttachmentDescription ad={.format=b->format,.samples=VK_SAMPLE_COUNT_1_BIT,.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR,.storeOp=VK_ATTACHMENT_STORE_OP_STORE,.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE,.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE,.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED,.finalLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR};VkAttachmentReference ar={.attachment=0,.layout=VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};VkSubpassDescription sub={.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS,.colorAttachmentCount=1,.pColorAttachments=&ar};VkSubpassDependency dep={.srcSubpass=VK_SUBPASS_EXTERNAL,.dstSubpass=0,.srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,.dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT};VkRenderPassCreateInfo rp={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,.attachmentCount=1,.pAttachments=&ad,.subpassCount=1,.pSubpasses=&sub,.dependencyCount=1,.pDependencies=&dep};if(vkCreateRenderPass(b->device,&rp,NULL,&b->render_pass)!=VK_SUCCESS)return false;
    VkPipelineLayoutCreateInfo pli={.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};if(vkCreatePipelineLayout(b->device,&pli,NULL,&b->pipeline_layout)!=VK_SUCCESS)return false;
    size_t vsn=0,fsn=0;uint32_t *vs=read_spv("bw_fullscreen.vert.spv",&vsn),*fs=read_spv("bw_fullscreen.frag.spv",&fsn);if(!vs||!fs){free(vs);free(fs);return false;}VkShaderModuleCreateInfo sm={.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,.codeSize=vsn,.pCode=vs};VkShaderModule vsm=VK_NULL_HANDLE,fsm=VK_NULL_HANDLE;VkResult vr=vkCreateShaderModule(b->device,&sm,NULL,&vsm);sm.codeSize=fsn;sm.pCode=fs;if(vr==VK_SUCCESS)vr=vkCreateShaderModule(b->device,&sm,NULL,&fsm);free(vs);free(fs);if(vr!=VK_SUCCESS)return false;
    VkPipelineShaderStageCreateInfo stages[2]={{.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_VERTEX_BIT,.module=vsm,.pName="main"},{.sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,.stage=VK_SHADER_STAGE_FRAGMENT_BIT,.module=fsm,.pName="main"}};VkPipelineVertexInputStateCreateInfo vi={.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};VkPipelineInputAssemblyStateCreateInfo ia={.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};VkViewport vp={0,0,(float)b->extent.width,(float)b->extent.height,0,1};VkRect2D sc={{0,0},b->extent};VkPipelineViewportStateCreateInfo vps={.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,.viewportCount=1,.pViewports=&vp,.scissorCount=1,.pScissors=&sc};VkPipelineRasterizationStateCreateInfo rs={.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,.polygonMode=VK_POLYGON_MODE_FILL,.cullMode=VK_CULL_MODE_NONE,.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE,.lineWidth=1.0f};VkPipelineMultisampleStateCreateInfo ms={.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT};VkPipelineColorBlendAttachmentState cb={.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT};VkPipelineColorBlendStateCreateInfo cbs={.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,.attachmentCount=1,.pAttachments=&cb};VkGraphicsPipelineCreateInfo gp={.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,.stageCount=2,.pStages=stages,.pVertexInputState=&vi,.pInputAssemblyState=&ia,.pViewportState=&vps,.pRasterizationState=&rs,.pMultisampleState=&ms,.pColorBlendState=&cbs,.layout=b->pipeline_layout,.renderPass=b->render_pass,.subpass=0};vr=vkCreateGraphicsPipelines(b->device,VK_NULL_HANDLE,1,&gp,NULL,&b->pipeline);vkDestroyShaderModule(b->device,vsm,NULL);vkDestroyShaderModule(b->device,fsm,NULL);if(vr!=VK_SUCCESS)return false;
    for(uint32_t i=0;i<b->image_count;i++){VkFramebufferCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,.renderPass=b->render_pass,.attachmentCount=1,.pAttachments=&b->views[i],.width=b->extent.width,.height=b->extent.height,.layers=1};if(vkCreateFramebuffer(b->device,&fi,NULL,&b->framebuffers[i])!=VK_SUCCESS)return false;}
    VkCommandPoolCreateInfo pci={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=b->queue_family};if(vkCreateCommandPool(b->device,&pci,NULL,&b->command_pool)!=VK_SUCCESS)return false;VkCommandBufferAllocateInfo cai={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=b->command_pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=b->image_count};if(vkAllocateCommandBuffers(b->device,&cai,b->commands)!=VK_SUCCESS)return false;
    for(uint32_t i=0;i<FRAMES_IN_FLIGHT;i++){VkSemaphoreCreateInfo si={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,.flags=VK_FENCE_CREATE_SIGNALED_BIT};if(vkCreateSemaphore(b->device,&si,NULL,&b->image_ready[i])!=VK_SUCCESS||vkCreateSemaphore(b->device,&si,NULL,&b->render_done[i])!=VK_SUCCESS||vkCreateFence(b->device,&fi,NULL,&b->in_flight[i])!=VK_SUCCESS)return false;}return true;
}
static void cleanup(BWVk *b){if(b->device)vkDeviceWaitIdle(b->device);if(b->device){for(uint32_t i=0;i<FRAMES_IN_FLIGHT;i++){if(b->image_ready[i])vkDestroySemaphore(b->device,b->image_ready[i],NULL);if(b->render_done[i])vkDestroySemaphore(b->device,b->render_done[i],NULL);if(b->in_flight[i])vkDestroyFence(b->device,b->in_flight[i],NULL);}if(b->command_pool)vkDestroyCommandPool(b->device,b->command_pool,NULL);if(b->framebuffers)for(uint32_t i=0;i<b->image_count;i++)if(b->framebuffers[i])vkDestroyFramebuffer(b->device,b->framebuffers[i],NULL);if(b->pipeline)vkDestroyPipeline(b->device,b->pipeline,NULL);if(b->pipeline_layout)vkDestroyPipelineLayout(b->device,b->pipeline_layout,NULL);if(b->render_pass)vkDestroyRenderPass(b->device,b->render_pass,NULL);if(b->views)for(uint32_t i=0;i<b->image_count;i++)if(b->views[i])vkDestroyImageView(b->device,b->views[i],NULL);if(b->swapchain)vkDestroySwapchainKHR(b->device,b->swapchain,NULL);vkDestroyDevice(b->device,NULL);}free(b->images);free(b->views);free(b->framebuffers);free(b->commands);if(b->surface)vkDestroySurfaceKHR(b->instance,b->surface,NULL);if(b->instance)vkDestroyInstance(b->instance,NULL);if(b->window)SDL_DestroyWindow(b->window);SDL_Quit();}
int main(void){BWVk b={0};if(!SDL_Init(SDL_INIT_VIDEO)){fprintf(stderr,"SDL init: %s\n",SDL_GetError());return 1;}b.window=SDL_CreateWindow("Binary Web — Vulkan Renderer Probe",1280,800,SDL_WINDOW_VULKAN|SDL_WINDOW_RESIZABLE|SDL_WINDOW_HIGH_PIXEL_DENSITY);if(!b.window){fprintf(stderr,"SDL window: %s\n",SDL_GetError());SDL_Quit();return 1;}
    uint32_t ext_count=0;const char *const *ext=SDL_Vulkan_GetInstanceExtensions(&ext_count);if(!ext||!ext_count){fprintf(stderr,"SDL could not provide Vulkan instance extensions: %s\n",SDL_GetError());goto fail;}VkApplicationInfo ai={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="Binary Web",.applicationVersion=VK_MAKE_VERSION(0,2,0),.pEngineName="BW Native Renderer",.engineVersion=VK_MAKE_VERSION(0,2,0),.apiVersion=VK_API_VERSION_1_1};VkInstanceCreateInfo ici={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&ai,.enabledExtensionCount=ext_count,.ppEnabledExtensionNames=ext};VK_CHECK(vkCreateInstance(&ici,NULL,&b.instance));if(!SDL_Vulkan_CreateSurface(b.window,b.instance,NULL,&b.surface)){fprintf(stderr,"SDL Vulkan surface: %s\n",SDL_GetError());goto fail;}if(!choose_device(&b))goto fail;
    float priority=1.0f;VkDeviceQueueCreateInfo qci={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=b.queue_family,.queueCount=1,.pQueuePriorities=&priority};const char *dev_ext[]={VK_KHR_SWAPCHAIN_EXTENSION_NAME};VkDeviceCreateInfo dci={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qci,.enabledExtensionCount=1,.ppEnabledExtensionNames=dev_ext};VK_CHECK(vkCreateDevice(b.physical,&dci,NULL,&b.device));vkGetDeviceQueue(b.device,b.queue_family,0,&b.queue);if(!create_swapchain(&b)){fprintf(stderr,"Failed to create Vulkan swapchain/render pipeline. Ensure compiled SPIR-V shaders exist.\n");goto fail;}puts("Vulkan instance, surface, physical device, logical device, queue, swapchain, image views, render pass, graphics pipeline, command buffers and frame synchronization initialized.");
    bool running=true;while(running){SDL_Event e;while(SDL_PollEvent(&e)){if(e.type==SDL_EVENT_QUIT)running=false;if(e.type==SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)b.resize_pending=true;}if(!running)break;if(b.resize_pending){fprintf(stderr,"Window resized; restart the probe to rebuild the swapchain in this prototype.\n");b.resize_pending=false;}
        uint32_t fi=b.frame%FRAMES_IN_FLIGHT;VK_CHECK(vkWaitForFences(b.device,1,&b.in_flight[fi],VK_TRUE,UINT64_MAX));uint32_t image=0;VkResult ar=vkAcquireNextImageKHR(b.device,b.swapchain,UINT64_MAX,b.image_ready[fi],VK_NULL_HANDLE,&image);if(ar==VK_ERROR_OUT_OF_DATE_KHR){fprintf(stderr,"Swapchain out of date; restart probe to recreate.\n");break;}if(ar!=VK_SUCCESS&&ar!=VK_SUBOPTIMAL_KHR){fprintf(stderr,"Acquire failed: %d\n",ar);break;}VK_CHECK(vkResetFences(b.device,1,&b.in_flight[fi]));VK_CHECK(vkResetCommandBuffer(b.commands[image],0));VkCommandBufferBeginInfo bi={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};VK_CHECK(vkBeginCommandBuffer(b.commands[image],&bi));VkClearValue cv={.color={{0.012f,0.022f,0.045f,1.0f}}};VkRenderPassBeginInfo rbi={.sType=VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,.renderPass=b.render_pass,.framebuffer=b.framebuffers[image],.renderArea={{0,0},b.extent},.clearValueCount=1,.pClearValues=&cv};vkCmdBeginRenderPass(b.commands[image],&rbi,VK_SUBPASS_CONTENTS_INLINE);vkCmdBindPipeline(b.commands[image],VK_PIPELINE_BIND_POINT_GRAPHICS,b.pipeline);vkCmdDraw(b.commands[image],3,1,0,0);vkCmdEndRenderPass(b.commands[image]);VK_CHECK(vkEndCommandBuffer(b.commands[image]));VkPipelineStageFlags wait_stage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=1,.pWaitSemaphores=&b.image_ready[fi],.pWaitDstStageMask=&wait_stage,.commandBufferCount=1,.pCommandBuffers=&b.commands[image],.signalSemaphoreCount=1,.pSignalSemaphores=&b.render_done[fi]};VK_CHECK(vkQueueSubmit(b.queue,1,&submit,b.in_flight[fi]));VkPresentInfoKHR pi={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,.pWaitSemaphores=&b.render_done[fi],.swapchainCount=1,.pSwapchains=&b.swapchain,.pImageIndices=&image};VkResult pr=vkQueuePresentKHR(b.queue,&pi);if(pr!=VK_SUCCESS&&pr!=VK_SUBOPTIMAL_KHR&&pr!=VK_ERROR_OUT_OF_DATE_KHR){fprintf(stderr,"Present failed: %d\n",pr);break;}b.frame++;}
    cleanup(&b);return 0;
fail: cleanup(&b);return 1;}

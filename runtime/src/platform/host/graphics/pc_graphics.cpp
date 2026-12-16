/* Optional Windows graphics bridge. No vendor DLLs or SDK files in the game build.
 * Each shared image has dedicated memory. Binary semaphores transfer the four
 * images together. Neither API maps or reads the pictures back to the CPU. */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <GL/gl.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include "../pc_graphics.h"
#include <nvsdk_ngx_helpers_vk.h>
#include <api/include/ffx_api_loader.h>
#include <api/include/vk/ffx_api_vk.h>
#include <upscalers/include/ffx_upscale.h>

namespace {
#define CHECK(x) do { if (!(x)) throw #x; } while (0)
#define GL_OK() do { GLenum e=glGetError(); if(e){ report("[vk] GL error %x at %d",e,__LINE__); throw "GL interop"; } } while (0)
#define VK(x) CHECK((x) == VK_SUCCESS)
#define GLPROC(name, ...) static void (APIENTRY *name)(__VA_ARGS__)
GLPROC(glGetUnsignedBytevEXT, GLenum, GLubyte*);
GLPROC(glCreateMemoryObjectsEXT, GLsizei, GLuint*);
GLPROC(glDeleteMemoryObjectsEXT, GLsizei, const GLuint*);
GLPROC(glMemoryObjectParameterivEXT, GLuint, GLenum, const GLint*);
GLPROC(glImportMemoryWin32HandleEXT, GLuint, uint64_t, GLenum, void*);
GLPROC(glTexStorageMem2DEXT, GLenum, GLsizei, GLenum, GLsizei, GLsizei, GLuint, uint64_t);
GLPROC(glGenSemaphoresEXT, GLsizei, GLuint*);
GLPROC(glImportSemaphoreWin32HandleEXT, GLuint, GLenum, void*);
GLPROC(glSignalSemaphoreEXT, GLuint, GLuint, const GLuint*, GLuint, const GLuint*, const GLenum*);
GLPROC(glWaitSemaphoreEXT, GLuint, GLuint, const GLuint*, GLuint, const GLuint*, const GLenum*);

static VkInstance instance;
static VkDevice dev;
static VkPhysicalDevice gpu;
static VkQueue queue;
static uint32_t family;
static VkCommandBuffer cmd;
static VkCommandPool pool;
static VkSemaphore sem[2];
static GLuint glSem[2];
static VkFence fence;
static bool hasRT, hasBudget, pending;
static PFN_vkGetMemoryWin32HandleKHR getMemory;
static PFN_vkGetSemaphoreWin32HandleKHR getSemaphore;
static VkImageSubresourceRange whole = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
static constexpr GLenum opaqueWin32 = 0x9587, general = 0x958D;
static const GLenum layouts[5] = {general, general, general, general, general};
static uint32_t width, height, outW, outH, mode;
static std::wstring directory;
static void (*report)(const char*, ...);

static uint32_t memoryType(uint32_t bits, VkMemoryPropertyFlags want) {
    VkPhysicalDeviceMemoryProperties mp;
    vkGetPhysicalDeviceMemoryProperties(gpu, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) return i;
    throw "no compatible memory";
}

static void init() {
#define LOAD(f) f = reinterpret_cast<decltype(f)>(wglGetProcAddress(#f)); CHECK(f)
    LOAD(glGetUnsignedBytevEXT);
    LOAD(glCreateMemoryObjectsEXT);
    LOAD(glDeleteMemoryObjectsEXT);
    LOAD(glMemoryObjectParameterivEXT);
    LOAD(glImportMemoryWin32HandleEXT);
    LOAD(glTexStorageMem2DEXT);
    LOAD(glGenSemaphoresEXT);
    LOAD(glImportSemaphoreWin32HandleEXT);
    LOAD(glSignalSemaphoreEXT);
    LOAD(glWaitSemaphoreEXT);
    GLubyte uuid[VK_UUID_SIZE]{};
    glGetUnsignedBytevEXT(0x9597 /* GL_DEVICE_UUID_EXT */, uuid);
    GL_OK();
    VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    app.pApplicationName = "Riders Rebuilt";
    app.apiVersion = VK_API_VERSION_1_2;
    VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    info.pApplicationInfo = &app;
    VK(vkCreateInstance(&info, nullptr, &instance));
    uint32_t n;
    VK(vkEnumeratePhysicalDevices(instance, &n, nullptr));
    std::vector<VkPhysicalDevice> gpus(n);
    VK(vkEnumeratePhysicalDevices(instance, &n, gpus.data()));
    for (auto candidate : gpus) {
        VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
        VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
        vkGetPhysicalDeviceProperties2(candidate, &props);
        if (!memcmp(uuid, id.deviceUUID, VK_UUID_SIZE) && props.properties.apiVersion >= VK_API_VERSION_1_2) {
            gpu = candidate;
            report("[vk] GL adapter matched %s", props.properties.deviceName);
            break;
        }
    }
    CHECK(gpu);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, nullptr);
    std::vector<VkQueueFamilyProperties> qs(n);
    vkGetPhysicalDeviceQueueFamilyProperties(gpu, &n, qs.data());
    const int both = VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT;
    for (family = 0; family < n && (qs[family].queueFlags & both) != both; family++) {}
    CHECK(family < n);
    VK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, nullptr));
    std::vector<VkExtensionProperties> extensions(n);
    VK(vkEnumerateDeviceExtensionProperties(gpu, nullptr, &n, extensions.data()));
    auto supports = [&](const char* name) {
        for (auto &e : extensions) if (!strcmp(e.extensionName, name)) return true;
        return false;
    };
    std::vector<const char*> enable = {"VK_KHR_external_memory_win32","VK_KHR_external_semaphore_win32"};
    for (auto name : enable) CHECK(supports(name));
    for (auto name : {"VK_KHR_push_descriptor", "VK_KHR_shader_float16_int8", "VK_EXT_subgroup_size_control",
                      "VK_NVX_binary_import", "VK_NVX_image_view_handle", "VK_KHR_buffer_device_address"})
        if (supports(name)) enable.push_back(name);
    hasBudget = supports(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    if (hasBudget) enable.push_back(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
    const char* rt[] = {"VK_KHR_acceleration_structure","VK_KHR_deferred_host_operations","VK_KHR_ray_query"};
    VkPhysicalDeviceRayQueryFeaturesKHR rq{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &rq};
    VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &as};
    VkPhysicalDeviceVulkan11Features v11{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES, &v12};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v11};
    vkGetPhysicalDeviceFeatures2(gpu, &features);
    hasRT = rq.rayQuery && as.accelerationStructure && v12.bufferDeviceAddress;
    for (auto name : rt) hasRT &= supports(name);
    if (hasRT) for (auto name : rt) enable.push_back(name);
    else v12.pNext = nullptr;
    float priority = 1;
    VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
    q.queueFamilyIndex = family;
    q.queueCount = 1;
    q.pQueuePriorities = &priority;
    VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &features};
    ci.pQueueCreateInfos = &q;
    ci.queueCreateInfoCount = 1;
    ci.ppEnabledExtensionNames = enable.data();
    ci.enabledExtensionCount = uint32_t(enable.size());
    VK(vkCreateDevice(gpu, &ci, nullptr, &dev));
    vkGetDeviceQueue(dev, family, 0, &queue);
    getMemory = (PFN_vkGetMemoryWin32HandleKHR)vkGetDeviceProcAddr(dev,"vkGetMemoryWin32HandleKHR");
    getSemaphore = (PFN_vkGetSemaphoreWin32HandleKHR)vkGetDeviceProcAddr(dev,"vkGetSemaphoreWin32HandleKHR");
    CHECK(getMemory && getSemaphore);
    VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    pi.queueFamilyIndex = family;
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    VK(vkCreateCommandPool(dev, &pi, nullptr, &pool));
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = pool;
    ai.commandBufferCount = 1;
    VK(vkAllocateCommandBuffers(dev,&ai,&cmd));
    VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VK(vkCreateFence(dev,&fi,nullptr,&fence));
    glGenSemaphoresEXT(2, glSem);
    for (int i=0; i<2; i++) {
        VkExportSemaphoreCreateInfo ex{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
        ex.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
        VkSemaphoreCreateInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,&ex};
        VK(vkCreateSemaphore(dev,&si,nullptr,&sem[i]));
        VkSemaphoreGetWin32HandleInfoKHR hi{VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR};
        hi.semaphore = sem[i];
        hi.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
        HANDLE handle;
        VK(getSemaphore(dev,&hi,&handle));
        glImportSemaphoreWin32HandleEXT(glSem[i],opaqueWin32,handle);
        CloseHandle(handle);
        GL_OK();
    }
}

struct Image {
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkImageCreateInfo info;
    GLuint texture;
    uint32_t memoryIndex;
    void destroy() {
        if (!image) return;
        glDeleteTextures(1,&texture);
        vkDestroyImageView(dev,view,nullptr);
        vkDestroyImage(dev,image,nullptr);
        vkFreeMemory(dev,memory,nullptr);
        *this = {};
    }
    void create(uint32_t w,uint32_t h,VkFormat fmt,GLenum glFormat) {
        VkExternalMemoryImageCreateInfo ext{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
        ext.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT;
        info = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,&ext};
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = fmt;
        info.extent = {w,h,1};
        info.mipLevels = info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
        VK(vkCreateImage(dev,&info,nullptr,&image));
        info.pNext = nullptr;
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(dev,image,&req);
        VkMemoryDedicatedAllocateInfo ded{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
        ded.image = image;
        VkExportMemoryAllocateInfo ex{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO,&ded};
        ex.handleTypes = ext.handleTypes;
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,&ex,req.size,memoryType(req.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
        memoryIndex = ai.memoryTypeIndex;
        VK(vkAllocateMemory(dev,&ai,nullptr,&memory));
        VK(vkBindImageMemory(dev,image,memory,0));
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = fmt;
        vi.subresourceRange = whole;
        VK(vkCreateImageView(dev,&vi,nullptr,&view));
        VkMemoryGetWin32HandleInfoKHR hi{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR};
        hi.memory = memory;
        hi.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_KMT_BIT;
        HANDLE handle;
        VK(getMemory(dev,&hi,&handle));
        GLuint mem;
        glCreateMemoryObjectsEXT(1,&mem);
        GLint dedicated = GL_TRUE;
        glMemoryObjectParameterivEXT(mem,0x9581,&dedicated);
        GL_OK();
        glImportMemoryWin32HandleEXT(mem,req.size,0x9588,handle);  // KMT reference is owned by VkDeviceMemory
        GL_OK();
        glGenTextures(1,&texture);
        glBindTexture(GL_TEXTURE_2D,texture);
        glTexStorageMem2DEXT(GL_TEXTURE_2D,1,glFormat,w,h,mem,0);
        GL_OK();
        glDeleteMemoryObjectsEXT(1,&mem);
        GL_OK();
    }
    void barrier(VkImageLayout from, VkImageLayout to, uint32_t src, uint32_t dst) {
        VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        b.oldLayout = from;
        b.newLayout = to;
        b.image = image;
        b.subresourceRange = whole;
        b.srcQueueFamilyIndex = src;
        b.dstQueueFamilyIndex = dst;
        if (src != VK_QUEUE_FAMILY_EXTERNAL && from != VK_IMAGE_LAYOUT_UNDEFINED) b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        if (dst != VK_QUEUE_FAMILY_EXTERNAL) b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,0,nullptr,0,nullptr,1,&b);
    }
};
static Image images[5];
static ffxFunctions ffx{};
static ffxContext context;
static NVSDK_NGX_Handle* dlss;
static NVSDK_NGX_Parameter* params;

// Only the 1x and 2x inputs to a fixed 3x output alternate during adaptive
// scaling. Keep one other instance for that pair. Every switch still resets
// history, and any other configuration releases both after the fence.
static NVSDK_NGX_Handle* alternate;

static bool canKeepDLSS(const RrPicture& p) {
    if (!hasBudget || !dlss || p.mode != 3 || p.ow != outW || p.oh != outH) return false;
    bool drop = p.w * 2 == width && p.h * 2 == height && p.w * 3 == outW && p.h * 3 == outH;
    bool restore = width * 2 == p.w && height * 2 == p.h && width * 3 == outW && height * 3 == outH;
    if (!drop && !restore) return false;

    // A second instance cost about 272 MiB at 3438x1584. Leave room for
    // replacement textures and the larger inputs when quality recovers.
    VkPhysicalDeviceMemoryBudgetPropertiesEXT budget{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
    VkPhysicalDeviceMemoryProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, &budget};
    vkGetPhysicalDeviceMemoryProperties2(gpu,&props);
    uint32_t heap = props.memoryProperties.memoryTypes[images[0].memoryIndex].heapIndex;
    VkDeviceSize reserve = std::max<VkDeviceSize>(1ull << 30, VkDeviceSize(outW) * outH * 192);
    return budget.heapBudget[heap] > budget.heapUsage[heap] + reserve;
}

static void switchProviders(const RrPicture& p) {
    if (canKeepDLSS(p)) {
        std::swap(dlss,alternate);
        if (dlss) report("[vk] NGX DLSS reused");
        return;
    }
    if (alternate) {
        NVSDK_NGX_VULKAN_ReleaseFeature(alternate);
        alternate = nullptr;
    }
    if (context) {
        ffx.DestroyContext(&context,nullptr);
        context = nullptr;
    }
    if (dlss) {
        NVSDK_NGX_VULKAN_ReleaseFeature(dlss);
        dlss = nullptr;
    }
}
static void ngx(NVSDK_NGX_Result result) {
    if (NVSDK_NGX_FAILED(result)) {
        report("[vk] NGX result %08x", unsigned(result));
        throw "DLSS unavailable";
    }
}

static void dlssDispatch(RrPicture& p) {
    if (!params) {
        const wchar_t* path = directory.c_str();
        NVSDK_NGX_FeatureCommonInfo common{};
        common.PathListInfo = {&path,1};
        ngx(NVSDK_NGX_VULKAN_Init_with_ProjectID("87eedee5-032d-4dfa-af24-57f60a87ebe7",
            NVSDK_NGX_ENGINE_TYPE_CUSTOM,"1.0",path,instance,gpu,dev,vkGetInstanceProcAddr,vkGetDeviceProcAddr,&common));
        ngx(NVSDK_NGX_VULKAN_GetCapabilityParameters(&params));
        int supported = 0;
        ngx(params->Get(NVSDK_NGX_Parameter_SuperSampling_Available,&supported));
        CHECK(supported);
    }
    if (!dlss) {
        NVSDK_NGX_DLSS_Create_Params ci{};
        ci.Feature.InWidth = width;
        ci.Feature.InHeight = height;
        ci.Feature.InTargetWidth = outW;
        ci.Feature.InTargetHeight = outH;
        ci.Feature.InPerfQualityValue = width == outW ? NVSDK_NGX_PerfQuality_Value_DLAA :
            width * 2 == outW ? NVSDK_NGX_PerfQuality_Value_MaxPerf : NVSDK_NGX_PerfQuality_Value_MaxQuality;
        ci.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
        // At 4x, Performance reconstructs a 2112-line picture. K cut the reconstruction
        // time on the 3060. Reset the shared hint when returning to other output sizes.
        bool large = height == 1056 && outH == 2112 && width * 2 == outW && !getenv("SR_DEFAULT_DLSS");
        params->Set(NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance,
                    unsigned(large ? NVSDK_NGX_DLSS_Hint_Render_Preset_K : NVSDK_NGX_DLSS_Hint_Render_Preset_Default));
        if (large) report("[vk] requesting DLSS Performance preset K");
        ngx(NGX_VULKAN_CREATE_DLSS_EXT1(dev,cmd,1,1,&dlss,params,&ci));
        report("[vk] NGX DLSS created");
    }
    NVSDK_NGX_Resource_VK input[5];
    for (int i=0;i<5;i++) {
        auto& im = images[i];
        input[i] = NVSDK_NGX_Create_ImageView_Resource_VK(im.view,im.image,whole,im.info.format,
                                                         im.info.extent.width,im.info.extent.height,i==3);
    }
    NVSDK_NGX_VK_DLSS_Eval_Params ev{};
    ev.Feature.pInColor = &input[0];
    ev.Feature.pInOutput = &input[3];
    ev.pInMotionVectors = &input[1];
    ev.pInDepth = &input[2];
    // See-through effects (particles, glowing screens) have no motion of their own: lean on this picture there.
    ev.pInBiasCurrentColorMask = &input[4];
    // The bridge stores the offset back to the unjittered ray (also used
    // for ray queries). NGX needs the displacement applied to the scene.
    // GL and Vulkan share the same texture rows without a vertical flip.
    ev.InJitterOffsetX = -p.jitter[0];
    ev.InJitterOffsetY = -p.jitter[1];
    ev.InMVScaleX = -float(width);
    ev.InMVScaleY = -float(height);
    ev.InReset = p.reset;
    ev.InRenderSubrectDimensions = {width,height};
    ngx(NGX_VULKAN_EVALUATE_DLSS_EXT(cmd,dlss,params,&ev));
}

static void fsrDispatch(RrPicture& p) {
    if (!ffx.CreateContext) {
        auto module = LoadLibraryExW((directory+L"\\amd_fidelityfx_loader_vk.dll").c_str(),nullptr,
                                     LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        CHECK(module);
        ffxLoadFunctions(&ffx,module);
        CHECK(ffx.CreateContext && ffx.Dispatch && ffx.Query && ffx.DestroyContext);
    }
    if (!context) {
        ffxCreateBackendVKDesc backend{};
        backend.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_VK;
        backend.deviceContext = {dev,gpu,vkGetDeviceProcAddr};
        uint64_t count = 16, ids[16]{};
        const char* names[16]{};
        ffxQueryDescGetVersions q{{FFX_API_QUERY_DESC_TYPE_GET_VERSIONS}, FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE,
                                  &backend.deviceContext,&count,ids,names};
        CHECK(ffx.Query(nullptr,&q.header) == FFX_API_RETURN_OK);
        ffxOverrideVersion provider{{FFX_API_DESC_TYPE_OVERRIDE_VERSION,&backend.header}};
        for (unsigned i=0; i<count && i<16; i++) {
            if (names[i]) report("[vk] FSR provider %s",names[i]);
            if (names[i] && strstr(names[i],"3.1.") && !provider.versionId) provider.versionId = ids[i];
        }
        CHECK(provider.versionId);
        ffxCreateContextDescUpscaleVersion api{{FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE_VERSION,&provider.header},FFX_UPSCALER_VERSION};
        ffxCreateContextDescUpscale ci{};
        ci.header = {FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE,&api.header};
        ci.maxRenderSize = {width,height};
        ci.maxUpscaleSize = {outW,outH};
        auto rc = ffx.CreateContext(&context,&ci.header,nullptr);
        report("[vk] FSR 3.1 create result %u",rc);
        CHECK(rc == FFX_API_RETURN_OK);
    }
    auto resource = [](int i) {
        auto& im = images[i];
        bool output = i==3;
        return ffxApiGetResourceVK(im.image,ffxApiGetImageResourceDescriptionVK(im.image,im.info,
            output ? FFX_API_RESOURCE_USAGE_UAV : 0),output ? FFX_API_RESOURCE_STATE_UNORDERED_ACCESS : FFX_API_RESOURCE_STATE_COMPUTE_READ);
    };
    ffxDispatchDescUpscale d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
    d.commandList = cmd;
    d.color = resource(0);
    d.motionVectors = resource(1);
    d.depth = resource(2);
    d.reactive = resource(4);
    d.output = resource(3);
    // Same convention as DLSS (see dlssDispatch): the displacement applied to the scene.
    d.jitterOffset = {-p.jitter[0],-p.jitter[1]};
    d.motionVectorScale = {-float(width),-float(height)};
    d.renderSize = {width,height};
    d.upscaleSize = {outW,outH};
    d.frameTimeDelta = p.milliseconds;
    d.preExposure = 1;
    d.reset = p.reset != 0;
    d.cameraNear = std::abs(p.depth[2]/(p.depth[3]-1));
    d.cameraFar = std::abs(p.depth[2]/p.depth[3]);
    d.cameraFovAngleVertical = 2*std::atan(1/std::abs(p.projection[2]));
    d.viewSpaceToMetersFactor = 1;
    CHECK(ffx.Dispatch(&context,&d.header) == FFX_API_RETURN_OK);
}

static void wait() {
    if (!pending) return;
    VK(vkWaitForFences(dev,1,&fence,VK_TRUE,5000000000ull));
    VK(vkResetFences(dev,1,&fence));
    pending = false;
}
static void begin() {
    wait();
    VK(vkResetCommandBuffer(cmd,0));
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VK(vkBeginCommandBuffer(cmd,&bi));
}

static void release(RrPicture& p, bool first) {
    for (auto& im : images)
        im.barrier(first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_GENERAL,
                   VK_IMAGE_LAYOUT_GENERAL, family,VK_QUEUE_FAMILY_EXTERNAL);
    VK(vkEndCommandBuffer(cmd));
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    si.waitSemaphoreCount = first ? 0 : 1;
    si.pWaitSemaphores = &sem[0];
    si.pWaitDstStageMask = &stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &sem[1];
    VK(vkQueueSubmit(queue,1,&si,fence));
    pending = true;
    glWaitSemaphoreEXT(glSem[1],0,nullptr,5,p.textures,layouts);
    GL_OK();
}

static void configure(RrPicture& p) {
    if (width == p.w && height == p.h && outW == p.ow && outH == p.oh && mode == p.mode) {
        for (int i=0;i<5;i++) p.textures[i] = images[i].texture;
        return;
    }
    glFinish();
    wait();
    switchProviders(p);
    for (auto& im : images) im.destroy();
    width = p.w; height = p.h; outW = p.ow; outH = p.oh; mode = p.mode;
    images[0].create(width,height,VK_FORMAT_R16G16B16A16_SFLOAT,0x881A);
    images[1].create(width,height,VK_FORMAT_R16G16_SFLOAT,0x822F);
    images[2].create(width,height,VK_FORMAT_R32_SFLOAT,0x822E);
    images[3].create(outW,outH,VK_FORMAT_R16G16B16A16_SFLOAT,0x881A);
    images[4].create(width,height,VK_FORMAT_R8_UNORM,0x8229);
    for (int i=0;i<5;i++) p.textures[i] = images[i].texture;
    p.reset = 1;
    begin();
    release(p,true);
    report("[vk] shared pictures %ux%u -> %ux%u, mode %u, ray query %d",width,height,outW,outH,mode,hasRT);
}

#include "ray_query.inl"

static void execute(RrPicture& p) {
    begin();
    glSignalSemaphoreEXT(glSem[0],0,nullptr,5,p.textures,layouts);
    glFlush();
    GL_OK();
    for (auto& im : images) im.barrier(VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_GENERAL,VK_QUEUE_FAMILY_EXTERNAL,family);
    if (p.count && hasRT && p.triangles) trace(p);
    if (mode == 3 || mode == 4) {
        for (int i=0; i<3; i++) images[i].barrier(VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,family,family);
        images[4].barrier(VK_IMAGE_LAYOUT_GENERAL,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,family,family);
        if (mode == 3) dlssDispatch(p);
        else fsrDispatch(p);
        for (int i=0; i<3; i++) images[i].barrier(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,family,family);
        images[4].barrier(VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,VK_IMAGE_LAYOUT_GENERAL,family,family);
    } else {
        VkImageBlit region{};
        region.srcSubresource = region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
        region.srcOffsets[1] = {int(width),int(height),1};
        region.dstOffsets[1] = {int(outW),int(outH),1};
        vkCmdBlitImage(cmd,images[0].image,VK_IMAGE_LAYOUT_GENERAL,images[3].image,VK_IMAGE_LAYOUT_GENERAL,1,&region,VK_FILTER_LINEAR);
    }
    release(p,false);
    static unsigned frames;
    if (++frames % 600 == 1) report("[vk] submitted frame %u",frames);
}
}

extern "C" __declspec(dllexport) int rr_graphics(RrPicture* p, int submit) {
    static bool failed;
    static unsigned unsupported, checked;
    if (p && p->mode < 32 && (unsupported & (1u << p->mode))) return 0;
    if (!p || p->abi != RR_GRAPHICS_ABI || failed) return 0;
    report = p->log;
    try {
        if (!dev) {
            wchar_t path[1024];
            DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA",path,1024);
            CHECK(len && len < 1024);
            directory = std::wstring(path)+L"\\RidersRebuilt\\Graphics";
            init();
        }
        if (!submit && (p->mode == 3 || p->mode == 4) && !(checked & (1u << p->mode))) {
            checked |= 1u << p->mode;
            const wchar_t* file = p->mode == 3 ? L"\\nvngx_dlss.dll" : L"\\amd_fidelityfx_upscaler_vk.dll";
            VkPhysicalDeviceProperties props;
            vkGetPhysicalDeviceProperties(gpu,&props);
            if ((p->mode == 3 && props.vendorID != 0x10de) ||
                GetFileAttributesW((directory+file).c_str()) == INVALID_FILE_ATTRIBUTES) {
                report("[vk] provider %u unavailable, using GL",p->mode);
                unsupported |= 1u << p->mode;
                return 0;
            }
        }
        if (submit) execute(*p);
        else configure(*p);
        return hasRT ? 3 : 1;
    } catch (const char* error) {
        report("[vk] disabled: %s (GL 0x%x)",error,glGetError());
    } catch (...) {
        report("[vk] disabled after graphics exception");
    }
    failed = true;
    return 0;
}

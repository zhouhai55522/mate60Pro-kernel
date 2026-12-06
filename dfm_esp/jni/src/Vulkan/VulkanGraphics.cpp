/* TEXT_INJECTOR:BEGIN */
/*此源码完全免费，请勿被骗
看到不加群死全家@WanMiankernel
q群 1105344707
晚宀宝宝
当前注入时间：2026-09-05 12:09:45（北京时间）
*/
/* TEXT_INJECTOR:END */
#include <cstdlib>
#include <dlfcn.h>
#include "VulkanGraphics.h"
#include "imgui_impl_vulkan.h"
#include <vulkan/vulkan_android.h>
#include <android/native_window.h>
#include <android/log.h>
#include <unistd.h>

// 旋转 / 切前后台时系统会回收 surface，acquire 与 present 必然失败。
// 这里绝不能 abort() 或 exit()：进程一死悬浮窗跟着消失，用户看到的就是
// 「内核退出」。统一改成记录错误码，由调用方决定是否重建链路。
static VkResult g_LastVkError = VK_SUCCESS;

static void check_vk_result(VkResult err) {
    if (err == VK_SUCCESS)
        return;
    g_LastVkError = err;
    __android_log_print(ANDROID_LOG_WARN, "DFM_VK", "VkResult=%d", (int) err);
}

// 判断错误是否属于「这条链路已经废了，必须重建」。
static bool IsFatalVkError(VkResult err) {
    switch (err) {
        case VK_ERROR_DEVICE_LOST:
        case VK_ERROR_OUT_OF_DEVICE_MEMORY:
        case VK_ERROR_OUT_OF_HOST_MEMORY:
        case VK_ERROR_INITIALIZATION_FAILED:
        case VK_ERROR_SURFACE_LOST_KHR:
            return true;
        default:
            return false;
    }
}

VkPhysicalDevice VulkanGraphics::SetupVulkan_SelectPhysicalDevice() {
    uint32_t gpu_count;
    VkResult err = vkEnumeratePhysicalDevices(m_Instance, &gpu_count, nullptr);
    check_vk_result(err);
    IM_ASSERT(gpu_count > 0);

    ImVector<VkPhysicalDevice> gpus;
    gpus.resize(gpu_count);
    err = vkEnumeratePhysicalDevices(m_Instance, &gpu_count, gpus.Data);
    check_vk_result(err);

    // If a number >1 of GPUs got reported, find discrete GPU if present, or use first one available. This covers
    // most common cases (multi-gpu/integrated+dedicated graphics). Handling more complicated setups (multiple
    // dedicated GPUs) is out of scope of this sample.
    for (VkPhysicalDevice &device: gpus) {
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(device, &properties);
        if (properties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU)
            return device;
    }

    // Use first GPU (Integrated) is a Discrete one is not available.
    if (gpu_count > 0)
        return gpus[0];
    return VK_NULL_HANDLE;
}

bool VulkanGraphics::Create() {
    // 注意：这里以及后面的每一步都只返回 false，不再 abort()/exit()。
    // 启动期 Vulkan 不可用（极少见）由 main 决定怎么提示，进程不能莫名其妙没了。
    __android_log_print(ANDROID_LOG_INFO, "DFM_STAGE", "vk: InitVulkan");
    if (InitVulkan() != 1) {
        __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                            "InitVulkan failed: %s", dlerror());
        return false;
    }
    m_Alive = true;
    m_DeviceLost = false;
    m_ConsecutiveFailures = 0;

    wd = std::make_unique<ImGui_ImplVulkanH_Window>();

    //为imgui加载vulkan函数
    void *libvulkan = dlopen("libvulkan.so", RTLD_NOW);
    if (libvulkan == nullptr) {
        __android_log_print(ANDROID_LOG_ERROR, "DFM_VK", "dlopen libvulkan failed");
        m_Alive = false;
        return false;
    }
    ImGui_ImplVulkan_LoadFunctions(0, [](const char *function_name, void *handle) -> PFN_vkVoidFunction {
        return reinterpret_cast<PFN_vkVoidFunction>(dlsym(handle, function_name));
    }, libvulkan);

    VkResult err;
    // Create Vulkan Instance
    {
        const char *instance_extensions[] = {
                "VK_KHR_surface",
                "VK_KHR_android_surface",
        };
        VkApplicationInfo appInfo = {
                .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                .pNext = nullptr,
                .pApplicationName = "pApplicationName",
                .applicationVersion = VK_MAKE_VERSION(1, 0, 0),
                .pEngineName = "pEngineName",
                .engineVersion = VK_MAKE_VERSION(1, 0, 0),
                .apiVersion = VK_MAKE_VERSION(1, 1, 0),
        };
        VkInstanceCreateInfo create_info = {};
        create_info.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        create_info.pApplicationInfo = &appInfo;
        create_info.enabledExtensionCount = sizeof(instance_extensions) / sizeof(instance_extensions[0]);
        create_info.ppEnabledExtensionNames = instance_extensions;
#ifdef IMGUI_VULKAN_DEBUG_REPORT
        // Enabling validation layers
            const char* layers[] = { "VK_LAYER_KHRONOS_validation" };
            create_info.enabledLayerCount = 1;
            create_info.ppEnabledLayerNames = layers;

            // Enable debug report extension (we need additional storage, so we duplicate the user array to add our new extension to it)
            const char** extensions_ext = (const char**)malloc(sizeof(const char*) * (extensions_count + 1));
            memcpy(extensions_ext, extensions, extensions_count * sizeof(const char*));
            extensions_ext[extensions_count] = "VK_EXT_debug_report";
            create_info.enabledExtensionCount = extensions_count + 1;
            create_info.ppEnabledExtensionNames = extensions_ext;

            // Create Vulkan Instance
            err = vkCreateInstance(&create_info, g_Allocator, &g_Instance);
            check_vk_result(err);
            free(extensions_ext);

            // Get the function pointer (required for any extensions)
            auto vkCreateDebugReportCallbackEXT = (PFN_vkCreateDebugReportCallbackEXT)vkGetInstanceProcAddr(g_Instance, "vkCreateDebugReportCallbackEXT");
            IM_ASSERT(vkCreateDebugReportCallbackEXT != NULL);

            // Setup the debug report callback
            VkDebugReportCallbackCreateInfoEXT debug_report_ci = {};
            debug_report_ci.sType = VK_STRUCTURE_TYPE_DEBUG_REPORT_CALLBACK_CREATE_INFO_EXT;
            debug_report_ci.flags = VK_DEBUG_REPORT_ERROR_BIT_EXT | VK_DEBUG_REPORT_WARNING_BIT_EXT | VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT;
            debug_report_ci.pfnCallback = debug_report;
            debug_report_ci.pUserData = NULL;
            err = vkCreateDebugReportCallbackEXT(g_Instance, &debug_report_ci, g_Allocator, &g_DebugReport);
            check_vk_result(err);
#else
        // Create Vulkan Instance without any debug feature
        err = vkCreateInstance(&create_info, m_Allocator, &m_Instance);
        check_vk_result(err);
        IM_UNUSED(m_DebugReport);
#endif
        if (err != VK_SUCCESS || m_Instance == VK_NULL_HANDLE) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                                "vkCreateInstance failed: %d", (int) err);
            m_Instance = VK_NULL_HANDLE;
            return false;
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "DFM_STAGE", "vk: instance ok");
    // Select Physical Device (GPU)
    // 拿不到 GPU 时返回 VK_NULL_HANDLE。继续往 vkGetPhysicalDeviceQueueFamily
    // Properties(VK_NULL_HANDLE, ...) 是直接把空句柄递给驱动 —— 就是这里
    // Segmentation fault，而且发生在最开头，看着像「一执行就崩」。
    m_PhysicalDevice = SetupVulkan_SelectPhysicalDevice();
    if (m_PhysicalDevice == VK_NULL_HANDLE) {
        __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                            "no usable physical device");
        return false;
    }

    // Select graphics queue family
    {
        uint32_t count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(m_PhysicalDevice, &count, nullptr);
        if (count == 0) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                                "physical device reports 0 queue families");
            return false;
        }
        VkQueueFamilyProperties *queues =
            (VkQueueFamilyProperties *) malloc(sizeof(VkQueueFamilyProperties) * count);
        if (queues == nullptr) return false;
        vkGetPhysicalDeviceQueueFamilyProperties(m_PhysicalDevice, &count, queues);
        m_QueueFamily = (uint32_t) -1;
        for (uint32_t i = 0; i < count; i++)
            if (queues[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
                m_QueueFamily = i;
                break;
            }
        free(queues);
        if (m_QueueFamily == (uint32_t) -1) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                                "no graphics queue family");
            return false;
        }
    }

    __android_log_print(ANDROID_LOG_INFO, "DFM_STAGE", "vk: queue family ok");
    // Create Logical Device (with 1 queue)
    {
        ImVector<const char *> device_extensions;
        device_extensions.push_back("VK_KHR_swapchain");

        // Enumerate physical device extension
        uint32_t properties_count;
        ImVector<VkExtensionProperties> properties;
        vkEnumerateDeviceExtensionProperties(m_PhysicalDevice, nullptr, &properties_count, nullptr);
        properties.resize(properties_count);
        vkEnumerateDeviceExtensionProperties(m_PhysicalDevice, nullptr, &properties_count, properties.Data);
#ifdef VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME
        if (IsExtensionAvailable(properties, VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME))
            device_extensions.push_back(VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME);
#endif

        const float queue_priority[] = {1.0f};
        VkDeviceQueueCreateInfo queue_info[1] = {};
        queue_info[0].sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queue_info[0].queueFamilyIndex = m_QueueFamily;
        queue_info[0].queueCount = 1;
        queue_info[0].pQueuePriorities = queue_priority;
        VkDeviceCreateInfo create_info = {};
        create_info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        create_info.queueCreateInfoCount = sizeof(queue_info) / sizeof(queue_info[0]);
        create_info.pQueueCreateInfos = queue_info;
        create_info.enabledExtensionCount = (uint32_t) device_extensions.Size;
        create_info.ppEnabledExtensionNames = device_extensions.Data;
        err = vkCreateDevice(m_PhysicalDevice, &create_info, m_Allocator, &m_Device);
        check_vk_result(err);
        if (err != VK_SUCCESS || m_Device == VK_NULL_HANDLE) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                                "vkCreateDevice failed: %d", (int) err);
            m_Device = VK_NULL_HANDLE;
            return false;
        }
        vkGetDeviceQueue(m_Device, m_QueueFamily, 0, &m_Queue);
        if (m_Queue == VK_NULL_HANDLE) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK", "no queue");
            return false;
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "DFM_STAGE", "vk: device ok");
    // Create Descriptor Pool
    {
        VkDescriptorPoolSize pool_sizes[] =
                {
                        {VK_DESCRIPTOR_TYPE_SAMPLER,                1000},
                        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000},
                        {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,          1000},
                        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          1000},
                        {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER,   1000},
                        {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER,   1000},
                        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         1000},
                        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         1000},
                        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000},
                        {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000},
                        {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT,       1000}
                };
        VkDescriptorPoolCreateInfo pool_info = {};
        pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
        pool_info.maxSets = 1000 * IM_ARRAYSIZE(pool_sizes);
        pool_info.poolSizeCount = (uint32_t) IM_ARRAYSIZE(pool_sizes);
        pool_info.pPoolSizes = pool_sizes;
        err = vkCreateDescriptorPool(m_Device, &pool_info, m_Allocator, &m_DescriptorPool);
        check_vk_result(err);
        if (err != VK_SUCCESS || m_DescriptorPool == VK_NULL_HANDLE) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                                "vkCreateDescriptorPool failed: %d", (int) err);
            m_DescriptorPool = VK_NULL_HANDLE;
            return false;
        }
    }
    __android_log_print(ANDROID_LOG_INFO, "DFM_STAGE", "vk: descriptor pool ok");
    {
        // Create Window Surface
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        VkAndroidSurfaceCreateInfoKHR createInfo{
                .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
                .pNext = nullptr,
                .flags = 0,
                .window = m_Window};

        if (m_Window == nullptr) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK", "null ANativeWindow");
            m_Alive = false;
            return false;
        }

        err = vkCreateAndroidSurfaceKHR(m_Instance, &createInfo, m_Allocator,
                                        &surface);
        check_vk_result(err);
        if (err != VK_SUCCESS || surface == VK_NULL_HANDLE) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                                "vkCreateAndroidSurfaceKHR failed: %d", (int) err);
            m_Alive = false;
            return false;
        }
        wd->Surface = surface;

        // Check for WSI support
        VkBool32 res = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(m_PhysicalDevice, m_QueueFamily, wd->Surface, &res);
        if (res != VK_TRUE) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                                "no WSI support on physical device");
            m_Alive = false;
            return false;
        }
        // Select Surface Format
        const VkFormat requestSurfaceImageFormat[] = {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                                                      VK_FORMAT_B8G8R8_UNORM, VK_FORMAT_R8G8B8_UNORM};
        const VkColorSpaceKHR requestSurfaceColorSpace = VK_COLORSPACE_SRGB_NONLINEAR_KHR;
        wd->SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(m_PhysicalDevice, wd->Surface,
                                                                  requestSurfaceImageFormat,
                                                                  (size_t) IM_ARRAYSIZE(requestSurfaceImageFormat),
                                                                  requestSurfaceColorSpace);

        // Select Present Mode
#ifdef APP_USE_UNLIMITED_FRAME_RATE
        VkPresentModeKHR present_modes[] = { VK_PRESENT_MODE_MAILBOX_KHR, VK_PRESENT_MODE_IMMEDIATE_KHR, VK_PRESENT_MODE_FIFO_KHR };
#else
        VkPresentModeKHR present_modes[] = {VK_PRESENT_MODE_FIFO_KHR};
#endif
        wd->PresentMode = ImGui_ImplVulkanH_SelectPresentMode(m_PhysicalDevice, wd->Surface, &present_modes[0],
                                                              IM_ARRAYSIZE(present_modes));
        //printf("[vulkan] Selected PresentMode = %d\n", wd->PresentMode);

        // Create SwapChain, RenderPass, Framebuffer, etc.
        // 尺寸以真实窗口为准：旋转那一刻 m_Width/m_Height 可能还是旧值甚至 0，
        // 拿 0 去建交换链会直接拿到空链，后续按帧索引访问就是野指针。
        int realW = ANativeWindow_getWidth(m_Window);
        int realH = ANativeWindow_getHeight(m_Window);
        if (realW <= 0 || realH <= 0) {
            realW = (int) m_Width;
            realH = (int) m_Height;
        }
        if (realW <= 0 || realH <= 0) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                                "invalid surface size %dx%d", realW, realH);
            m_Alive = false;
            return false;
        }
        m_MinImageCount = m_MinImageCount >= 2 ? m_MinImageCount : 2;
        __android_log_print(ANDROID_LOG_INFO, "DFM_STAGE",
                            "vk: surface ok %dx%d, building swapchain", realW, realH);
        EnsureSwapChain(realW, realH);
        if (wd->Swapchain == VK_NULL_HANDLE) {
            __android_log_print(ANDROID_LOG_ERROR, "DFM_VK", "initial swapchain failed");
            m_Alive = false;
            return false;
        }
    }

    return true;
}

void VulkanGraphics::Setup() {
    ImGui_ImplVulkan_InitInfo init_info = {};
    init_info.ApiVersion = VK_API_VERSION_1_0;
    init_info.Instance = m_Instance;
    init_info.PhysicalDevice = m_PhysicalDevice;
    init_info.Device = m_Device;
    init_info.QueueFamily = m_QueueFamily;
    init_info.Queue = m_Queue;
    init_info.DescriptorPoolSize = 0;
    init_info.PipelineCache = m_PipelineCache;
    init_info.DescriptorPool = m_DescriptorPool;
    init_info.PipelineInfoMain.RenderPass = wd->RenderPass;
    init_info.PipelineInfoMain.Subpass = 0;
    init_info.MinImageCount = m_MinImageCount;
    init_info.ImageCount = wd->ImageCount;
    init_info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    init_info.UseDynamicRendering = false;
    init_info.Allocator = m_Allocator;
    init_info.CheckVkResultFn = check_vk_result;
    ImGui_ImplVulkan_Init(&init_info);
    m_BackendReady = true;
}

// 重建交换链。任何一步失败都只返回 false，绝不让进程退出。
bool VulkanGraphics::EnsureSwapChain(int width, int height) {
    if (width <= 0 || height <= 0) return false;
    if (m_Instance == VK_NULL_HANDLE || m_Device == VK_NULL_HANDLE || wd == nullptr)
        return false;
    if (wd->Surface == VK_NULL_HANDLE) return false;

    errno = 0;
    g_LastVkError = VK_SUCCESS;

    // SetMinImageCount 内部会解引用后端数据，后端没 Init 之前调用就是空指针。
    // 首次建链发生在 Create() 里，此时后端必然还没起来。
    if (m_BackendReady) {
        ImGui_ImplVulkan_SetMinImageCount(m_MinImageCount);
    }
    ImGui_ImplVulkanH_CreateOrResizeWindow(m_Instance, m_PhysicalDevice, m_Device,
                                           wd.get(), m_QueueFamily, m_Allocator,
                                           width, height, m_MinImageCount, 0);

    if (IsFatalVkError(g_LastVkError)) {
        __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                            "swapchain rebuild fatal: %d", (int) g_LastVkError);
        m_DeviceLost = true;
        return false;
    }
    if (g_LastVkError != VK_SUCCESS) {
        __android_log_print(ANDROID_LOG_WARN, "DFM_VK",
                            "swapchain rebuild err=%d", (int) g_LastVkError);
    }
    // 交换链没有真正建起来时帧数组是空的，后面按帧索引访问就会崩。
    if (wd->Swapchain == VK_NULL_HANDLE || wd->ImageCount == 0 ||
        wd->FrameSemaphores.Size == 0 || wd->Frames.Size == 0) {
        __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                            "swapchain rebuild produced empty chain (img=%u sem=%d frame=%d)",
                            (unsigned) wd->ImageCount,
                            wd->FrameSemaphores.Size, wd->Frames.Size);
        return false;
    }

    wd->FrameIndex = 0;
    wd->SemaphoreIndex = 0;
    m_SwapChainRebuild = false;
    m_LastWidth = width;
    m_LastHeight = height;
    return true;
}

void VulkanGraphics::NoteFailure(VkResult err) {
    if (IsFatalVkError(err)) {
        m_DeviceLost = true;
        m_Alive = false;
        return;
    }
    if (++m_ConsecutiveFailures >= kMaxConsecutiveFailures) {
        // 连续几十帧拿不到图像，说明 surface 已经不可用（旋转或窗口被回收）。
        // 置存活为 false，让上层重建 overlay，而不是继续空转或崩掉。
        __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                            "surface unusable after %d frames, request rebuild",
                            m_ConsecutiveFailures);
        m_Alive = false;
    }
}

void VulkanGraphics::PrepareFrame(bool resize) {
    if (!m_Alive || wd == nullptr) return;

    if (m_SwapChainRebuild || resize) {
        // 窗口尺寸是唯一可信来源；surface 被回收时这两个值会变成 0。
        int width = m_Window != nullptr ? ANativeWindow_getWidth(m_Window) : 0;
        int height = m_Window != nullptr ? ANativeWindow_getHeight(m_Window) : 0;
        if (width <= 0 || height <= 0) {
            m_SwapChainRebuild = true;
            return;
        }
        if (width != m_LastWidth || height != m_LastHeight || wd->Swapchain == VK_NULL_HANDLE) {
            // 尺寸真正变化（旋转）才重建；重建期间不阻塞帧循环太久。
            usleep(120000);
            EnsureSwapChain(width, height);
        } else {
            m_SwapChainRebuild = false;
        }
    }
    ImGui_ImplVulkan_NewFrame();
}

void VulkanGraphics::Render(ImDrawData *drawData) {
    if (!m_Alive || wd == nullptr || m_Device == VK_NULL_HANDLE) return;
    if (wd->Swapchain == VK_NULL_HANDLE || wd->ImageCount == 0) {
        m_SwapChainRebuild = true;
        return;
    }
    // 帧索引必须落在当前交换链分配的范围内，否则旋转中途会越界。
    if (wd->FrameSemaphores.Size <= 0 || wd->Frames.Size <= 0) {
        m_SwapChainRebuild = true;
        return;
    }
    if (wd->SemaphoreCount == 0 ||
        wd->SemaphoreIndex >= (uint32_t) wd->FrameSemaphores.Size)
        wd->SemaphoreIndex = 0;

    VkResult err;
    g_LastVkError = VK_SUCCESS;

    VkSemaphore image_acquired_semaphore = wd->FrameSemaphores[wd->SemaphoreIndex].ImageAcquiredSemaphore;
    VkSemaphore render_complete_semaphore = wd->FrameSemaphores[wd->SemaphoreIndex].RenderCompleteSemaphore;
    // 不能用 UINT64_MAX 无限等：surface 被系统回收后 acquire 可能永不返回，
    // 主线程一挂就是 ANR/黑屏。100ms 超时足够 60Hz 攒两三帧余量。
    err = vkAcquireNextImageKHR(m_Device, wd->Swapchain, 100000000ull,
                                image_acquired_semaphore, VK_NULL_HANDLE,
                                &wd->FrameIndex);
    if (err == VK_TIMEOUT || err == VK_NOT_READY) {
        // 暂时拿不到图，不算失败，直接跳过这一帧。
        return;
    }
    if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR) {
        m_SwapChainRebuild = true;
        return;
    }
    if (err != VK_SUCCESS) {
        NoteFailure(err);
        m_SwapChainRebuild = true;
        return;
    }
    if (wd->FrameIndex >= (uint32_t) wd->Frames.Size) {
        // 拿到了越界索引，说明交换链状态已经不可信，直接重建。
        m_SwapChainRebuild = true;
        return;
    }

    ImGui_ImplVulkanH_Frame *fd = &wd->Frames[wd->FrameIndex];
    {
        // 同样不能用无限等待：设备一旦半挂住，主线程就再也回不来。
        err = vkWaitForFences(m_Device, 1, &fd->Fence, VK_TRUE, 1000000000ull);
        if (err == VK_TIMEOUT) {
            // 上一帧还没画完，丢这一帧即可，下帧再看。
            return;
        }
        if (err != VK_SUCCESS) {
            NoteFailure(err);
            m_SwapChainRebuild = true;
            return;
        }

        err = vkResetFences(m_Device, 1, &fd->Fence);
        if (err != VK_SUCCESS) {
            NoteFailure(err);
            m_SwapChainRebuild = true;
            return;
        }
    }
    {
        err = vkResetCommandPool(m_Device, fd->CommandPool, 0);
        if (err != VK_SUCCESS) {
            NoteFailure(err);
            m_SwapChainRebuild = true;
            return;
        }
        VkCommandBufferBeginInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        info.flags |= VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        err = vkBeginCommandBuffer(fd->CommandBuffer, &info);
        if (err != VK_SUCCESS) {
            NoteFailure(err);
            m_SwapChainRebuild = true;
            return;
        }
    }
    {
        //透明 默认已经是0了
        //memset(wd->ClearValue.color.float32, 0, sizeof(wd->ClearValue.color.float32));
        VkRenderPassBeginInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        info.renderPass = wd->RenderPass;
        info.framebuffer = fd->Framebuffer;
        info.renderArea.extent.width = wd->Width;
        info.renderArea.extent.height = wd->Height;
        info.clearValueCount = 1;
        info.pClearValues = &wd->ClearValue;
        vkCmdBeginRenderPass(fd->CommandBuffer, &info, VK_SUBPASS_CONTENTS_INLINE);
    }

    // Record dear imgui primitives into command buffer
    ImGui_ImplVulkan_RenderDrawData(drawData, fd->CommandBuffer);

    // Submit command buffer
    vkCmdEndRenderPass(fd->CommandBuffer);
    {
        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        info.waitSemaphoreCount = 1;
        info.pWaitSemaphores = &image_acquired_semaphore;
        info.pWaitDstStageMask = &wait_stage;
        info.commandBufferCount = 1;
        info.pCommandBuffers = &fd->CommandBuffer;
        info.signalSemaphoreCount = 1;
        info.pSignalSemaphores = &render_complete_semaphore;

        err = vkEndCommandBuffer(fd->CommandBuffer);
        if (err != VK_SUCCESS) {
            NoteFailure(err);
            m_SwapChainRebuild = true;
            return;
        }
        err = vkQueueSubmit(m_Queue, 1, &info, fd->Fence);
        if (err != VK_SUCCESS) {
            NoteFailure(err);
            m_SwapChainRebuild = true;
            return;
        }
    }

    {
        if (m_SwapChainRebuild)
            return;
        VkPresentInfoKHR info = {};
        info.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        info.waitSemaphoreCount = 1;
        info.pWaitSemaphores = &render_complete_semaphore;
        info.swapchainCount = 1;
        info.pSwapchains = &wd->Swapchain;
        info.pImageIndices = &wd->FrameIndex;
        err = vkQueuePresentKHR(m_Queue, &info);
        if (err == VK_ERROR_OUT_OF_DATE_KHR || err == VK_SUBOPTIMAL_KHR) {
            m_SwapChainRebuild = true;
            return;
        }
        if (err != VK_SUCCESS) {
            NoteFailure(err);
            m_SwapChainRebuild = true;
            return;
        }
        NoteSuccess();
        // SemaphoreCount 是取模基数，为 0 就是除零，先确认它有效。
        if (wd->SemaphoreCount > 0) {
            wd->SemaphoreIndex = (wd->SemaphoreIndex + 1) % wd->SemaphoreCount;
        } else {
            wd->SemaphoreIndex = 0;
        }
    }
}

// 只拆窗口相关资源：surface、交换链、帧缓冲、render pass，以及绑定在它们
// 上面的 ImGui 主窗口渲染缓冲。instance / physicalDevice / device /
// descriptorPool / ImGui 上下文与字体图集全部保留，供 AttachWindow 复用。
bool VulkanGraphics::ReleaseWindow() {
    if (m_Device == VK_NULL_HANDLE || wd == nullptr) return false;

    vkDeviceWaitIdle(m_Device);

    // 主窗口的顶点/索引缓冲按旧的 ImageCount 分配，换链后数量会变。
    ImGui_ImplVulkan_SetMinImageCount(m_MinImageCount);
    ImGui_ImplVulkanH_DestroyWindow(m_Instance, m_Device, wd.get(), m_Allocator);

    if (wd->Surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(m_Instance, wd->Surface, m_Allocator);
        wd->Surface = VK_NULL_HANDLE;
    }
    m_LastWidth = 0;
    m_LastHeight = 0;
    m_ConsecutiveFailures = 0;
    m_SwapChainRebuild = false;
    return true;
}

// 用新窗口重建 surface 与交换链。每一步失败都返回 false，不终止进程。
bool VulkanGraphics::AttachWindow(ANativeWindow *window, float width, float height) {
    if (window == nullptr) return false;
    if (m_Instance == VK_NULL_HANDLE || m_Device == VK_NULL_HANDLE) return false;
    if (wd == nullptr) wd = std::make_unique<ImGui_ImplVulkanH_Window>();

    m_Alive = true;
    m_DeviceLost = false;
    m_ConsecutiveFailures = 0;
    m_SwapChainRebuild = false;
    m_Width = width;
    m_Height = height;

    VkAndroidSurfaceCreateInfoKHR createInfo{
            .sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR,
            .pNext = nullptr,
            .flags = 0,
            .window = window};

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkResult err = vkCreateAndroidSurfaceKHR(m_Instance, &createInfo, m_Allocator, &surface);
    if (err != VK_SUCCESS || surface == VK_NULL_HANDLE) {
        __android_log_print(ANDROID_LOG_ERROR, "DFM_VK",
                            "rebind: create surface failed %d", (int) err);
        m_Alive = false;
        return false;
    }

    VkBool32 supported = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(m_PhysicalDevice, m_QueueFamily, surface, &supported);
    if (supported != VK_TRUE) {
        __android_log_print(ANDROID_LOG_ERROR, "DFM_VK", "rebind: no WSI support");
        vkDestroySurfaceKHR(m_Instance, surface, m_Allocator);
        m_Alive = false;
        return false;
    }

    wd->Surface = surface;

    const VkFormat requestSurfaceImageFormat[] = {
            VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
            VK_FORMAT_B8G8R8_UNORM, VK_FORMAT_R8G8B8_UNORM};
    wd->SurfaceFormat = ImGui_ImplVulkanH_SelectSurfaceFormat(
            m_PhysicalDevice, wd->Surface, requestSurfaceImageFormat,
            (size_t) IM_ARRAYSIZE(requestSurfaceImageFormat),
            VK_COLORSPACE_SRGB_NONLINEAR_KHR);

    VkPresentModeKHR present_modes[] = {VK_PRESENT_MODE_FIFO_KHR};
    wd->PresentMode = ImGui_ImplVulkanH_SelectPresentMode(
            m_PhysicalDevice, wd->Surface, &present_modes[0],
            IM_ARRAYSIZE(present_modes));

    int realW = ANativeWindow_getWidth(window);
    int realH = ANativeWindow_getHeight(window);
    if (realW <= 0 || realH <= 0) {
        realW = (int) width;
        realH = (int) height;
    }
    if (realW <= 0 || realH <= 0) {
        vkDestroySurfaceKHR(m_Instance, surface, m_Allocator);
        wd->Surface = VK_NULL_HANDLE;
        m_Alive = false;
        return false;
    }

    if (!EnsureSwapChain(realW, realH)) {
        vkDestroySurfaceKHR(m_Instance, surface, m_Allocator);
        wd->Surface = VK_NULL_HANDLE;
        m_Alive = false;
        return false;
    }

    // 交换链换了新的 render pass，ImGui 主管线必须跟着重建，否则画到旧 pass 上。
    ImGui_ImplVulkan_PipelineInfo pipelineInfo = {};
    pipelineInfo.RenderPass = wd->RenderPass;
    pipelineInfo.Subpass = 0;
    pipelineInfo.MSAASamples = VK_SAMPLE_COUNT_1_BIT;
    ImGui_ImplVulkan_CreateMainPipeline(&pipelineInfo);

    __android_log_print(ANDROID_LOG_INFO, "DFM_VK",
                        "rebind ok: %dx%d images=%u", realW, realH,
                        (unsigned) wd->ImageCount);
    return true;
}

void VulkanGraphics::PrepareShutdown() {
    if (m_Device != VK_NULL_HANDLE) {
        VkResult err = vkDeviceWaitIdle(m_Device);
        check_vk_result(err);
    }
    if (m_BackendReady) {
        ImGui_ImplVulkan_Shutdown();
        m_BackendReady = false;
    }
}

void VulkanGraphics::Cleanup() {
    if (wd != nullptr && m_Device != VK_NULL_HANDLE) {
        ImGui_ImplVulkanH_DestroyWindow(m_Instance, m_Device, wd.get(), m_Allocator);
    }
    if (wd != nullptr && wd->Surface != VK_NULL_HANDLE && m_Instance != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(m_Instance, wd->Surface, m_Allocator);
        wd->Surface = VK_NULL_HANDLE;
    }
    if (m_Device != VK_NULL_HANDLE) {
        if (m_DescriptorPool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(m_Device, m_DescriptorPool, m_Allocator);
            m_DescriptorPool = VK_NULL_HANDLE;
        }
    }

#ifdef APP_USE_VULKAN_DEBUG_REPORT
    // Remove the debug report callback
    auto vkDestroyDebugReportCallbackEXT = (PFN_vkDestroyDebugReportCallbackEXT)vkGetInstanceProcAddr(g_Instance, "vkDestroyDebugReportCallbackEXT");
    vkDestroyDebugReportCallbackEXT(g_Instance, g_DebugReport, g_Allocator);
#endif // APP_USE_VULKAN_DEBUG_REPORT

    if (m_Device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_Device, m_Allocator);
        m_Device = VK_NULL_HANDLE;
    }
    if (m_Instance != VK_NULL_HANDLE) {
        vkDestroyInstance(m_Instance, m_Allocator);
        m_Instance = VK_NULL_HANDLE;
    }
    m_Alive = false;
}

// Helper function to find Vulkan memory type bits. See ImGui_ImplVulkan_MemoryType() in imgui_impl_vulkan.cpp
uint32_t VulkanGraphics::findMemoryType(uint32_t type_filter, VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties mem_properties;
    vkGetPhysicalDeviceMemoryProperties(m_PhysicalDevice, &mem_properties);

    for (uint32_t i = 0; i < mem_properties.memoryTypeCount; i++)
        if ((type_filter & (1 << i)) && (mem_properties.memoryTypes[i].propertyFlags & properties) == properties)
            return i;

    return 0xFFFFFFFF; // Unable to find memoryType
}

BaseTexData *VulkanGraphics::LoadTexture(BaseTexData *tex, void *pixel_data) {
    auto *tex_data = new VulkanTextureData();
    tex_data->Width = tex->Width;
    tex_data->Height = tex->Height;
    tex_data->Channels = tex->Channels;

    // tex_data->UserData=
    // Calculate allocation size (in number of bytes)
    size_t image_size = tex_data->Width * tex_data->Height * tex_data->Channels;

    VkResult err;
    // Create the Vulkan image.
    {
        VkImageCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        info.imageType = VK_IMAGE_TYPE_2D;
        info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.extent.width = tex_data->Width;
        info.extent.height = tex_data->Height;
        info.extent.depth = 1;
        info.mipLevels = 1;
        info.arrayLayers = 1;
        info.samples = VK_SAMPLE_COUNT_1_BIT;
        info.tiling = VK_IMAGE_TILING_OPTIMAL;
        info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        err = vkCreateImage(m_Device, &info, m_Allocator, &tex_data->Image);
        check_vk_result(err);
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(m_Device, tex_data->Image, &req);
        VkMemoryAllocateInfo alloc_info = {};
        alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc_info.allocationSize = req.size;
        alloc_info.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        err = vkAllocateMemory(m_Device, &alloc_info, m_Allocator, &tex_data->ImageMemory);
        check_vk_result(err);
        err = vkBindImageMemory(m_Device, tex_data->Image, tex_data->ImageMemory, 0);
        check_vk_result(err);
    }

    // Create the Image View
    {
        VkImageViewCreateInfo info = {};
        info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        info.image = tex_data->Image;
        info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        info.format = VK_FORMAT_R8G8B8A8_UNORM;
        info.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        info.subresourceRange.levelCount = 1;
        info.subresourceRange.layerCount = 1;
        err = vkCreateImageView(m_Device, &info, m_Allocator, &tex_data->ImageView);
        check_vk_result(err);
    }

    // Create Sampler
    {
        VkSamplerCreateInfo sampler_info{};
        sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_info.magFilter = VK_FILTER_LINEAR;
        sampler_info.minFilter = VK_FILTER_LINEAR;
        sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT; // outside image bounds just use border color
        sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        sampler_info.minLod = -1000;
        sampler_info.maxLod = 1000;
        sampler_info.maxAnisotropy = 1.0f;
        err = vkCreateSampler(m_Device, &sampler_info, m_Allocator, &tex_data->Sampler);
        check_vk_result(err);
    }

    // Create Descriptor Set using ImGUI's implementation
    tex_data->DS = (void *) ImGui_ImplVulkan_AddTexture(tex_data->ImageView,
                                                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    // Create Upload Buffer
    {
        VkBufferCreateInfo buffer_info = {};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = image_size;
        buffer_info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        buffer_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        err = vkCreateBuffer(m_Device, &buffer_info, m_Allocator, &tex_data->UploadBuffer);
        check_vk_result(err);
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(m_Device, tex_data->UploadBuffer, &req);
        VkMemoryAllocateInfo alloc_info = {};
        alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        alloc_info.allocationSize = req.size;
        alloc_info.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
        err = vkAllocateMemory(m_Device, &alloc_info, m_Allocator, &tex_data->UploadBufferMemory);
        check_vk_result(err);
        err = vkBindBufferMemory(m_Device, tex_data->UploadBuffer, tex_data->UploadBufferMemory, 0);
        check_vk_result(err);
    }

    // Upload to Buffer:
    {
        void *map = NULL;
        err = vkMapMemory(m_Device, tex_data->UploadBufferMemory, 0, image_size, 0, &map);
        check_vk_result(err);
        memcpy(map, pixel_data, image_size);
        VkMappedMemoryRange range[1] = {};
        range[0].sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
        range[0].memory = tex_data->UploadBufferMemory;
        range[0].size = image_size;
        err = vkFlushMappedMemoryRanges(m_Device, 1, range);
        check_vk_result(err);
        vkUnmapMemory(m_Device, tex_data->UploadBufferMemory);
    }

    // Create a command buffer that will perform following steps when hit in the command queue.
    // TODO: this works in the example, but may need input if this is an acceptable way to access the pool/create the command buffer.
    VkCommandPool command_pool = wd->Frames[wd->FrameIndex].CommandPool;
    VkCommandBuffer command_buffer;
    {
        VkCommandBufferAllocateInfo alloc_info{};
        alloc_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        alloc_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        alloc_info.commandPool = command_pool;
        alloc_info.commandBufferCount = 1;

        err = vkAllocateCommandBuffers(m_Device, &alloc_info, &command_buffer);
        check_vk_result(err);

        VkCommandBufferBeginInfo begin_info = {};
        begin_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin_info.flags |= VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        err = vkBeginCommandBuffer(command_buffer, &begin_info);
        check_vk_result(err);
    }

    // Copy to Image
    {
        VkImageMemoryBarrier copy_barrier[1] = {};
        copy_barrier[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        copy_barrier[0].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        copy_barrier[0].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        copy_barrier[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        copy_barrier[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        copy_barrier[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        copy_barrier[0].image = tex_data->Image;
        copy_barrier[0].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy_barrier[0].subresourceRange.levelCount = 1;
        copy_barrier[0].subresourceRange.layerCount = 1;
        vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL,
                             0,
                             NULL, 1, copy_barrier);

        VkBufferImageCopy region = {};
        region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        region.imageSubresource.layerCount = 1;
        region.imageExtent.width = tex_data->Width;
        region.imageExtent.height = tex_data->Height;
        region.imageExtent.depth = 1;
        vkCmdCopyBufferToImage(command_buffer, tex_data->UploadBuffer, tex_data->Image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

        VkImageMemoryBarrier use_barrier[1] = {};
        use_barrier[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        use_barrier[0].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        use_barrier[0].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        use_barrier[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        use_barrier[0].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        use_barrier[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        use_barrier[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        use_barrier[0].image = tex_data->Image;
        use_barrier[0].subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        use_barrier[0].subresourceRange.levelCount = 1;
        use_barrier[0].subresourceRange.layerCount = 1;
        vkCmdPipelineBarrier(command_buffer, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0,
                             0, NULL, 0, NULL, 1, use_barrier);
    }

    // End command buffer
    {
        VkSubmitInfo end_info = {};
        end_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        end_info.commandBufferCount = 1;
        end_info.pCommandBuffers = &command_buffer;
        err = vkEndCommandBuffer(command_buffer);
        check_vk_result(err);
        err = vkQueueSubmit(m_Queue, 1, &end_info, VK_NULL_HANDLE);
        check_vk_result(err);
        err = vkDeviceWaitIdle(m_Device);
        check_vk_result(err);
    }

    return tex_data;
}

void VulkanGraphics::RemoveTexture(BaseTexData *tex) {
    auto *tex_data = (VulkanTextureData *) (tex);
    vkFreeMemory(m_Device, tex_data->UploadBufferMemory, nullptr);
    vkDestroyBuffer(m_Device, tex_data->UploadBuffer, nullptr);
    vkDestroySampler(m_Device, tex_data->Sampler, nullptr);
    vkDestroyImageView(m_Device, tex_data->ImageView, nullptr);
    vkDestroyImage(m_Device, tex_data->Image, nullptr);
    vkFreeMemory(m_Device, tex_data->ImageMemory, nullptr);
    ImGui_ImplVulkan_RemoveTexture((VkDescriptorSet) tex_data->DS);
    delete tex_data;
}

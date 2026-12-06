/* TEXT_INJECTOR:BEGIN */
/*此源码完全免费，请勿被骗
看到不加群死全家@WanMiankernel
q群 1105344707
晚宀宝宝
当前注入时间：2026-09-05 12:09:45（北京时间）
*/
/* TEXT_INJECTOR:END */
//
// Created by ITEK on 2024/2/3.
//

#ifndef ANDROIDIMGUI_VULKANGRAPHICS_H
#define ANDROIDIMGUI_VULKANGRAPHICS_H


#include <memory>
#include "vulkan_wrapper.h"
#include "AndroidImgui.h"
#include "imgui_impl_vulkan.h"

class VulkanGraphics : public AndroidImgui {
private:
    struct VulkanTextureData : BaseTexData {
        VkImageView ImageView = VK_NULL_HANDLE;
        VkImage Image = VK_NULL_HANDLE;
        VkDeviceMemory ImageMemory = VK_NULL_HANDLE;
        VkSampler Sampler = VK_NULL_HANDLE;
        VkBuffer UploadBuffer = VK_NULL_HANDLE;
        VkDeviceMemory UploadBufferMemory = VK_NULL_HANDLE;
    };

    VkAllocationCallbacks *m_Allocator = nullptr;
    VkInstance m_Instance = VK_NULL_HANDLE;
    VkPhysicalDevice m_PhysicalDevice = VK_NULL_HANDLE;
    VkDevice m_Device = VK_NULL_HANDLE;
    uint32_t m_QueueFamily = (uint32_t) -1;
    VkQueue m_Queue = VK_NULL_HANDLE;
    VkDebugReportCallbackEXT m_DebugReport = VK_NULL_HANDLE;
    VkPipelineCache m_PipelineCache = VK_NULL_HANDLE;
    VkDescriptorPool m_DescriptorPool = VK_NULL_HANDLE;

    std::unique_ptr<ImGui_ImplVulkanH_Window> wd{};
    int m_MinImageCount = 2;
    bool m_SwapChainRebuild = false;

    int m_LastWidth = 0;
    int m_LastHeight = 0;

    // 首帧提交监视：surface 被系统回收（旋转/切前后台）后，acquire 与 present
    // 都会稳定失败。连续失败到阈值就判死，由上层换新窗口重建，不宕进程。
    int m_ConsecutiveFailures = 0;
    static constexpr int kMaxConsecutiveFailures = 90;

    bool m_Alive = false;          // 设备与交换链是否处于可用状态
    bool m_DeviceLost = false;     // 设备丢失 / OOM，需要整条链路重建
    bool m_BackendReady = false;   // ImGui Vulkan 后端是否已 Init，SetMinImageCount 不能提前调用

    // 记录一次失败；到阈值后把 m_Alive 置 false，渲染循环据此停手。
    void NoteFailure(VkResult err);
    void NoteSuccess() { m_ConsecutiveFailures = 0; }

    bool EnsureSwapChain(int width, int height);
public:
    VulkanGraphics() {
		snprintf(RenderName, sizeof(RenderName), "Vulkan");
    }
    bool Create() override;

    void Setup() override;

    void PrepareFrame(bool resize) override;

    void Render(ImDrawData *drawData) override;

    void PrepareShutdown() override;

    void Cleanup() override;

    // 旋转专用：拆掉 surface 与交换链，保留 instance/device/描述符池与
    // ImGui 上下文，随后用 AttachWindow 绑到新窗口。
    bool ReleaseWindow() override;

    bool AttachWindow(ANativeWindow *window, float width, float height) override;

    BaseTexData *LoadTexture(BaseTexData *tex_data, void *pixel_data) override;

    void RemoveTexture(BaseTexData *tex_data) override;

    // 渲染链路是否仍然可用。false 表示需要上层重建 overlay。
    // 三个条件缺一不可：设备没丢、交换链还活、ImGui context 还在。
    bool Healthy() const override { return m_Ready && m_Alive && !m_DeviceLost; }

private:
    VkPhysicalDevice SetupVulkan_SelectPhysicalDevice();

    uint32_t findMemoryType(uint32_t type_filter, VkMemoryPropertyFlags properties);
};

#endif //ANDROIDIMGUI_VULKANGRAPHICS_H

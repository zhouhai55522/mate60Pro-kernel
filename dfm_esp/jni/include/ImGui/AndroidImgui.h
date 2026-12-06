/* TEXT_INJECTOR:BEGIN */
/*此源码完全免费，请勿被骗
看到不加群死全家@WanMiankernel
q群 1105344707
晚宀宝宝
当前注入时间：2026-09-05 12:09:45（北京时间）
*/
/* TEXT_INJECTOR:END */
#ifndef ANDROIDIMGUI_ANDROIDIMGUI_H
#define ANDROIDIMGUI_ANDROIDIMGUI_H

#include <memory>
#include <functional>
#include <vector>


struct ANativeWindow;
struct ImDrawData;

struct BaseTexData {
    void *DS = nullptr;
    int Width = 0;
    int Height = 0;
    int Channels = 0;

    BaseTexData() = default;

    BaseTexData(BaseTexData &other) = default;
};

struct TextureInfo {
    unsigned long long DS = 0;
    int w;
    int h;
};

struct TextureInfo_gif {
    unsigned long long *DS = nullptr;
    int *delays;
    int frames;
    int w;
    int h;
};

class AndroidImgui {
protected:
    ANativeWindow *m_Window;
    float m_Width;
    float m_Height;

    std::vector<BaseTexData *> m_Textures;

    // 渲染链是否处于「可以安全调用 ImGui」的状态。
    // Init_Render 全程成功、且 Shutdown 尚未开始，才为 true。
    bool m_Ready = false;
    bool m_BackendInited = false;   // 后端 Init 过，Shutdown 才有对应物
    bool m_ShuttingDown = false;    // 防重入

public:
    char RenderName[16];

public:
    AndroidImgui() = default;

    virtual ~AndroidImgui() = default;

    bool Init_Render(ANativeWindow *window, float width, float height);

    // 只把渲染链重新绑到新的 ANativeWindow 上，保留 ImGui 上下文、字体图集
    // 与设备对象。旋转 / surface 被系统回收后走这里，避免整条链路推倒重来。
    // 返回 false 表示这条链路已经不可用，调用方应销毁后重新 Init_Render。
    bool RebindWindow(ANativeWindow *window, float width, float height);

    void NewFrame(bool resize = false);

    void EndFrame();

    void Shutdown();

    TextureInfo LoadTextureFromFile(const char *filepath);

    TextureInfo LoadTextureFromMemory(void *data, int len);
    TextureInfo_gif LoadTextureFromMemory_gif(void *data, int len);

    void DeleteTexture(BaseTexData *tex_data);

    // 链路是否可用；false 时上层应销毁重建。
    // 既要设备/交换链活着，也要 ImGui context 活着——两者缺一，
    // 任何一步 ImGui 调用都会在 -DNDEBUG 下变成空指针解引用。
    virtual bool Healthy() const { return m_Ready; }

    // 渲染链是否已经 Init 成功过（用于上层判断能否重绑而非重建）。
    bool Ready() const { return m_Ready; }

private:
    TextureInfo LoadTextureData(const std::function<unsigned char *(BaseTexData *)> &loadFunc);

    virtual bool Create() = 0;

    virtual void Setup() = 0;

    virtual void PrepareFrame(bool resize) = 0;

    virtual void Render(ImDrawData *drawData) = 0;

    virtual void PrepareShutdown() = 0;

    // 释放窗口相关内容（surface / swapchain / framebuffer），但保留设备与
    // ImGui 上下文，供 RebindWindow 复用。默认退化成完整关闭。
    virtual bool ReleaseWindow() { PrepareShutdown(); return true; }

    // 用新的 ANativeWindow 重建窗口相关资源。默认不支持，返回 false。
    virtual bool AttachWindow(ANativeWindow *, float, float) { return false; }

    virtual void Cleanup() = 0;

    virtual BaseTexData *LoadTexture(BaseTexData *tex_data, void *pixel_data) = 0;

    virtual void RemoveTexture(BaseTexData *tex_data) = 0;
};


#endif //ANDROIDIMGUI_ANDROIDIMGUI_H

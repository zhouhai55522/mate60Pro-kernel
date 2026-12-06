/* TEXT_INJECTOR:BEGIN */
/*此源码完全免费，请勿被骗
看到不加群死全家@WanMiankernel
q群 1105344707
晚宀宝宝
当前注入时间：2026-09-05 12:09:45（北京时间）
*/
/* TEXT_INJECTOR:END */
#include <android/native_window.h>
#include "AndroidImgui.h"
#include "imgui.h"
#include "my_imgui_impl_android.h"
#include "stb_image.h"

bool AndroidImgui::Init_Render(ANativeWindow *window, float width, float height) {
    if (window == nullptr) return false;
    if (window == m_Window && m_Ready) return true;

    // 重复 Init 会把旧 context 连同后端一起漏掉，先收干净。
    if (m_Window != nullptr) {
        Shutdown();
    }

    m_Ready = false;
    m_Window = window;
    m_Width = width;
    m_Height = height;
    ANativeWindow_acquire(window);
    if (!Create()) {
        // 渲染链没建起来：把引用还回去，返回 false 让上层决定怎么退让，
        // 不能让半初始化的对象继续被 NewFrame/Render 使用。
        // 注意 GImGui 此刻仍是 NULL，任何 ImGui:: 调用都会段错误。
        ANativeWindow_release(window);
        m_Window = nullptr;
        return false;
    }

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    if (ImGui::GetCurrentContext() == nullptr) {
        Cleanup();
        ANativeWindow_release(window);
        m_Window = nullptr;
        return false;
    }
    ImGuiIO &io = ImGui::GetIO();

    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.DisplaySize = {width, height};
    My_ImGui_ImplAndroid_Init(window);

    Setup();
    m_BackendInited = true;
    m_Ready = true;
    return true;
}

bool AndroidImgui::RebindWindow(ANativeWindow *window, float width, float height) {
    if (window == nullptr) return false;
    if (m_Window == window) return true;
    // 没有活着的 context 就不叫「重绑」，交给上层走完整重建。
    if (!m_Ready || ImGui::GetCurrentContext() == nullptr) return false;
    if (!m_BackendInited) return false;

    // 交给子类前先把平台后端指到新窗口：即使后面 Vulkan 侧失败，
    // NewFrame 读到的也是有效窗口而不是已释放的旧指针。
    My_ImGui_ImplAndroid_SetWindow(window);
    ImGuiIO &io = ImGui::GetIO();
    if (width > 0.0f && height > 0.0f) io.DisplaySize = {width, height};

    // 纹理绑定在旧设备/描述符池上，换窗口后全部失效，先清掉引用。
    m_Textures.clear();

    if (!ReleaseWindow()) {
        // 窗口资源没拆干净，再往下走就是在新 surface 上画旧 swapchain。
        // 交给上层整体重建。
        m_Ready = false;
        return false;
    }

    if (m_Window != nullptr) {
        ANativeWindow_release(m_Window);
        m_Window = nullptr;
    }
    m_Window = window;
    m_Width = width;
    m_Height = height;
    ANativeWindow_acquire(window);

    if (!AttachWindow(window, width, height)) {
        m_Ready = false;
        return false;
    }
    m_Ready = true;
    return true;
}

void AndroidImgui::NewFrame(bool resize) {
    // 渲染链没起来 / 旋转重绑失败 / 刚 Shutdown 过：GImGui 可能是 NULL，
    // -DNDEBUG 下 IM_ASSERT 不拦，直接进 ImGui::NewFrame() 就是空指针写。
    if (!m_Ready || ImGui::GetCurrentContext() == nullptr) return;
    PrepareFrame(resize);
    My_ImGui_ImplAndroid_NewFrame(resize);
    ImGui::NewFrame();
}

void AndroidImgui::EndFrame() {
    if (!m_Ready || ImGui::GetCurrentContext() == nullptr) return;
    ImGui::Render();
    Render(ImGui::GetDrawData());
}

void AndroidImgui::Shutdown() {
    if (m_ShuttingDown) return;
    m_ShuttingDown = true;
    m_Ready = false;

    // 纹理只能在后端和 context 都还在的时候删。
    if (ImGui::GetCurrentContext() != nullptr) {
        for (auto &texture: m_Textures) {
            RemoveTexture(texture);
        }
    }
    m_Textures.clear();

    if (m_BackendInited) {
        PrepareShutdown();
        m_BackendInited = false;
    }
    My_ImGui_ImplAndroid_Shutdown();
    if (ImGui::GetCurrentContext() != nullptr) {
        ImGui::DestroyContext();
    }
    Cleanup();
    if (m_Window != nullptr) {
        ANativeWindow_release(m_Window);
        m_Window = nullptr;
    }
    m_ShuttingDown = false;
}

TextureInfo AndroidImgui::LoadTextureData(const std::function<unsigned char *(BaseTexData *)> &loadFunc) {
    TextureInfo ret_data{0};
    BaseTexData tex_data{};

    tex_data.Channels = 4;
    unsigned char *image_data = loadFunc(&tex_data);
    if (image_data == nullptr)
        return ret_data;

    auto result = LoadTexture(&tex_data, image_data);

    stbi_image_free(image_data);

    if (result == nullptr) {
        return ret_data;
    }
    m_Textures.push_back(result);
    ret_data.DS = (unsigned long long)result->DS;
    ret_data.w = result->Width;
    ret_data.h = result->Height;
    //delete(result);
    return ret_data;
}

TextureInfo AndroidImgui::LoadTextureFromFile(const char *filepath) {
    return LoadTextureData([filepath](BaseTexData *tex_data) {
        return stbi_load(filepath, &tex_data->Width, &tex_data->Height, nullptr, tex_data->Channels);
    });
}

TextureInfo AndroidImgui::LoadTextureFromMemory(void *data, int len) {
    return LoadTextureData([data, len](BaseTexData *tex_data) {
        return stbi_load_from_memory((const stbi_uc *) data, len, &tex_data->Width, &tex_data->Height, nullptr, tex_data->Channels);
    });
}

TextureInfo_gif AndroidImgui::LoadTextureFromMemory_gif(void *data, int len) {
    int w, h, n;
    int *delays = NULL, frames = 0;
    TextureInfo_gif textureInfo_gif{0};

    constexpr int output_channels = 4;
    stbi_uc *gif_alldata = stbi_load_gif_from_memory(
            (const stbi_uc *) data, len, &delays, &w, &h, &frames, &n, output_channels);
    if (gif_alldata == nullptr || frames <= 0) {
        stbi_image_free(delays);
        return textureInfo_gif;
    }
    textureInfo_gif.DS = (unsigned long long *)malloc(sizeof(unsigned long long) * frames);
    if (textureInfo_gif.DS == nullptr) {
        stbi_image_free(gif_alldata);
        stbi_image_free(delays);
        return textureInfo_gif;
    }
    for (int vi = 0; vi < frames; vi++) {
        BaseTexData tex_data{};
        tex_data.Width = w;
        tex_data.Height = h;
        tex_data.Channels = output_channels;
        stbi_uc *image_data = gif_alldata + (vi * w * h * output_channels);
        auto result = LoadTexture(&tex_data, image_data);
        if (result != nullptr) {
            m_Textures.push_back(result);
            textureInfo_gif.DS[vi] = (unsigned long long)result->DS;
        } else {
            textureInfo_gif.DS[vi] = 0;
        }
    }
    stbi_image_free(gif_alldata);
    textureInfo_gif.w = w;
    textureInfo_gif.h = h;
    textureInfo_gif.frames = frames;
    textureInfo_gif.delays = delays;
    return textureInfo_gif;
}




void AndroidImgui::DeleteTexture(BaseTexData *tex_data) {
    RemoveTexture(tex_data);
    auto it = std::find(m_Textures.begin(), m_Textures.end(), tex_data);
    if (it != m_Textures.end()) {
        m_Textures.erase(it);
    }
}

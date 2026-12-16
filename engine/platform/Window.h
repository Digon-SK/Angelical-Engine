#pragma once
#include "core/Types.h"
#include <string>

struct GLFWwindow;

namespace hz {
struct WindowDesc {
    std::string title = "Angelical Engine";
    u32 width = 1600;
    u32 height = 900;
    bool fullscreen = false;
};

class Window : NonCopyable {
public:
    bool create(const WindowDesc& desc);
    void destroy();
    void pollEvents();
    bool shouldClose() const;
    void requestClose();
    void setTitle(const std::string& title);
    void toggleFullscreen();
    void setCursorCaptured(bool captured);
    bool cursorCaptured() const { return m_cursorCaptured; }

    // Tamano en pixeles del framebuffer (puede ser 0 al minimizar)
    u32 width() const { return m_width; }
    u32 height() const { return m_height; }
    bool consumeResized() {
        bool r = m_resized;
        m_resized = false;
        return r;
    }
    GLFWwindow* handle() const { return m_window; }

private:
    static void onFramebufferSize(GLFWwindow* w, int width, int height);
    GLFWwindow* m_window = nullptr;
    u32 m_width = 0, m_height = 0;
    bool m_resized = false;
    bool m_cursorCaptured = false;
    int m_windowedRect[4] = {100, 100, 1600, 900};
};
} // namespace hz

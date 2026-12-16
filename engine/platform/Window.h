#pragma once
#include "core/Types.h"
#include <string>

struct SDL_Window;
union SDL_Event;

namespace hz {
class Input;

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
    bool shouldClose() const { return m_shouldClose; }
    void requestClose() { m_shouldClose = true; }
    void setTitle(const std::string& title);
    void toggleFullscreen();
    void setCursorCaptured(bool captured);
    bool cursorCaptured() const { return m_cursorCaptured; }

    // Tamano en pixeles del framebuffer (0 al minimizar)
    u32 width() const { return m_minimized ? 0 : m_width; }
    u32 height() const { return m_minimized ? 0 : m_height; }
    bool consumeResized() {
        bool r = m_resized;
        m_resized = false;
        return r;
    }
    SDL_Window* handle() const { return m_window; }

    // Input que recibe los eventos de teclado y raton (Input::attach); nullptr = ninguno
    void setInput(Input* input) { m_input = input; }

private:
    void handleEvent(const SDL_Event& e);
    SDL_Window* m_window = nullptr;
    Input* m_input = nullptr;
    u32 m_width = 0, m_height = 0;
    bool m_resized = false;
    bool m_minimized = false;
    bool m_shouldClose = false;
    bool m_cursorCaptured = false;
    bool m_vulkanLoaded = false;
};
} // namespace hz

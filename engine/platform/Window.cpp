#include "Window.h"
#include "Input.h"
#include "core/Log.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <cstdlib>

namespace hz {

// Pantalla completa exclusiva con la resolucion de escritorio del monitor de la ventana
static void setExclusiveFullscreenMode(SDL_Window* window) {
    SDL_DisplayID display = SDL_GetDisplayForWindow(window);
    if (!display) display = SDL_GetPrimaryDisplay();
    if (const SDL_DisplayMode* mode = SDL_GetDesktopDisplayMode(display))
        if (!SDL_SetWindowFullscreenMode(window, mode)) HZ_WARN("SDL: %s", SDL_GetError());
}

bool Window::create(const WindowDesc& desc) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        HZ_ERROR("SDL_Init: %s", SDL_GetError());
        return false;
    }
    if (!SDL_Vulkan_LoadLibrary(nullptr)) {
        HZ_ERROR("SDL: Vulkan no esta disponible en este sistema (%s)", SDL_GetError());
        SDL_Quit();
        return false;
    }
    m_vulkanLoaded = true;

    const bool noInput = std::getenv("HZ_NO_INPUT") != nullptr;
    if (noInput) SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, "0");  // capturas automaticas: no robar el foco al usuario

    // Oculta al crear: se coloca (y se pone en pantalla completa) antes de mostrarla
    const SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | SDL_WINDOW_HIDDEN;
    m_window = SDL_CreateWindow(desc.title.c_str(), int(desc.width), int(desc.height), flags);
    if (!m_window) {
        HZ_ERROR("SDL_CreateWindow: %s", SDL_GetError());
        destroy();
        return false;
    }
    if (desc.fullscreen) {
        setExclusiveFullscreenMode(m_window);
        SDL_SetWindowFullscreen(m_window, true);
    } else if (noInput) {
        SDL_SetWindowPosition(m_window, -4000, 60);  // fuera de la pantalla
    }
    SDL_ShowWindow(m_window);
    SDL_SyncWindow(m_window);  // aplica ya la pantalla completa / posicion pendientes

    int fw = 0, fh = 0;
    SDL_GetWindowSizeInPixels(m_window, &fw, &fh);
    m_width = u32(fw);
    m_height = u32(fh);
    m_resized = false;
    m_minimized = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_MINIMIZED) != 0;
    m_shouldClose = false;
    return true;
}

void Window::destroy() {
    if (m_window) SDL_DestroyWindow(m_window);
    m_window = nullptr;
    if (m_vulkanLoaded) SDL_Vulkan_UnloadLibrary();
    m_vulkanLoaded = false;
    SDL_Quit();
}

void Window::handleEvent(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: m_shouldClose = true; break;
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        m_width = u32(e.window.data1);
        m_height = u32(e.window.data2);
        m_resized = true;
        break;
    case SDL_EVENT_WINDOW_MINIMIZED:
        m_minimized = true;
        m_resized = true;
        break;
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_MAXIMIZED:
        if (m_minimized) {
            m_minimized = false;
            m_resized = true;
        }
        break;
    default: break;
    }
}

void Window::pollEvents() {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        handleEvent(e);
        if (m_input) m_input->handleEvent(e);
    }
}

void Window::setTitle(const std::string& title) { SDL_SetWindowTitle(m_window, title.c_str()); }

void Window::setCursorCaptured(bool captured) {
    m_cursorCaptured = captured;
    // Modo relativo: cursor oculto y confinado, movimiento crudo del raton (sin aceleracion)
    if (!SDL_SetWindowRelativeMouseMode(m_window, captured)) HZ_WARN("SDL: %s", SDL_GetError());
}

void Window::toggleFullscreen() {
    // SDL recuerda y restaura la posicion y el tamano de la ventana al salir de pantalla completa
    const bool fullscreen = (SDL_GetWindowFlags(m_window) & SDL_WINDOW_FULLSCREEN) != 0;
    if (!fullscreen) setExclusiveFullscreenMode(m_window);
    if (!SDL_SetWindowFullscreen(m_window, !fullscreen)) HZ_WARN("SDL: %s", SDL_GetError());
}
} // namespace hz

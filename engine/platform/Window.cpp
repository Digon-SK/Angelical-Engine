#include "Window.h"
#include "core/Log.h"
#include <GLFW/glfw3.h>
#include <cstdlib>

namespace hz {

void Window::onFramebufferSize(GLFWwindow* w, int width, int height) {
    auto* self = static_cast<Window*>(glfwGetWindowUserPointer(w));
    self->m_width = u32(width);
    self->m_height = u32(height);
    self->m_resized = true;
}

bool Window::create(const WindowDesc& desc) {
    glfwSetErrorCallback([](int code, const char* msg) { HZ_ERROR("GLFW %d: %s", code, msg); });
    if (!glfwInit()) return false;
    if (!glfwVulkanSupported()) {
        HZ_ERROR("GLFW: Vulkan no esta disponible en este sistema");
        return false;
    }
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    if (std::getenv("HZ_NO_INPUT")) {  // capturas automaticas: no robar el foco al usuario
        glfwWindowHint(GLFW_FOCUS_ON_SHOW, GLFW_FALSE);
        glfwWindowHint(GLFW_FOCUSED, GLFW_FALSE);
    }
    GLFWmonitor* monitor = desc.fullscreen ? glfwGetPrimaryMonitor() : nullptr;
    int w = int(desc.width), h = int(desc.height);
    if (monitor) {
        const GLFWvidmode* mode = glfwGetVideoMode(monitor);
        w = mode->width;
        h = mode->height;
    }
    m_window = glfwCreateWindow(w, h, desc.title.c_str(), monitor, nullptr);
    if (!m_window) return false;
    if (std::getenv("HZ_NO_INPUT") && !monitor) glfwSetWindowPos(m_window, -4000, 60);  // fuera de la pantalla
    glfwSetWindowUserPointer(m_window, this);
    glfwSetFramebufferSizeCallback(m_window, onFramebufferSize);
    int fw, fh;
    glfwGetFramebufferSize(m_window, &fw, &fh);
    m_width = u32(fw);
    m_height = u32(fh);
    if (glfwRawMouseMotionSupported()) glfwSetInputMode(m_window, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
    return true;
}

void Window::destroy() {
    if (m_window) glfwDestroyWindow(m_window);
    m_window = nullptr;
    glfwTerminate();
}

void Window::pollEvents() { glfwPollEvents(); }
bool Window::shouldClose() const { return glfwWindowShouldClose(m_window); }
void Window::requestClose() { glfwSetWindowShouldClose(m_window, GLFW_TRUE); }
void Window::setTitle(const std::string& title) { glfwSetWindowTitle(m_window, title.c_str()); }

void Window::setCursorCaptured(bool captured) {
    m_cursorCaptured = captured;
    glfwSetInputMode(m_window, GLFW_CURSOR, captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
}

void Window::toggleFullscreen() {
    if (glfwGetWindowMonitor(m_window)) {
        glfwSetWindowMonitor(m_window, nullptr, m_windowedRect[0], m_windowedRect[1], m_windowedRect[2],
                             m_windowedRect[3], 0);
    } else {
        glfwGetWindowPos(m_window, &m_windowedRect[0], &m_windowedRect[1]);
        glfwGetWindowSize(m_window, &m_windowedRect[2], &m_windowedRect[3]);
        GLFWmonitor* monitor = glfwGetPrimaryMonitor();
        const GLFWvidmode* mode = glfwGetVideoMode(monitor);
        glfwSetWindowMonitor(m_window, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
    }
}
} // namespace hz

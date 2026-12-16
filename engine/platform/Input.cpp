#include "Input.h"
#include <GLFW/glfw3.h>
#include <cstring>

namespace hz {
static Input* g_input = nullptr;

void Input::attach(GLFWwindow* window) {
    g_input = this;
    glfwSetKeyCallback(window, onKey);
    glfwSetMouseButtonCallback(window, onMouseButton);
    glfwSetCursorPosCallback(window, onCursor);
    glfwSetScrollCallback(window, onScroll);
}

void Input::beginFrame() {
    std::memcpy(m_prevKeys, m_keys, sizeof(m_keys));
    std::memcpy(m_prevMouse, m_mouse, sizeof(m_mouse));
    m_mouseDelta = glm::vec2(0.0f);
    m_scroll = 0.0f;
}

void Input::onKey(GLFWwindow*, int key, int, int action, int) {
    if (!g_input || key < 0 || key >= kMaxKeys) return;
    if (action == GLFW_PRESS) g_input->m_keys[key] = true;
    else if (action == GLFW_RELEASE) g_input->m_keys[key] = false;
}
void Input::onMouseButton(GLFWwindow*, int button, int action, int) {
    if (!g_input || button < 0 || button >= 8) return;
    g_input->m_mouse[button] = action == GLFW_PRESS;
}
void Input::onCursor(GLFWwindow*, double x, double y) {
    if (!g_input) return;
    glm::dvec2 p(x, y);
    if (g_input->m_firstCursor) {
        g_input->m_lastCursor = p;
        g_input->m_firstCursor = false;
    }
    g_input->m_mouseDelta += glm::vec2(p - g_input->m_lastCursor);
    g_input->m_lastCursor = p;
}
void Input::onScroll(GLFWwindow*, double, double dy) {
    if (g_input) g_input->m_scroll += float(dy);
}
} // namespace hz

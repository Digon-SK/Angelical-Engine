#pragma once
#include "core/Types.h"
#include <glm/vec2.hpp>

struct GLFWwindow;

namespace hz {
// Codigos de tecla = codigos GLFW (GLFW_KEY_*)
class Input {
public:
    void attach(GLFWwindow* window);
    void beginFrame();  // llamar antes de pollEvents

    bool down(int key) const { return !blocked && rawDown(key); }
    bool pressed(int key) const { return !blocked && rawPressed(key); }
    bool mouseDown(int button) const { return !blocked && button >= 0 && button < 8 && m_mouse[button]; }
    bool mousePressed(int button) const { return !blocked && button >= 0 && button < 8 && m_mouse[button] && !m_prevMouse[button]; }
    glm::vec2 mouseDelta() const { return blocked ? glm::vec2(0.0f) : m_mouseDelta; }

    // Herramientas (menu de depuracion): con 'blocked' el juego no ve teclado ni raton; las
    // herramientas leen el estado real con rawDown/rawPressed
    bool blocked = false;
    bool rawDown(int key) const { return key >= 0 && key < kMaxKeys && m_keys[key]; }
    bool rawPressed(int key) const { return key >= 0 && key < kMaxKeys && m_keys[key] && !m_prevKeys[key]; }
    // Posicion del cursor en pixeles de la ventana (origen arriba-izquierda)
    glm::vec2 mousePos() const { return glm::vec2(m_lastCursor); }
    float scrollDelta() const { return blocked ? 0.0f : m_scroll; }

    // Inyeccion de entrada (pruebas automaticas, repeticiones, mandos virtuales): llamar despues de pollEvents
    void injectKey(int key, bool isDown) { if (key >= 0 && key < kMaxKeys) m_keys[key] = isDown; }
    void injectMouseButton(int button, bool isDown) { if (button >= 0 && button < 8) m_mouse[button] = isDown; }
    void injectMouseDelta(const glm::vec2& d) { m_mouseDelta += d; }
    void injectScroll(float d) { m_scroll += d; }

private:
    static constexpr int kMaxKeys = 512;
    static void onKey(GLFWwindow* w, int key, int scancode, int action, int mods);
    static void onMouseButton(GLFWwindow* w, int button, int action, int mods);
    static void onCursor(GLFWwindow* w, double x, double y);
    static void onScroll(GLFWwindow* w, double dx, double dy);

    bool m_keys[kMaxKeys] = {};
    bool m_prevKeys[kMaxKeys] = {};
    bool m_mouse[8] = {};
    bool m_prevMouse[8] = {};
    glm::dvec2 m_lastCursor{0.0};
    bool m_firstCursor = true;
    glm::vec2 m_mouseDelta{0.0f};
    float m_scroll = 0.0f;
};
} // namespace hz

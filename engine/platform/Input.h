#pragma once
#include "core/Types.h"
#include "platform/KeyCodes.h"
#include <glm/vec2.hpp>

union SDL_Event;

namespace hz {
class Window;

// Codigos de tecla = hz::Key::* (mismos valores que GLFW_KEY_*); botones = hz::MouseButton::*
class Input {
public:
    void attach(Window& window);  // la ventana reenvia sus eventos de teclado y raton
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
    // Posicion del cursor en coordenadas de la ventana (origen arriba-izquierda)
    glm::vec2 mousePos() const { return m_cursor; }
    float scrollDelta() const { return blocked ? 0.0f : m_scroll; }

    // Inyeccion de entrada (pruebas automaticas, repeticiones, mandos virtuales): llamar despues de pollEvents
    void injectKey(int key, bool isDown) { if (key >= 0 && key < kMaxKeys) m_keys[key] = isDown; }
    void injectMouseButton(int button, bool isDown) { if (button >= 0 && button < 8) m_mouse[button] = isDown; }
    void injectMouseDelta(const glm::vec2& d) { m_mouseDelta += d; }
    void injectScroll(float d) { m_scroll += d; }

    // Lo llama Window::pollEvents con cada evento de SDL
    void handleEvent(const SDL_Event& e);

private:
    static constexpr int kMaxKeys = 512;

    bool m_keys[kMaxKeys] = {};
    bool m_prevKeys[kMaxKeys] = {};
    bool m_mouse[8] = {};
    bool m_prevMouse[8] = {};
    glm::vec2 m_cursor{0.0f};
    glm::vec2 m_mouseDelta{0.0f};
    float m_scroll = 0.0f;
};
} // namespace hz

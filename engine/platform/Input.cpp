#include "Input.h"
#include "Window.h"
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_video.h>
#include <cstring>

namespace hz {

// Scancode de SDL (tecla fisica) -> codigo hz::Key
static int toKey(SDL_Scancode sc) {
    if (sc >= SDL_SCANCODE_A && sc <= SDL_SCANCODE_Z) return Key::A + (sc - SDL_SCANCODE_A);
    if (sc >= SDL_SCANCODE_1 && sc <= SDL_SCANCODE_9) return Key::Num1 + (sc - SDL_SCANCODE_1);
    if (sc >= SDL_SCANCODE_F1 && sc <= SDL_SCANCODE_F12) return Key::F1 + (sc - SDL_SCANCODE_F1);
    if (sc >= SDL_SCANCODE_F13 && sc <= SDL_SCANCODE_F24) return Key::F13 + (sc - SDL_SCANCODE_F13);
    if (sc >= SDL_SCANCODE_KP_1 && sc <= SDL_SCANCODE_KP_9) return Key::Kp1 + (sc - SDL_SCANCODE_KP_1);
    switch (sc) {
    case SDL_SCANCODE_0: return Key::Num0;
    case SDL_SCANCODE_RETURN: return Key::Enter;
    case SDL_SCANCODE_ESCAPE: return Key::Escape;
    case SDL_SCANCODE_BACKSPACE: return Key::Backspace;
    case SDL_SCANCODE_TAB: return Key::Tab;
    case SDL_SCANCODE_SPACE: return Key::Space;
    case SDL_SCANCODE_MINUS: return Key::Minus;
    case SDL_SCANCODE_EQUALS: return Key::Equal;
    case SDL_SCANCODE_LEFTBRACKET: return Key::LeftBracket;
    case SDL_SCANCODE_RIGHTBRACKET: return Key::RightBracket;
    case SDL_SCANCODE_BACKSLASH: return Key::Backslash;
    case SDL_SCANCODE_NONUSHASH: return Key::World1;
    case SDL_SCANCODE_SEMICOLON: return Key::Semicolon;
    case SDL_SCANCODE_APOSTROPHE: return Key::Apostrophe;
    case SDL_SCANCODE_GRAVE: return Key::GraveAccent;
    case SDL_SCANCODE_COMMA: return Key::Comma;
    case SDL_SCANCODE_PERIOD: return Key::Period;
    case SDL_SCANCODE_SLASH: return Key::Slash;
    case SDL_SCANCODE_NONUSBACKSLASH: return Key::World2;
    case SDL_SCANCODE_CAPSLOCK: return Key::CapsLock;
    case SDL_SCANCODE_PRINTSCREEN: return Key::PrintScreen;
    case SDL_SCANCODE_SCROLLLOCK: return Key::ScrollLock;
    case SDL_SCANCODE_PAUSE: return Key::Pause;
    case SDL_SCANCODE_INSERT: return Key::Insert;
    case SDL_SCANCODE_HOME: return Key::Home;
    case SDL_SCANCODE_PAGEUP: return Key::PageUp;
    case SDL_SCANCODE_DELETE: return Key::Delete;
    case SDL_SCANCODE_END: return Key::End;
    case SDL_SCANCODE_PAGEDOWN: return Key::PageDown;
    case SDL_SCANCODE_RIGHT: return Key::Right;
    case SDL_SCANCODE_LEFT: return Key::Left;
    case SDL_SCANCODE_DOWN: return Key::Down;
    case SDL_SCANCODE_UP: return Key::Up;
    case SDL_SCANCODE_NUMLOCKCLEAR: return Key::NumLock;
    case SDL_SCANCODE_KP_DIVIDE: return Key::KpDivide;
    case SDL_SCANCODE_KP_MULTIPLY: return Key::KpMultiply;
    case SDL_SCANCODE_KP_MINUS: return Key::KpSubtract;
    case SDL_SCANCODE_KP_PLUS: return Key::KpAdd;
    case SDL_SCANCODE_KP_ENTER: return Key::KpEnter;
    case SDL_SCANCODE_KP_0: return Key::Kp0;
    case SDL_SCANCODE_KP_PERIOD: return Key::KpDecimal;
    case SDL_SCANCODE_KP_EQUALS: return Key::KpEqual;
    case SDL_SCANCODE_APPLICATION: return Key::Menu;
    case SDL_SCANCODE_LCTRL: return Key::LeftControl;
    case SDL_SCANCODE_LSHIFT: return Key::LeftShift;
    case SDL_SCANCODE_LALT: return Key::LeftAlt;
    case SDL_SCANCODE_LGUI: return Key::LeftSuper;
    case SDL_SCANCODE_RCTRL: return Key::RightControl;
    case SDL_SCANCODE_RSHIFT: return Key::RightShift;
    case SDL_SCANCODE_RALT: return Key::RightAlt;
    case SDL_SCANCODE_RGUI: return Key::RightSuper;
    default: return Key::Unknown;
    }
}

// Boton de SDL (1 = izquierdo, 2 = central, 3 = derecho) -> hz::MouseButton (orden de GLFW)
static int toMouseButton(Uint8 button) {
    switch (button) {
    case SDL_BUTTON_LEFT: return MouseButton::Left;
    case SDL_BUTTON_RIGHT: return MouseButton::Right;
    case SDL_BUTTON_MIDDLE: return MouseButton::Middle;
    case SDL_BUTTON_X1: return MouseButton::X1;
    case SDL_BUTTON_X2: return MouseButton::X2;
    default: return int(button) - 1;
    }
}

void Input::attach(Window& window) { window.setInput(this); }

void Input::beginFrame() {
    std::memcpy(m_prevKeys, m_keys, sizeof(m_keys));
    std::memcpy(m_prevMouse, m_mouse, sizeof(m_mouse));
    m_mouseDelta = glm::vec2(0.0f);
    m_scroll = 0.0f;
}

void Input::handleEvent(const SDL_Event& e) {
    switch (e.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP: {
        const int key = toKey(e.key.scancode);
        if (key >= 0 && key < kMaxKeys) m_keys[key] = e.key.down;
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        const int b = toMouseButton(e.button.button);
        if (b >= 0 && b < 8) m_mouse[b] = e.button.down;
        break;
    }
    case SDL_EVENT_MOUSE_MOTION: {
        // SDL da el cursor en coordenadas de ventana; el motor (UI, mapa) trabaja en pixeles como con
        // GLFW: se escalan por la densidad de pixeles (1 salvo con escalado de pantalla en algunos SO).
        // En modo relativo (cursor capturado) xrel/yrel es movimiento crudo del raton: no se escala,
        // para no cambiar la sensibilidad de la camara.
        SDL_Window* w = SDL_GetWindowFromID(e.motion.windowID);
        const float density = w ? SDL_GetWindowPixelDensity(w) : 1.0f;
        const float scale = density > 0.0f ? density : 1.0f;
        const bool relative = w && SDL_GetWindowRelativeMouseMode(w);
        m_mouseDelta += glm::vec2(e.motion.xrel, e.motion.yrel) * (relative ? 1.0f : scale);
        m_cursor = glm::vec2(e.motion.x, e.motion.y) * scale;
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
        m_scroll += e.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -e.wheel.y : e.wheel.y;
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        // sin foco no llegan las teclas soltadas: no dejar teclas ni botones "pegados"
        std::memset(m_keys, 0, sizeof(m_keys));
        std::memset(m_mouse, 0, sizeof(m_mouse));
        break;
    default: break;
    }
}
} // namespace hz

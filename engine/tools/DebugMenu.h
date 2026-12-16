#pragma once
#include "core/MathUtil.h"
#include <functional>
#include <string>
#include <vector>

namespace hz {
class Engine;

// Menu de depuracion en el juego (Ctrl+M). Paginas:
//  - Efectos: bloom (modos, filtro de color PS2), trails, gradacion y resto del post-procesado
//  - Luz y MatFX: refuerzos de luz, niebla, oclusion y escalas globales de MatFX
//  - Timecyc: editor del ciclo de tiempo por franjas horarias (como el timecyc de los sandbox de la
//    epoca): cada franja guarda sol, ambiente, niebla, exposicion, cielo pintado y filtro de color
// Solo teclado: flechas arriba/abajo eligen, izquierda/derecha cambian (Mayus x10, Alt x0,1),
// Intro ejecuta acciones o alterna, RePag/AvPag cambian de pagina, Ctrl+S guarda, Ctrl+M o Esc cierran.
// Mientras esta abierto el juego no recibe teclado ni raton (Input::blocked).
class DebugMenu {
public:
    void init(Engine& e);
    void update(Engine& e, float dt);
    void draw(Engine& e);
    bool isOpen() const { return m_open; }

    // Guardado (tambien lo usan las acciones del menu)
    bool saveEffects(Engine& e);
    bool saveTimeCycle(Engine& e);
    // Tabla por defecto: una franja por hora con los valores del cielo fisico
    static void generateTimeCycle(Engine& e);

private:
    struct Item {
        enum Kind { Header, Float, Bool, Choice, Color, Action } kind = Header;
        std::string label;
        float* f = nullptr;
        float lo = 0.0f, hi = 1.0f, step = 0.01f;
        bool relative = false;  // el paso multiplica (valores que abarcan ordenes de magnitud)
        bool wrap = false;
        bool* b = nullptr;
        int* i = nullptr;
        int count = 0;
        std::function<std::string(int)> name;
        vec3* c = nullptr;      // Color: izquierda/derecha escalan la intensidad
        std::function<void()> action;
        std::function<void()> changed;
    };

    void build(Engine& e, std::vector<Item>& items);
    void buildEffects(Engine& e, std::vector<Item>& items);
    void buildLight(Engine& e, std::vector<Item>& items);
    void buildTimeCycle(Engine& e, std::vector<Item>& items);
    void adjust(Item& it, float dir, float mult);
    void selectKey(Engine& e, int index);
    void status(const std::string& msg) { m_status = msg; m_statusTime = 4.0f; }
    bool repeat(Engine& e, int key, float dt, float& timer);

    bool m_open = false;
    bool m_unblockNext = false;  // el frame en que se cierra, la tecla M no debe llegar al juego
    int m_page = 0;
    int m_sel[3] = {1, 1, 1};
    int m_scroll[3] = {0, 0, 0};
    int m_key = 0;               // franja del timecyc que se edita
    bool m_prevPaused = false;
    float m_repUp = 0, m_repDown = 0, m_repLeft = 0, m_repRight = 0;
    std::string m_status;
    float m_statusTime = 0.0f;
    std::vector<Item> m_items;
};
} // namespace hz

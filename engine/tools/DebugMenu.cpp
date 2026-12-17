#include "DebugMenu.h"
#include "Engine.h"
#include "core/Log.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

namespace hz {
namespace {
std::string fmt(const char* f, ...) {
    char buf[256];
    va_list a;
    va_start(a, f);
    std::vsnprintf(buf, sizeof(buf), f, a);
    va_end(a);
    return buf;
}
std::string num(float v) {
    const float a = std::abs(v);
    if (a != 0.0f && a < 0.01f) return fmt("%.6f", v);
    if (a >= 100.0f) return fmt("%.1f", v);
    return fmt("%.3f", v);
}
// rutas largas (HZ_INI de pruebas): solo el nombre del archivo
std::string shortPath(const std::string& p) {
    return p.size() <= 28 ? p : std::filesystem::path(p).filename().string();
}
std::string iniFloat(float v) { return fmt("%.5g", v); }
std::string hourText(float h) {
    h = std::fmod(std::fmod(h, 24.0f) + 24.0f, 24.0f);
    int m = int(std::lround(h * 60.0f)) % (24 * 60);
    return fmt("%02d:%02d", m / 60, m % 60);
}
// Copia el archivo guardado al arbol de fuentes (assets/ y engine.ini se copian a build/bin al
// configurar: sin esto, la siguiente configuracion de CMake pisaria lo guardado)
void mirrorToSource(const std::string& rel, const std::function<bool(const std::string&)>& write) {
#ifdef HZ_SOURCE_DIR
    const std::filesystem::path src = std::filesystem::path(HZ_SOURCE_DIR) / rel;
    std::error_code ec;
    if (!std::filesystem::exists(src.parent_path(), ec)) return;
    if (std::filesystem::equivalent(src, std::filesystem::path(rel), ec)) return;
    write(src.string());
#else
    (void)rel;
    (void)write;
#endif
}
} // namespace

void DebugMenu::init(Engine& e) {
    // pruebas: HZ_DEBUG_MENU=0|1|2 abre el menu en esa pagina al arrancar
    if (const char* p = std::getenv("HZ_DEBUG_MENU")) {
        m_open = true;
        m_page = std::clamp(std::atoi(p), 0, 2);
        if (const char* s = std::getenv("HZ_DEBUG_MENU_SEL")) m_sel[m_page] = std::max(0, std::atoi(s));
        m_prevPaused = e.dayNight.paused;
        if (m_page == 2) selectKey(e, m_key);
        // pruebas del guardado (con HZ_INI y HZ_TIMECYC apuntando a copias)
        if (std::getenv("HZ_DEBUG_MENU_SAVE")) {
            const bool a = saveEffects(e), b = saveTimeCycle(e);
            status(a && b ? "Guardado: " + e.iniPath + " y " + e.timeCyclePath : "ERROR al guardar");
        }
    }
}

void DebugMenu::generateTimeCycle(Engine& e) {
    e.timeCycle.keys.clear();
    for (int h = 0; h < 24; ++h) e.timeCycle.keys.push_back(e.dayNight.physicalKey(float(h)));
    e.timeCycle.enabled = true;
}

bool DebugMenu::saveEffects(Engine& e) {
    const RenderSettings& s = e.settings;
    const PostSettings& p = s.post;
    auto b = [](bool v) { return std::string(v ? "true" : "false"); };
    const std::vector<std::pair<std::string, std::string>> kv = {
        {"post.bloom", std::to_string(int(p.bloom))},
        {"post.vc_glow", iniFloat(p.vcGlow)},
        {"post.vc_tint_r", iniFloat(p.vcTint[0])},
        {"post.vc_tint_g", iniFloat(p.vcTint[1])},
        {"post.vc_tint_b", iniFloat(p.vcTint[2])},
        {"post.ico_diffusion", iniFloat(p.icoDiffusion)},
        {"post.glare", b(p.glare)},
        {"post.glare_intensity", iniFloat(p.glareIntensity)},
        {"post.glare_threshold", iniFloat(p.glareThreshold)},
        {"post.ico_tint_r", iniFloat(p.icoTint[0])},
        {"post.ico_tint_g", iniFloat(p.icoTint[1])},
        {"post.ico_tint_b", iniFloat(p.icoTint[2])},
        {"post.ico_gain_r", iniFloat(p.icoGain[0])},
        {"post.ico_gain_g", iniFloat(p.icoGain[1])},
        {"post.ico_gain_b", iniFloat(p.icoGain[2])},
        {"post.vc_offset", iniFloat(p.vcOffset)},
        {"post.trails", b(p.trails)},
        {"post.trail_persistence", iniFloat(p.trailPersistence)},
        {"post.trails_reproject", iniFloat(p.trailsReproject)},
        {"post.trail_tint_r", iniFloat(p.trailTint[0])},
        {"render.painted_clouds", b(s.paintedClouds)},
        {"render.vol_clouds", b(s.volClouds.enabled)},
        {"render.vol_cloud_base", iniFloat(s.volClouds.base)},
        {"render.vol_cloud_top", iniFloat(s.volClouds.top)},
        {"render.vol_cloud_scale", iniFloat(s.volClouds.scale)},
        {"render.vol_cloud_threshold", iniFloat(s.volClouds.threshold)},
        {"render.vol_cloud_density", iniFloat(s.volClouds.density)},
        {"render.vol_cloud_height_factor", iniFloat(s.volClouds.heightFactor)},
        {"render.vol_cloud_detail_scale", iniFloat(s.volClouds.detailScale)},
        {"render.vol_cloud_absorb_cloud", iniFloat(s.volClouds.absorbCloud)},
        {"render.vol_cloud_absorb_sun", iniFloat(s.volClouds.absorbSun)},
        {"render.vol_cloud_steps", iniFloat(s.volClouds.steps)},
        {"render.vol_cloud_light_steps", iniFloat(s.volClouds.lightSteps)},
        {"render.vol_cloud_ambient", iniFloat(s.volClouds.ambient)},
        {"render.vol_cloud_brightness", iniFloat(s.volClouds.brightness)},
        {"render.vol_cloud_vertex_light", b(s.volClouds.vertexLight)},
        {"render.vol_cloud_light_grid", iniFloat(s.volClouds.lightGrid)},
        {"render.vol_cloud_distance", iniFloat(s.volClouds.maxDistance)},
        {"render.vol_cloud_wind", iniFloat(s.volClouds.wind)},
        {"render.vol_cloud_half_res", b(s.volClouds.halfResolution)},
        {"post.trail_tint_g", iniFloat(p.trailTint[1])},
        {"post.trail_tint_b", iniFloat(p.trailTint[2])},
        {"post.bloom_intensity", iniFloat(p.bloomIntensity)},
        {"post.bloom_threshold", iniFloat(p.bloomThreshold)},
        {"post.bloom_legacy_intensity", iniFloat(p.bloomLegacyIntensity)},
        {"post.exposure_bias", iniFloat(p.exposureBias)},
        {"post.gamma", iniFloat(p.gamma)},
        {"post.contrast", iniFloat(p.contrast)},
        {"post.saturation", iniFloat(p.saturation)},
        {"post.brightness", iniFloat(p.brightness)},
        {"post.mood", iniFloat(p.mood)},
        {"post.mood_cool", iniFloat(p.moodCool)},
        {"post.mood_fade", iniFloat(p.moodFade)},
        {"post.mood_gamma", iniFloat(p.moodGamma)},
        {"post.mood_desat", iniFloat(p.moodDesat)},
        {"post.vignette", iniFloat(p.vignette)},
        {"post.film_grain", iniFloat(p.filmGrain)},
        {"post.chromatic_aberration", iniFloat(p.chromaticAberration)},
        {"post.sharpen", iniFloat(p.sharpen)},
        {"post.fxaa", b(p.fxaa)},
        {"render.sun_boost", iniFloat(s.sunBoost)},
        {"render.ambient_boost", iniFloat(s.ambientBoost)},
        {"render.ambient_saturation", iniFloat(s.ambientSaturation)},
        {"render.fog_density", iniFloat(s.fogDensity)},
        {"render.occlusion", iniFloat(s.occlusionStrength)},
        {"render.occlusion_sun", iniFloat(s.occlusionSun)},
        {"render.matfx_env", iniFloat(s.matfxEnv)},
        {"render.matfx_bump", iniFloat(s.matfxBump)},
        {"render.matfx_dual", iniFloat(s.matfxDual)},
        {"render.foliage_soft_edge", iniFloat(s.foliageSoftEdge)},
        {"render.terrain_far_texels", iniFloat(s.terrainFarTexels)},
    };
    const bool ok = Config::updateFile(e.iniPath, kv);
    for (auto& [k, v] : kv) e.config.set(k, v);
    if (ok && e.iniPath == "engine.ini") mirrorToSource("engine.ini", [&](const std::string& p) { return Config::updateFile(p, kv); });
    HZ_INFO("Menu de depuracion: efectos guardados en %s (%s)", e.iniPath.c_str(), ok ? "ok" : "ERROR");
    return ok;
}

bool DebugMenu::saveTimeCycle(Engine& e) {
    std::error_code ec;
    const std::filesystem::path path(e.timeCyclePath);
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    const bool ok = e.timeCycle.save(e.timeCyclePath);
    if (ok && e.timeCycleMirror) mirrorToSource(e.timeCyclePath, [&](const std::string& p) { return e.timeCycle.save(p); });
    HZ_INFO("Menu de depuracion: timecyc guardado en %s (%s)", e.timeCyclePath.c_str(), ok ? "ok" : "ERROR");
    return ok;
}

void DebugMenu::selectKey(Engine& e, int index) {
    auto& keys = e.timeCycle.keys;
    if (keys.empty()) return;
    m_key = (index % int(keys.size()) + int(keys.size())) % int(keys.size());
    // al editar una franja se para el reloj en su hora: lo que se ve es exactamente esa fila
    e.dayNight.timeOfDay = keys[size_t(m_key)].hour;
    e.dayNight.paused = true;
}

bool DebugMenu::repeat(Engine& e, int key, float dt, float& timer) {
    if (e.input.rawPressed(key)) {
        timer = 0.38f;
        return true;
    }
    if (!e.input.rawDown(key)) return false;
    timer -= dt;
    if (timer > 0.0f) return false;
    timer += 0.045f;
    return true;
}

void DebugMenu::update(Engine& e, float dt) {
    Input& in = e.input;
    if (m_unblockNext) {
        in.blocked = false;
        m_unblockNext = false;
    }
    m_statusTime = std::max(0.0f, m_statusTime - dt);
    const bool ctrl = in.rawDown(Key::LeftControl) || in.rawDown(Key::RightControl);
    if (ctrl && in.rawPressed(Key::M)) {
        m_open = !m_open;
        if (m_open) {
            m_prevPaused = e.dayNight.paused;
            if (m_page == 2) selectKey(e, m_key);
        } else {
            e.dayNight.paused = m_prevPaused;
        }
    } else if (m_open && in.rawPressed(Key::Escape)) {
        m_open = false;
        e.dayNight.paused = m_prevPaused;
    }
    if (!m_open) {
        if (in.blocked) m_unblockNext = true;  // la M y la Esc de este frame no llegan al juego
        return;
    }
    in.blocked = true;

    if (in.rawPressed(Key::PageDown) || in.rawPressed(Key::Tab)) m_page = (m_page + 1) % 3;
    if (in.rawPressed(Key::PageUp)) m_page = (m_page + 2) % 3;
    if (m_page == 2 && (in.rawPressed(Key::PageDown) || in.rawPressed(Key::PageUp) || in.rawPressed(Key::Tab)))
        selectKey(e, m_key);

    build(e, m_items);
    if (m_items.empty()) return;
    int& sel = m_sel[m_page];
    sel = std::clamp(sel, 0, int(m_items.size()) - 1);
    auto move = [&](int d) {
        for (int n = 0; n < int(m_items.size()); ++n) {
            sel = (sel + d + int(m_items.size())) % int(m_items.size());
            if (m_items[size_t(sel)].kind != Item::Header) break;
        }
    };
    if (m_items[size_t(sel)].kind == Item::Header) move(1);
    if (repeat(e, Key::Down, dt, m_repDown)) move(1);
    if (repeat(e, Key::Up, dt, m_repUp)) move(-1);

    if (ctrl && in.rawPressed(Key::S)) {
        const bool a = saveEffects(e), b = saveTimeCycle(e);
        status(a && b ? "Guardado: " + e.iniPath + " y " + e.timeCyclePath : "ERROR al guardar (mira la consola)");
        return;
    }

    const bool shift = in.rawDown(Key::LeftShift) || in.rawDown(Key::RightShift);
    const bool alt = in.rawDown(Key::LeftAlt) || in.rawDown(Key::RightAlt);
    const float mult = shift ? 10.0f : alt ? 0.1f : 1.0f;
    Item& it = m_items[size_t(sel)];
    float dir = 0.0f;
    if (repeat(e, Key::Right, dt, m_repRight)) dir += 1.0f;
    if (repeat(e, Key::Left, dt, m_repLeft)) dir -= 1.0f;
    if (dir != 0.0f) adjust(it, dir, mult);
    if (in.rawPressed(Key::Enter) || in.rawPressed(Key::KpEnter) || in.rawPressed(Key::Space)) {
        if (it.kind == Item::Action && it.action) it.action();
        else if (it.kind == Item::Bool) adjust(it, 1.0f, 1.0f);
    }
    // las acciones pueden mover la tabla del timecyc: las filas apuntan a ella
    build(e, m_items);
}

void DebugMenu::adjust(Item& it, float dir, float mult) {
    switch (it.kind) {
    case Item::Float: {
        float v = *it.f;
        if (it.relative) {
            if (v == 0.0f && dir > 0.0f) v = it.lo > 0.0f ? it.lo : it.step * 0.1f;
            else v *= std::pow(1.0f + it.step, dir * mult);
        } else {
            v += dir * it.step * mult;
        }
        if (it.wrap) {
            const float span = it.hi - it.lo;
            v = it.lo + std::fmod(std::fmod(v - it.lo, span) + span, span);
        } else {
            v = std::clamp(v, it.lo, it.hi);
        }
        *it.f = v;
        break;
    }
    case Item::Bool: *it.b = !*it.b; break;
    case Item::Choice: *it.i = ((*it.i + int(dir)) % it.count + it.count) % it.count; break;
    case Item::Color: {
        vec3& c = *it.c;
        if (c == vec3(0.0f) && dir > 0.0f) c = vec3(0.01f);
        else c = glm::clamp(c * std::pow(1.05f, dir * mult), vec3(0.0f), vec3(it.hi));
        break;
    }
    default: return;
    }
    if (it.changed) it.changed();
}

void DebugMenu::build(Engine& e, std::vector<Item>& items) {
    items.clear();
    if (m_page == 0) buildEffects(e, items);
    else if (m_page == 1) buildLight(e, items);
    else buildTimeCycle(e, items);
}

void DebugMenu::buildEffects(Engine& e, std::vector<Item>& items) {
    PostSettings& p = e.settings.post;
    auto header = [&](const char* l) { Item it; it.kind = Item::Header; it.label = l; items.push_back(it); };
    auto flt = [&](const char* l, float* v, float lo, float hi, float step, bool rel = false) {
        Item it; it.kind = Item::Float; it.label = l; it.f = v; it.lo = lo; it.hi = hi; it.step = step; it.relative = rel;
        items.push_back(it);
    };
    auto boolean = [&](const char* l, bool* v) { Item it; it.kind = Item::Bool; it.label = l; it.b = v; items.push_back(it); };
    auto color = [&](const char* l, float* rgb, float hi) {
        Item it; it.kind = Item::Color; it.label = l; it.c = reinterpret_cast<vec3*>(rgb); it.hi = hi; items.push_back(it);
        const char* ch[3] = {"   Rojo", "   Verde", "   Azul"};
        for (int k = 0; k < 3; ++k) flt(ch[k], rgb + k, 0.0f, hi, 0.01f);
    };
    auto action = [&](const std::string& l, std::function<void()> f) { Item it; it.kind = Item::Action; it.label = l; it.action = std::move(f); items.push_back(it); };

    header("BLOOM");
    {
        Item it; it.kind = Item::Choice; it.label = "Modo (F3)";
        it.i = reinterpret_cast<int*>(&p.bloom); it.count = int(BloomMode::Count);
        it.name = [](int v) { return std::string(toString(BloomMode(v))); };
        items.push_back(it);
    }
    flt("Filtro PS2: cantidad", &p.vcGlow, 0.0f, 1.0f, 0.01f);
    color("Filtro PS2: tinte", p.vcTint, 2.0f);
    flt("Filtro PS2: desplazamiento", &p.vcOffset, 0.0f, 8.0f, 0.25f);
    flt("ICO: difusion", &p.icoDiffusion, 0.0f, 1.0f, 1.0f / 128.0f);
    color("ICO: tinte de la difusion", p.icoTint, 2.0f);
    color("ICO: ganancia (HighLight)", p.icoGain, 2.0f);
    boolean("Destello (filtro PS2 / ICO)", &p.glare);
    flt("Destello: intensidad", &p.glareIntensity, 0.0f, 3.0f, 0.05f);
    flt("Destello: umbral", &p.glareThreshold, 0.0f, 0.99f, 0.01f);
    flt("Moderno: intensidad", &p.bloomIntensity, 0.0f, 1.0f, 0.005f);
    flt("Clásico: umbral", &p.bloomThreshold, 0.0f, 4.0f, 0.05f);
    flt("Clásico: intensidad", &p.bloomLegacyIntensity, 0.0f, 3.0f, 0.05f);
    header("TRAILS (ESTELAS)");
    boolean("Activados (Y)", &p.trails);
    flt("Persistencia", &p.trailPersistence, 0.0f, 0.95f, 0.01f);
    flt("Seguir a la cámara", &p.trailsReproject, 0.0f, 1.0f, 0.05f);
    color("Tinte de la estela", p.trailTint, 1.5f);
    header("NUBES PINTADAS (CIELO)");
    boolean("Activadas", &e.settings.paintedClouds);
    header("NUBES VOLUMÉTRICAS");
    {
        VolumetricCloudSettings& v = e.settings.volClouds;
        boolean("Activadas", &v.enabled);
        flt("Panza (m)", &v.base, -100.0f, 3000.0f, 10.0f);
        flt("Techo (m)", &v.top, 0.0f, 4000.0f, 10.0f);
        flt("Escala de la forma", &v.scale, 0.05f, 10.0f, 0.05f);
        flt("Umbral", &v.threshold, 0.0f, 2.0f, 0.01f);
        flt("Densidad", &v.density, 0.0f, 400.0f, 1.0f);
        flt("Gradiente de altura", &v.heightFactor, 0.05f, 10.0f, 0.05f);
        flt("Escala del detalle", &v.detailScale, 0.05f, 10.0f, 0.05f);
        flt("Absorción en la nube", &v.absorbCloud, 0.0f, 10.0f, 0.05f);
        flt("Absorción hacia el sol", &v.absorbSun, 0.0f, 10.0f, 0.05f);
        flt("Pasos", &v.steps, 4.0f, 256.0f, 1.0f);
        flt("Pasos hacia la luz", &v.lightSteps, 1.0f, 64.0f, 1.0f);
        boolean("Luz por vértices", &v.vertexLight);
        flt("Red de luz (m)", &v.lightGrid, 20.0f, 1000.0f, 10.0f);
        flt("Brillo", &v.brightness, 0.0f, 2.0f, 0.01f);
        flt("Ambiente", &v.ambient, 0.0f, 4.0f, 0.05f);
        flt("Distancia máxima (m)", &v.maxDistance, 500.0f, 40000.0f, 250.0f);
        flt("Viento (m/s)", &v.wind, 0.0f, 40.0f, 0.5f);
        boolean("Media resolución", &v.halfResolution);
    }
    header("IMAGEN");
    flt("Exposición (EV)", &p.exposureBias, -4.0f, 4.0f, 0.05f);
    flt("Contraste", &p.contrast, 0.0f, 2.0f, 0.01f);
    flt("Saturación", &p.saturation, 0.0f, 2.0f, 0.01f);
    flt("Brillo", &p.brightness, -0.5f, 0.5f, 0.005f);
    flt("Gamma", &p.gamma, 1.0f, 3.0f, 0.02f);
    header("GRADACIÓN FRÍA");
    flt("Cantidad", &p.mood, 0.0f, 1.0f, 0.01f);
    flt("Frío", &p.moodCool, 0.0f, 2.0f, 0.02f);
    flt("Lechoso", &p.moodFade, 0.0f, 2.0f, 0.02f);
    flt("Gamma de medios tonos", &p.moodGamma, 0.5f, 2.0f, 0.01f);
    flt("Desaturar penumbra", &p.moodDesat, 0.0f, 1.0f, 0.01f);
    header("OTROS");
    flt("Viñeta", &p.vignette, 0.0f, 1.0f, 0.01f);
    flt("Grano", &p.filmGrain, 0.0f, 0.3f, 0.005f);
    flt("Aberración cromática", &p.chromaticAberration, 0.0f, 3.0f, 0.05f);
    flt("Nitidez", &p.sharpen, 0.0f, 2.0f, 0.02f);
    boolean("FXAA", &p.fxaa);
    header("ARCHIVO");
    action("Guardar en " + shortPath(e.iniPath), [this, &e] {
        status(saveEffects(e) ? "Efectos guardados en " + e.iniPath : "ERROR al guardar " + e.iniPath);
    });
    action("Descartar cambios (recargar el ini)", [this, &e] {
        e.config = Config();
        e.config.load(e.iniPath);
        e.settings.load(e.config);
        status("Recargado " + e.iniPath);
    });
}

void DebugMenu::buildLight(Engine& e, std::vector<Item>& items) {
    RenderSettings& s = e.settings;
    auto header = [&](const char* l) { Item it; it.kind = Item::Header; it.label = l; items.push_back(it); };
    auto flt = [&](const char* l, float* v, float lo, float hi, float step, bool rel = false) {
        Item it; it.kind = Item::Float; it.label = l; it.f = v; it.lo = lo; it.hi = hi; it.step = step; it.relative = rel;
        items.push_back(it);
    };
    auto action = [&](const std::string& l, std::function<void()> f) { Item it; it.kind = Item::Action; it.label = l; it.action = std::move(f); items.push_back(it); };

    header("LUZ");
    flt("Sol x", &s.sunBoost, 0.0f, 4.0f, 0.02f);
    flt("Ambiente x", &s.ambientBoost, 0.0f, 4.0f, 0.02f);
    flt("Color del ambiente", &s.ambientSaturation, 0.0f, 2.0f, 0.02f);
    flt("Oclusión", &s.occlusionStrength, 0.0f, 1.0f, 0.01f);
    flt("Oclusión al sol", &s.occlusionSun, 0.0f, 1.0f, 0.01f);
    flt("Niebla: densidad", &s.fogDensity, 0.000001f, 0.01f, 0.05f, true);
    header("MATFX (TODOS LOS MATERIALES)");
    flt("Reflejo x", &s.matfxEnv, 0.0f, 3.0f, 0.05f);
    flt("Relieve x", &s.matfxBump, 0.0f, 3.0f, 0.05f);
    flt("Doble pasada x", &s.matfxDual, 0.0f, 3.0f, 0.05f);
    header("FOLLAJE");
    flt("Borde suave (px)", &s.foliageSoftEdge, 0.0f, 8.0f, 0.1f);
    header("RENDIMIENTO");
    flt("Suelo: medias desde (texeles/px, 0 = no)", &s.terrainFarTexels, 0.0f, 32.0f, 0.25f);
    header("ARCHIVO");
    action("Guardar en " + shortPath(e.iniPath), [this, &e] {
        status(saveEffects(e) ? "Guardado en " + e.iniPath : "ERROR al guardar " + e.iniPath);
    });
    action("Descartar cambios (recargar el ini)", [this, &e] {
        e.config = Config();
        e.config.load(e.iniPath);
        e.settings.load(e.config);
        status("Recargado " + e.iniPath);
    });
}

void DebugMenu::buildTimeCycle(Engine& e, std::vector<Item>& items) {
    TimeCycle& tc = e.timeCycle;
    if (tc.keys.empty()) generateTimeCycle(e);
    m_key = std::clamp(m_key, 0, int(tc.keys.size()) - 1);
    TimeCycleKey& k = tc.keys[size_t(m_key)];

    auto header = [&](const std::string& l) { Item it; it.kind = Item::Header; it.label = l; items.push_back(it); };
    auto flt = [&](const char* l, float* v, float lo, float hi, float step, bool rel = false) {
        Item it; it.kind = Item::Float; it.label = l; it.f = v; it.lo = lo; it.hi = hi; it.step = step; it.relative = rel;
        items.push_back(it);
    };
    auto color = [&](const char* l, vec3* c, float hi, float step) {
        Item it; it.kind = Item::Color; it.label = l; it.c = c; it.hi = hi; items.push_back(it);
        const char* ch[3] = {"   Rojo", "   Verde", "   Azul"};
        for (int i = 0; i < 3; ++i) flt(ch[i], &(*c)[i], 0.0f, hi, step);
    };
    auto action = [&](const std::string& l, std::function<void()> f) { Item it; it.kind = Item::Action; it.label = l; it.action = std::move(f); items.push_back(it); };

    header("CICLO DE TIEMPO");
    { Item it; it.kind = Item::Bool; it.label = "Usar el timecyc"; it.b = &tc.enabled; items.push_back(it); }
    {
        Item it; it.kind = Item::Choice; it.label = "Franja que se edita"; it.i = &m_key; it.count = int(tc.keys.size());
        it.name = [&tc](int v) { return fmt("%s  (%d de %d)", hourText(tc.keys[size_t(v)].hour).c_str(), v + 1, int(tc.keys.size())); };
        it.changed = [this, &e] { selectKey(e, m_key); };
        items.push_back(it);
    }
    {
        Item it; it.kind = Item::Float; it.label = "Hora de la franja"; it.f = &k.hour; it.lo = 0.0f; it.hi = 24.0f; it.step = 0.25f; it.wrap = true;
        it.changed = [this, &e, &tc] {
            // reordena y sigue a la misma franja
            const float h = tc.keys[size_t(m_key)].hour;
            tc.sort();
            for (size_t i = 0; i < tc.keys.size(); ++i)
                if (tc.keys[i].hour == h) m_key = int(i);
            e.dayNight.timeOfDay = h;
        };
        items.push_back(it);
    }
    { Item it; it.kind = Item::Float; it.label = "Hora del juego"; it.f = &e.dayNight.timeOfDay; it.lo = 0.0f; it.hi = 24.0f; it.step = 0.25f; it.wrap = true; items.push_back(it); }
    { Item it; it.kind = Item::Bool; it.label = "Reloj parado"; it.b = &e.dayNight.paused; items.push_back(it); }
    action("Añadir franja en la hora del juego", [this, &e, &tc] {
        const float h = e.dayNight.timeOfDay;
        for (size_t i = 0; i < tc.keys.size(); ++i)
            if (std::abs(tc.keys[i].hour - h) < 0.01f) { m_key = int(i); status("Ya hay una franja a las " + hourText(h)); return; }
        TimeCycleKey nk = tc.sample(h);
        nk.hour = h;
        tc.keys.push_back(nk);
        tc.sort();
        for (size_t i = 0; i < tc.keys.size(); ++i)
            if (tc.keys[i].hour == h) m_key = int(i);
        status("Franja añadida a las " + hourText(h));
    });
    action("Borrar esta franja", [this, &e, &tc] {
        if (tc.keys.size() <= 2) { status("Hacen falta al menos 2 franjas"); return; }
        tc.keys.erase(tc.keys.begin() + m_key);
        selectKey(e, std::min(m_key, int(tc.keys.size()) - 1));
        status("Franja borrada");
    });
    action("Copiar la franja anterior", [this, &tc] {
        const size_t prev = (size_t(m_key) + tc.keys.size() - 1) % tc.keys.size();
        const float h = tc.keys[size_t(m_key)].hour;
        tc.keys[size_t(m_key)] = tc.keys[prev];
        tc.keys[size_t(m_key)].hour = h;
        status("Copiada la franja de las " + hourText(tc.keys[prev].hour));
    });
    action("Restaurar esta franja (cielo físico)", [this, &e, &k] {
        const TimeCycleKey pk = e.dayNight.physicalKey(k.hour);
        k = pk;
        status("Franja restaurada");
    });

    header("LUZ DE LAS " + hourText(k.hour));
    color("Sol / luna (luz directa)", &k.sun, 60.0f, 0.1f);
    color("Ambiente del cielo", &k.ambientSky, 8.0f, 0.01f);
    color("Ambiente del suelo", &k.ambientGround, 8.0f, 0.01f);
    flt("Exposición", &k.exposure, 0.001f, 50.0f, 0.03f, true);
    flt("Tamaño del sol x", &k.sunSize, 0.1f, 10.0f, 0.05f);
    header("NIEBLA");
    color("Color de la niebla", &k.fog, 4.0f, 0.01f);
    flt("Densidad x", &k.fogDensity, 0.0f, 10.0f, 0.05f);
    header("NUBES VOLUMÉTRICAS");
    color("Nube con luz x", &k.volCloudLit, 3.0f, 0.01f);
    color("Nube en sombra x", &k.volCloudShade, 3.0f, 0.01f);
    header("CIELO PINTADO");
    color("Arriba", &k.sky.top, 1.0f, 0.01f);
    color("Medio", &k.sky.mid, 1.0f, 0.01f);
    color("Horizonte", &k.sky.horizon, 1.0f, 0.01f);
    color("Banda del horizonte", &k.sky.band, 1.0f, 0.01f);
    color("Nube con luz", &k.sky.cloudLit, 1.0f, 0.01f);
    color("Nube en sombra", &k.sky.cloudShade, 1.0f, 0.01f);
    header("AGUA");
    color("Color del agua (honda)", &k.water.deep, 1.0f, 0.01f);
    color("Tinte de lo sumergido x", &k.water.tint, 2.0f, 0.01f);
    color("Tinte del reflejo x", &k.water.reflection, 2.0f, 0.01f);
    action("Copiar esta agua a todas las franjas", [this, &tc] {
        const WaterColors w = tc.keys[size_t(m_key)].water;
        for (TimeCycleKey& o : tc.keys) o.water = w;
        status("Agua copiada a las " + std::to_string(tc.keys.size()) + " franjas");
    });
    action("Agua de fábrica (la de ICO) en esta franja", [this, &k] {
        k.water = WaterColors{};
        status("Agua de fábrica en las " + hourText(k.hour));
    });
    header("POST-PROCESADO DE LA HORA");
    color("Filtro PS2: tinte x", &k.filterTint, 2.0f, 0.01f);
    flt("Filtro PS2: cantidad x", &k.filterAmount, 0.0f, 4.0f, 0.05f);
    flt("Trails x", &k.trails, 0.0f, 3.0f, 0.05f);
    header("ARCHIVO");
    action("Guardar en " + shortPath(e.timeCyclePath), [this, &e] {
        status(saveTimeCycle(e) ? "Timecyc guardado en " + e.timeCyclePath : "ERROR al guardar " + e.timeCyclePath);
    });
    action("Descartar cambios (recargar el archivo)", [this, &e, &tc] {
        if (tc.load(e.timeCyclePath)) status("Recargado " + e.timeCyclePath);
        else { generateTimeCycle(e); status("No hay archivo: tabla del cielo físico"); }
        selectKey(e, std::min(m_key, int(tc.keys.size()) - 1));
    });
    action("Regenerar toda la tabla (cielo físico)", [this, &e] {
        generateTimeCycle(e);
        selectKey(e, m_key);
        status("Tabla regenerada: 24 franjas del cielo físico (sin guardar)");
    });
}

void DebugMenu::draw(Engine& e) {
    if (!m_open) return;
    if (m_items.empty()) build(e, m_items);
    UiRenderer& ui = e.renderer.ui();
    const vec2 S = ui.screen();
    const float u = std::max(1.0f, S.y / 540.0f);
    const float ps = 1.25f * u;            // tamano de pixel de la fuente
    const float rowH = 9.5f * ps;
    const float W = 360.0f * u;
    const vec2 org(S.x - W - 16.0f * u, 64.0f * u);
    const float footer = 3.0f * rowH;
    const float H = S.y - org.y - 16.0f * u;
    const vec4 ink(0.03f, 0.035f, 0.05f, 0.86f), paper(0.94f, 0.93f, 0.88f, 1.0f), dim(0.62f, 0.64f, 0.68f, 1.0f),
        red(0.82f, 0.16f, 0.10f, 1.0f), gold(0.98f, 0.80f, 0.36f, 1.0f), selBg(0.82f, 0.16f, 0.10f, 0.35f);

    ui.rect(org, vec2(W, H), ink);
    ui.rect(org, vec2(3.0f * u, H), red);
    // pestanas
    const char* pages[3] = {"EFECTOS", "LUZ Y MATFX", "TIMECYC"};
    float x = org.x + 10.0f * u;
    const float ty = org.y + 6.0f * u;
    for (int i = 0; i < 3; ++i) {
        const float w = ui.textWidth(pages[i], ps * 1.1f);
        if (i == m_page) ui.rect(vec2(x - 4.0f * u, ty - 3.0f * u), vec2(w + 8.0f * u, 7.0f * ps * 1.1f + 6.0f * u), vec4(red.r, red.g, red.b, 0.9f));
        ui.text(vec2(x, ty), ps * 1.1f, i == m_page ? paper : dim, pages[i]);
        x += w + 16.0f * u;
    }
    ui.text(vec2(org.x + W - ui.textWidth("RePág/AvPág", ps * 0.8f) - 8.0f * u, ty + 2.0f * u), ps * 0.8f, dim, "RePág/AvPág");

    // filas con desplazamiento
    const float listTop = org.y + 26.0f * u;
    const int visible = std::max(4, int((H - (listTop - org.y) - footer) / rowH));
    int& sel = m_sel[m_page];
    int& scroll = m_scroll[m_page];
    if (sel < scroll + 1) scroll = std::max(0, sel - 1);
    if (sel >= scroll + visible - 1) scroll = sel - visible + 2;
    scroll = std::clamp(scroll, 0, std::max(0, int(m_items.size()) - visible));
    const float labelX = org.x + 12.0f * u, valueX = org.x + W * 0.55f;
    // texto que encoge hasta caber en 'avail' pixeles
    auto fit = [&](const vec2& p, float size, const vec4& c, const std::string& t, float avail) {
        const float w = ui.textWidth(t, size);
        ui.text(p, w > avail ? size * avail / w : size, c, t);
    };
    for (int r = 0; r < visible && scroll + r < int(m_items.size()); ++r) {
        const int idx = scroll + r;
        const Item& it = m_items[size_t(idx)];
        const float y = listTop + float(r) * rowH;
        if (it.kind == Item::Header) {
            ui.text(vec2(labelX, y + 2.0f * u), ps, gold, it.label);
            ui.rect(vec2(labelX, y + rowH - 3.0f * u), vec2(W - 24.0f * u, 1.0f), vec4(gold.r, gold.g, gold.b, 0.35f));
            continue;
        }
        if (idx == sel) ui.rect(vec2(org.x + 6.0f * u, y), vec2(W - 12.0f * u, rowH - 1.0f), selBg);
        const float labelAvail = it.kind == Item::Action ? W - 90.0f * u : valueX - labelX - 14.0f * u;
        fit(vec2(labelX + 6.0f * u, y + 2.0f * u), ps, idx == sel ? paper : dim, it.label, labelAvail);
        std::string v;
        switch (it.kind) {
        case Item::Float: {
            v = it.wrap ? hourText(*it.f) : num(*it.f);
            if (!it.relative && !it.wrap && it.hi > it.lo) {
                // barra con la posicion del valor en su rango
                const float t = std::clamp((*it.f - it.lo) / (it.hi - it.lo), 0.0f, 1.0f);
                const vec2 bp(valueX + 70.0f * u, y + rowH * 0.5f - 1.5f * u), bs(W - (valueX - org.x) - 84.0f * u, 3.0f * u);
                ui.rect(bp, bs, vec4(1, 1, 1, 0.12f));
                ui.rect(bp, vec2(bs.x * t, bs.y), idx == sel ? red : vec4(dim.r, dim.g, dim.b, 0.6f));
            }
            break;
        }
        case Item::Bool: v = *it.b ? "SÍ" : "NO"; break;
        case Item::Choice: v = "< " + (it.name ? it.name(*it.i) : std::to_string(*it.i)) + " >"; break;
        case Item::Color: {
            const vec3 c = *it.c;
            const float m = std::max({c.r, c.g, c.b, 1e-4f});
            // muestra: el color normalizado (las luces HDR superan 1) y su intensidad
            const vec3 sw = m > 1.0f ? c / m : c;
            ui.rect(vec2(valueX, y + 2.0f * u), vec2(16.0f * u, rowH - 5.0f * u), vec4(sw, 1.0f));
            ui.frame(vec2(valueX, y + 2.0f * u), vec2(16.0f * u, rowH - 5.0f * u), 1.0f, vec4(0, 0, 0, 0.9f));
            fit(vec2(valueX + 22.0f * u, y + 2.0f * u), ps * 0.9f, idx == sel ? paper : dim,
                m > 1.0f ? fmt("x%.2f  (%.2f %.2f %.2f)", m, c.r / m, c.g / m, c.b / m) : fmt("%.2f %.2f %.2f", c.r, c.g, c.b),
                org.x + W - valueX - 32.0f * u);
            break;
        }
        case Item::Action:
            if (idx == sel) ui.text(vec2(org.x + W - ui.textWidth("INTRO", ps) - 12.0f * u, y + 2.0f * u), ps, gold, "INTRO");
            break;
        default: break;
        }
        if (!v.empty()) {
            const float vx = it.kind == Item::Choice ? valueX - 12.0f * u : valueX;
            fit(vec2(vx, y + 2.0f * u), ps, idx == sel ? paper : dim, v, org.x + W - vx - 10.0f * u);
        }
    }
    // barra de desplazamiento
    if (int(m_items.size()) > visible) {
        const float trackH = float(visible) * rowH;
        const float t0 = float(scroll) / float(m_items.size()), t1 = float(scroll + visible) / float(m_items.size());
        ui.rect(vec2(org.x + W - 5.0f * u, listTop + trackH * t0), vec2(2.0f * u, trackH * (t1 - t0)), vec4(1, 1, 1, 0.35f));
    }
    // ayuda y estado
    const float fy = org.y + H - footer + 4.0f * u;
    ui.rect(vec2(org.x + 6.0f * u, fy - 4.0f * u), vec2(W - 12.0f * u, 1.0f), vec4(1, 1, 1, 0.2f));
    const float fw = W - 24.0f * u;
    fit(vec2(labelX, fy), ps * 0.85f, dim, "Flechas: elegir y cambiar   Mayús x10   Alt x0,1   Intro: acción", fw);
    fit(vec2(labelX, fy + rowH * 0.85f), ps * 0.85f, dim, "Ctrl+S: guardar todo   Ctrl+M / Esc: cerrar", fw);
    if (m_statusTime > 0.0f)
        fit(vec2(labelX, fy + rowH * 1.7f), ps * 0.85f, vec4(gold.r, gold.g, gold.b, std::min(1.0f, m_statusTime)), m_status, fw);
}
} // namespace hz

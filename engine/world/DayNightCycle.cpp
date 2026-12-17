#include "DayNightCycle.h"

namespace hz {

static vec3 directionFromAltAz(float alt, float az) {
    // x = este, y = arriba, -z = norte
    return vec3(std::cos(alt) * std::sin(az), std::sin(alt), -std::cos(alt) * std::cos(az));
}

static void solarPosition(float hourAngle, float decl, float lat, float& alt, float& az) {
    float sinAlt = std::sin(lat) * std::sin(decl) + std::cos(lat) * std::cos(decl) * std::cos(hourAngle);
    alt = std::asin(std::clamp(sinAlt, -1.0f, 1.0f));
    float cosAz = (std::sin(decl) - std::sin(alt) * std::sin(lat)) / std::max(1e-4f, std::cos(alt) * std::cos(lat));
    az = std::acos(std::clamp(cosAz, -1.0f, 1.0f));
    if (std::sin(hourAngle) > 0.0f) az = 2.0f * kPi - az;
}

// Transmitancia atmosferica aproximada para una elevacion (masa de aire de Kasten-Young)
static vec3 atmosphereTransmittance(float sinElev) {
    float elevDeg = glm::degrees(std::asin(std::clamp(sinElev, -1.0f, 1.0f)));
    float e = std::max(elevDeg, -2.0f);
    float airMass = 1.0f / (std::max(std::sin(glm::radians(e)), 0.0f) + 0.50572f * std::pow(e + 6.07995f, -1.6364f));
    const vec3 tauRayleigh(0.0465f, 0.108f, 0.265f);  // espesor optico cenital
    const float tauMie = 0.035f;
    return glm::exp(-(tauRayleigh + vec3(tauMie)) * airMass);
}

void DayNightCycle::update(float dt) {
    if (!paused) {
        timeOfDay += dt * timeScale / 3600.0f;
        while (timeOfDay >= 24.0f) {
            timeOfDay -= 24.0f;
            dayCount++;
            dayOfYear = (dayOfYear + 1) % 365;
        }
        while (timeOfDay < 0.0f) timeOfDay += 24.0f;
    }
    recompute();
}

void DayNightCycle::recompute() {
    SkyState& s = m_state;
    float lat = glm::radians(latitudeDeg);
    float decl = glm::radians(23.44f) * std::sin(2.0f * kPi * (284.0f + float(dayOfYear)) / 365.0f);
    float hourAngle = (timeOfDay / 24.0f) * 2.0f * kPi - kPi;  // 0 al mediodia

    float alt, az;
    solarPosition(hourAngle, decl, lat, alt, az);
    s.sunDir = directionFromAltAz(alt, az);
    s.sunElevation = s.sunDir.y;

    // Luna: ciclo sinodico de 29.5 dias, retrasada respecto al sol segun la fase
    float lunarDay = std::fmod(float(dayCount) + timeOfDay / 24.0f, 29.53f) / 29.53f;
    s.moonPhase = lunarDay;
    float moonAlt, moonAz;
    solarPosition(hourAngle - lunarDay * 2.0f * kPi, -decl * 0.9f, lat, moonAlt, moonAz);
    s.moonDir = directionFromAltAz(moonAlt, moonAz);

    // Radiancia solar a traves de la atmosfera: atardeceres rojizos de forma natural
    vec3 trans = atmosphereTransmittance(s.sunElevation);
    float horizonFade = smoothstep(-0.05f, 0.04f, s.sunElevation);
    s.sunRadiance = trans * s.sunIntensity * horizonFade;

    float illum = 0.5f - 0.5f * std::cos(s.moonPhase * 2.0f * kPi);  // 0 nueva, 1 llena
    float moonFade = smoothstep(-0.05f, 0.08f, s.moonDir.y);
    s.moonRadiance = vec3(0.55f, 0.65f, 0.9f) * (0.05f + 0.35f * illum) * moonFade;

    // Luz principal (sombras): sol de dia, luna de noche
    float day = smoothstep(-0.08f, 0.05f, s.sunElevation);
    if (s.sunElevation > -0.03f || s.moonDir.y <= 0.0f) {
        s.lightDir = s.sunDir.y > 0.02f ? s.sunDir : glm::normalize(vec3(s.sunDir.x, 0.02f, s.sunDir.z));
        s.lightColor = s.sunRadiance;
    } else {
        s.lightDir = s.moonDir;
        s.lightColor = s.moonRadiance;
    }

    // Luz ambiental hemisferica y color de niebla
    vec3 skyDay = vec3(0.30f, 0.45f, 0.80f) * (0.5f + 0.9f * std::max(s.sunElevation, 0.0f));
    vec3 skySunset = vec3(0.9f, 0.45f, 0.25f);
    vec3 skyNight = vec3(0.012f, 0.018f, 0.04f) + s.moonRadiance * 0.08f;
    float sunset = smoothstep(0.35f, 0.0f, std::abs(s.sunElevation)) * day;
    vec3 sky = glm::mix(glm::mix(skyNight, skyDay, day), skySunset * 0.8f, sunset * 0.5f);
    s.ambientSky = sky;
    s.ambientGround = sky * vec3(0.45f, 0.4f, 0.32f) * 0.6f;
    s.fogColor = glm::mix(glm::mix(skyNight * 1.5f, vec3(0.62f, 0.72f, 0.85f) * (0.5f + day), day),
                          vec3(0.95f, 0.6f, 0.4f), sunset * 0.6f);
    s.starVisibility = smoothstep(0.02f, -0.18f, s.sunElevation);

    // Exposicion automatica simple guiada por la hora (evita la reduccion de luminancia en GPU)
    float targetLum = glm::mix(0.04f, 3.6f, day);
    s.exposure = 0.55f / std::max(targetLum, 0.02f) * glm::mix(0.35f, 1.0f, day);

    s.painted = paintedSkyForElevation(s.sunElevation);
    s.filterTint = vec3(1.0f);
    s.filterAmount = s.trailsAmount = s.fogDensity = 1.0f;
    s.water = WaterColors{};
    s.sunSize = 1.0f;
    s.volCloudLit = s.volCloudShade = vec3(1.0f);
    if (timeCycle && timeCycle->enabled && !timeCycle->keys.empty()) {
        const TimeCycleKey k = timeCycle->sample(timeOfDay);
        s.lightColor = k.sun;
        s.ambientSky = k.ambientSky;
        s.ambientGround = k.ambientGround;
        s.fogColor = k.fog;
        s.exposure = k.exposure;
        s.fogDensity = k.fogDensity;
        s.painted = k.sky;
        s.filterTint = k.filterTint;
        s.filterAmount = k.filterAmount;
        s.trailsAmount = k.trails;
        s.water = k.water;
        s.sunSize = std::max(k.sunSize, 0.05f);
        s.volCloudLit = glm::max(k.volCloudLit, vec3(0.0f));
        s.volCloudShade = glm::max(k.volCloudShade, vec3(0.0f));
    }
}

TimeCycleKey DayNightCycle::physicalKey(float hour) const {
    DayNightCycle c = *this;
    c.timeCycle = nullptr;
    c.timeOfDay = hour;
    c.recompute();
    const SkyState& s = c.state();
    TimeCycleKey k;
    k.hour = hour;
    k.sun = s.lightColor;
    k.ambientSky = s.ambientSky;
    k.ambientGround = s.ambientGround;
    k.fog = s.fogColor;
    k.exposure = s.exposure;
    k.sky = s.painted;
    return k;
}
} // namespace hz

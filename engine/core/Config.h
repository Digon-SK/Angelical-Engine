#pragma once
#include <string>
#include <unordered_map>
#include <vector>

namespace hz {
// Archivo de configuracion simple "clave = valor" con secciones [seccion] -> "seccion.clave"
class Config {
public:
    bool load(const std::string& path);
    bool save(const std::string& path) const;
    // Escribe solo estas claves ("seccion.clave" -> valor) en un archivo existente respetando sus
    // comentarios y su orden: cambia el valor de las que ya estan y anade las que faltan al final de
    // su seccion (o en una seccion nueva). Crea el archivo si no existe.
    static bool updateFile(const std::string& path, const std::vector<std::pair<std::string, std::string>>& values);

    std::string getString(const std::string& key, const std::string& def = {}) const;
    int getInt(const std::string& key, int def = 0) const;
    float getFloat(const std::string& key, float def = 0.0f) const;
    bool getBool(const std::string& key, bool def = false) const;

    void set(const std::string& key, const std::string& value) { m_values[key] = value; }

private:
    std::unordered_map<std::string, std::string> m_values;
};
} // namespace hz

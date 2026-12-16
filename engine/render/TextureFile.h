#pragma once
#include "core/Types.h"
#include "rhi/Vk.h"
#include <string>
#include <vector>

namespace hz {

// Textura leida de un archivo KTX2 (libktx), lista para copiar a una imagen de Vulkan.
// 'data' va por mips (del 0 al ultimo) y dentro de cada mip las capas seguidas: el mismo orden
// que un VkBufferImageCopy por mip con todas las capas.
struct TextureFile {
    VkFormat format = VK_FORMAT_UNDEFINED;
    u32 width = 0, height = 0, layers = 0, mips = 0;
    std::vector<u8> data;
    std::vector<size_t> mipOffset;  // inicio de cada mip en 'data'
    std::vector<size_t> layerBytes; // bytes de una capa en cada mip

    size_t mipBytes(u32 mip) const { return layerBytes[mip] * layers; }
    // Anade al final las capas de 'other' (mismo formato, tamano y mips). false si no casan.
    bool appendLayers(const TextureFile& other);
};

// Lee un KTX2 2D (o array 2D) sin cubemaps. Las texturas Basis Universal se transcodifican a BC7.
// Solo admite formatos que el motor sabe muestrear (RGBA8 y BC1/3/4/5/7). false si el archivo no
// existe ('missing' = true) o no es valido (lo registra en el log).
bool loadKtx2(const std::string& path, TextureFile& out, bool* missing = nullptr);

} // namespace hz

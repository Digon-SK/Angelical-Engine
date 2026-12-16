#include "TextureFile.h"
#include "core/Log.h"
#include <ktx.h>
#include <cstring>

namespace hz {

namespace {
bool supportedFormat(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB:
    case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: case VK_FORMAT_BC1_RGBA_SRGB_BLOCK:
    case VK_FORMAT_BC3_UNORM_BLOCK: case VK_FORMAT_BC3_SRGB_BLOCK:
    case VK_FORMAT_BC4_UNORM_BLOCK: case VK_FORMAT_BC5_UNORM_BLOCK:
    case VK_FORMAT_BC7_UNORM_BLOCK: case VK_FORMAT_BC7_SRGB_BLOCK:
        return true;
    default:
        return false;
    }
}
}  // namespace

bool TextureFile::appendLayers(const TextureFile& o) {
    if (o.format != format || o.width != width || o.height != height || o.mips != mips) return false;
    std::vector<u8> merged;
    merged.reserve(data.size() + o.data.size());
    std::vector<size_t> offsets(mips);
    for (u32 m = 0; m < mips; ++m) {  // por mip: las capas propias y luego las de 'o'
        offsets[m] = merged.size();
        merged.insert(merged.end(), data.begin() + std::ptrdiff_t(mipOffset[m]), data.begin() + std::ptrdiff_t(mipOffset[m] + mipBytes(m)));
        merged.insert(merged.end(), o.data.begin() + std::ptrdiff_t(o.mipOffset[m]),
                      o.data.begin() + std::ptrdiff_t(o.mipOffset[m] + o.mipBytes(m)));
    }
    data.swap(merged);
    mipOffset.swap(offsets);
    layers += o.layers;
    return true;
}

bool loadKtx2(const std::string& path, TextureFile& out, bool* missing) {
    if (missing) *missing = false;
    ktxTexture2* tex = nullptr;
    KTX_error_code rc = ktxTexture2_CreateFromNamedFile(path.c_str(), KTX_TEXTURE_CREATE_LOAD_IMAGE_DATA_BIT, &tex);
    if (rc == KTX_FILE_OPEN_FAILED) {
        if (missing) *missing = true;
        return false;
    }
    if (rc != KTX_SUCCESS) {
        HZ_ERROR("%s: no es un KTX2 valido (%s)", path.c_str(), ktxErrorString(rc));
        return false;
    }
    auto fail = [&](const char* why) {
        HZ_ERROR("%s: %s", path.c_str(), why);
        ktxTexture_Destroy(ktxTexture(tex));
        return false;
    };
    if (ktxTexture2_NeedsTranscoding(tex)) {
        rc = ktxTexture2_TranscodeBasis(tex, KTX_TTF_BC7_RGBA, 0);
        if (rc != KTX_SUCCESS) return fail(ktxErrorString(rc));
    }
    if (tex->numDimensions != 2 || tex->numFaces != 1 || tex->baseDepth > 1) return fail("solo se admiten texturas 2D o arrays 2D");
    const VkFormat format = VkFormat(tex->vkFormat);
    if (!supportedFormat(format)) return fail("formato no admitido (RGBA8 o BC1/3/4/5/7)");

    out = {};
    out.format = format;
    out.width = tex->baseWidth;
    out.height = tex->baseHeight;
    out.layers = tex->numLayers;
    out.mips = tex->numLevels;
    const u8* src = ktxTexture_GetData(ktxTexture(tex));
    for (u32 m = 0; m < out.mips; ++m) {
        const size_t bytes = ktxTexture_GetImageSize(ktxTexture(tex), m);
        out.mipOffset.push_back(out.data.size());
        out.layerBytes.push_back(bytes);
        for (u32 l = 0; l < out.layers; ++l) {
            ktx_size_t off = 0;
            if (ktxTexture_GetImageOffset(ktxTexture(tex), m, l, 0, &off) != KTX_SUCCESS) return fail("mip o capa fuera de rango");
            out.data.insert(out.data.end(), src + off, src + off + bytes);
        }
    }
    ktxTexture_Destroy(ktxTexture(tex));
    return true;
}

} // namespace hz

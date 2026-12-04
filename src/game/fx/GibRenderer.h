/*
    OpenMM2 - drawing exploding pedestrians (the PED GIBS option).
*/
#pragma once

#include "game/Camera.h"
#include "game/TextureLibrary.h"
#include "game/fx/PedGibs.h"
#include "render/Device.h"
#include "render/ImageUtil.h"

#include <cstdint>
#include <vector>

namespace mm2::game::fx {

// The pictures the blood is drawn with, made here (the game's data has none):
// white, the shape in the alpha.
enum class GibPicture : std::uint8_t { Splat, Pool, Drop, Mist, Count };
render::Image makeGibPicture(GibPicture picture);
// Its mip levels as the texture has them: each with a clear rim, none
// smaller than 8 x 8.
std::vector<render::Image> makeGibPictureLevels(GibPicture picture);

// Draws a PedGibs, lit and fogged like the cars and pedestrians. Call inside
// a scene pass after Device::setFrameConstants(), in this order among the
// rest of the level: the stains after the city and its decals, the pieces
// with the other solid things, the spray with the particles. Geometry goes
// through per-frame transient buffers.
class GibRenderer {
public:
    // The pictures go to `textures`, which must outlive this.
    GibRenderer(render::Device& device, TextureLibrary& textures);

    void drawStains(const PedGibs& gibs, const Camera& camera, const Frustum& frustum);
    void drawPieces(const PedGibs& gibs, const Camera& camera, const Frustum& frustum);
    void drawSpray(const PedGibs& gibs, const Camera& camera, const Frustum& frustum);

private:
    void begin();
    void vertex(const Vec3& p, const Vec3& n, std::uint32_t color, float u, float v);
    // A quad p - a - b, p + a - b, p + a + b, p - a + b with the whole picture on it.
    void quad(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& n, std::uint32_t color);
    void flush(GibPicture picture, bool decal);

    render::Device& m_device;
    TextureLibrary& m_textures;
    std::vector<render::Vertex3D> m_vertices;
    std::vector<std::uint32_t> m_indices;
};

} // namespace mm2::game::fx

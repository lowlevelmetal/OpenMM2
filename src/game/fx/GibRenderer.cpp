// OpenMM2 only (the PED GIBS option): MM2 has nothing like it. See PedGibs.h.
#include "game/fx/GibRenderer.h"

#include "core/Libm.h"
#include "game/MeshDraw.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

namespace mm2::game::fx {
namespace {

constexpr float kPieceRange = 220.0f; // m: too small to see beyond
constexpr float kSprayRange = 150.0f;
constexpr float kStainRange = 220.0f;
constexpr std::size_t kPictures = static_cast<std::size_t>(GibPicture::Count);
constexpr std::array<const char*, kPictures> kTextureNames{"openmm2_gib_splat", "openmm2_gib_pool",
                                                           "openmm2_gib_drop", "openmm2_gib_mist"};

float smooth(float lo, float hi, float x) {
    const float t = clampf((x - lo) / (hi - lo), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

std::uint32_t withAlpha(std::uint32_t color, float alpha) {
    return (color & 0x00FFFFFFu) |
           (static_cast<std::uint32_t>(clampf(alpha, 0.0f, 1.0f) * 255.0f + 0.5f) << 24);
}

} // namespace

render::Image makeGibPicture(GibPicture picture) {
    const std::uint32_t size = picture == GibPicture::Splat || picture == GibPicture::Pool ? 128u : 32u;
    render::Image image;
    image.width = image.height = size;
    image.pixels.resize(static_cast<std::size_t>(size) * size * 4, 255);
    // The outline: a circle with waves in it (amplitude, waves round, phase).
    struct Wave {
        float amplitude, count, phase;
    };
    static constexpr std::array<Wave, 5> kSplatWaves{{
        {0.13f, 5.0f, 0.4f},
        {0.10f, 9.0f, 2.1f},
        {0.09f, 14.0f, 4.4f},
        {0.06f, 23.0f, 1.3f},
        {0.04f, 3.0f, 5.2f},
    }};
    static constexpr std::array<Wave, 3> kPoolWaves{
        {{0.06f, 2.0f, 0.9f}, {0.04f, 5.0f, 3.1f}, {0.025f, 9.0f, 1.7f}}};
    // Drops that flew clear of a splat (middle and radius).
    static constexpr std::array<std::array<float, 3>, 9> kStrays{{{0.78f, 0.22f, 0.07f},
                                                                  {-0.70f, 0.48f, 0.09f},
                                                                  {0.30f, -0.82f, 0.06f},
                                                                  {-0.55f, -0.66f, 0.08f},
                                                                  {0.05f, 0.86f, 0.05f},
                                                                  {-0.87f, -0.10f, 0.05f},
                                                                  {0.66f, -0.56f, 0.10f},
                                                                  {0.55f, 0.68f, 0.06f},
                                                                  {-0.28f, 0.83f, 0.04f}}};
    for (std::uint32_t y = 0; y < size; ++y)
        for (std::uint32_t x = 0; x < size; ++x) {
            const float u = (static_cast<float>(x) + 0.5f) * (2.0f / static_cast<float>(size)) - 1.0f;
            const float v = (static_cast<float>(y) + 0.5f) * (2.0f / static_cast<float>(size)) - 1.0f;
            const float r = std::sqrt(u * u + v * v);
            const float angle = libm::atan2(v, u);
            float alpha = 0.0f;
            auto outline = [&](float base, std::span<const Wave> waves) {
                float edge = base;
                for (const Wave& w : waves)
                    edge += w.amplitude * libm::sin(angle * w.count + w.phase);
                return edge;
            };
            switch (picture) {
            case GibPicture::Splat: {
                const float edge = outline(0.5f, kSplatWaves);
                alpha = 1.0f - smooth(edge - 0.06f, edge, r);
                for (const auto& s : kStrays) {
                    const float d = std::sqrt(sq(u - s[0]) + sq(v - s[1]));
                    alpha = std::max(alpha, 1.0f - smooth(s[2] - 0.03f, s[2], d));
                }
                break;
            }
            case GibPicture::Pool: {
                const float edge = outline(0.82f, kPoolWaves);
                alpha = 1.0f - smooth(edge - 0.08f, edge, r);
                break;
            }
            case GibPicture::Drop:
                alpha = 1.0f - smooth(0.55f, 0.95f, r);
                break;
            case GibPicture::Mist:
                alpha = sq(std::max(0.0f, 1.0f - r));
                break;
            case GibPicture::Count:
                break;
            }
            // Clear at the rim, where the sampler clamps.
            if (x == 0 || y == 0 || x + 1 == size || y + 1 == size)
                alpha = 0.0f;
            image.pixels[(static_cast<std::size_t>(y) * size + x) * 4 + 3] =
                static_cast<std::uint8_t>(alpha * 255.0f + 0.5f);
        }
    return image;
}

std::vector<render::Image> makeGibPictureLevels(GibPicture picture) {
    // The sampler clamps, and a spreading pool's picture is drawn smaller
    // than its grid: every level keeps a clear rim (down to 8 x 8, the
    // smallest with a middle to it), or the far ones smear to the edges.
    std::vector<render::Image> levels = render::buildMipChain(makeGibPicture(picture));
    while (levels.size() > 1 && levels.back().width < 8)
        levels.pop_back();
    for (render::Image& level : levels)
        for (std::uint32_t y = 0; y < level.height; ++y)
            for (std::uint32_t x = 0; x < level.width; ++x)
                if (x == 0 || y == 0 || x + 1 == level.width || y + 1 == level.height)
                    level.pixels[(static_cast<std::size_t>(y) * level.width + x) * 4 + 3] = 0;
    return levels;
}

GibRenderer::GibRenderer(render::Device& device, TextureLibrary& textures)
    : m_device(device), m_textures(textures) {
    for (std::size_t i = 0; i < kPictures; ++i) {
        const std::vector<render::Image> levels = makeGibPictureLevels(static_cast<GibPicture>(i));
        std::vector<render::TextureData> data;
        for (const render::Image& level : levels)
            data.push_back({level.pixels.data(), 0});
        const render::Image& image = levels.front();
        render::TextureDesc desc;
        desc.width = image.width;
        desc.height = image.height;
        desc.mipLevels = static_cast<std::uint32_t>(levels.size());
        desc.debugName = kTextureNames[i];
        WorldTexture t;
        t.handle = device.createTexture(desc, data);
        t.sampler.addressU = t.sampler.addressV = render::AddressMode::Clamp;
        t.width = image.width;
        t.height = image.height;
        t.translucent = t.alphaFormat = true;
        m_textures.adopt(kTextureNames[i], t);
    }
}

void GibRenderer::begin() {
    m_vertices.clear();
    m_indices.clear();
}

void GibRenderer::vertex(const Vec3& p, const Vec3& n, std::uint32_t color, float u, float v) {
    render::Vertex3D out{};
    out.position[0] = p.x;
    out.position[1] = p.y;
    out.position[2] = p.z;
    out.normal[0] = n.x;
    out.normal[1] = n.y;
    out.normal[2] = n.z;
    out.color = color;
    out.uv0[0] = out.uv1[0] = u;
    out.uv0[1] = out.uv1[1] = v;
    m_vertices.push_back(out);
}

void GibRenderer::quad(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& n, std::uint32_t color) {
    const auto base = static_cast<std::uint32_t>(m_vertices.size());
    vertex(p - a - b, n, color, 0.0f, 0.0f);
    vertex(p + a - b, n, color, 1.0f, 0.0f);
    vertex(p + a + b, n, color, 1.0f, 1.0f);
    vertex(p - a + b, n, color, 0.0f, 1.0f);
    for (std::uint32_t i : {0u, 1u, 2u, 0u, 2u, 3u})
        m_indices.push_back(base + i);
}

void GibRenderer::flush(GibPicture picture, bool decal) {
    if (m_indices.empty())
        return;
    const WorldTexture* texture = m_textures.get(kTextureNames[static_cast<std::size_t>(picture)]);
    if (!texture)
        return;
    render::DrawCall call;
    call.vertices =
        m_device.uploadTransient(render::BufferKind::Vertex, std::span<const render::Vertex3D>(m_vertices));
    call.indices =
        m_device.uploadTransient(render::BufferKind::Index, std::span<const std::uint32_t>(m_indices));
    call.indexType = render::IndexType::U32;
    call.count = static_cast<std::uint32_t>(m_indices.size());
    call.textures[0] = {texture->handle, texture->sampler};
    // VertexAlbedo: the vertex colour is the blood's own, so the OpenMM2 night lights tint it red (they
    // add nothing while they are off).
    call.constants.flags = render::DrawFlag::Texture0 | render::DrawFlag::VertexColor |
                           render::DrawFlag::Lighting | render::DrawFlag::Fog |
                           render::DrawFlag::VertexAlbedo;
    call.state.blend = render::BlendMode::Alpha;
    call.state.depthWrite = false;
    call.state.cull = render::CullMode::None;
    if (decal) {
        // As the tyre tracks and the road decals.
        call.state.depthBias = true;
        call.depthBias = 2.0f;
        call.depthBiasSlope = 1.0f;
    }
    m_device.draw(call);
}

void GibRenderer::drawStains(const PedGibs& gibs, const Camera& camera, const Frustum& frustum) {
    const Vec3 eye = camera.position();
    begin();
    for (const auto& p : gibs.pools()) {
        const Vec3& middle = p.points[PedGibs::kPoolPoints / 2];
        const float reach = middle.dist(p.points[0]);
        if (middle.dist2(eye) > sq(kStainRange) || !frustum.intersectsSphere(middle, reach))
            continue;
        // The grid stays; the picture on it grows.
        const float zoom = 0.5f / p.size();
        const std::uint32_t color = withAlpha(p.color, 0.94f * p.alpha());
        const auto base = static_cast<std::uint32_t>(m_vertices.size());
        constexpr int kRow = PedGibs::kPoolCells + 1;
        for (int i = 0; i < PedGibs::kPoolPoints; ++i) {
            const float x = static_cast<float>(i % kRow) * (2.0f / PedGibs::kPoolCells) - 1.0f;
            const float y = static_cast<float>(i / kRow) * (2.0f / PedGibs::kPoolCells) - 1.0f;
            vertex(p.points[static_cast<std::size_t>(i)], p.normal, color, 0.5f + x * zoom, 0.5f + y * zoom);
        }
        for (int y = 0; y < PedGibs::kPoolCells; ++y)
            for (int x = 0; x < PedGibs::kPoolCells; ++x) {
                const auto a = base + static_cast<std::uint32_t>(y * kRow + x);
                const auto c = a + static_cast<std::uint32_t>(kRow);
                for (std::uint32_t k : {a, a + 1, c + 1, a, c + 1, c})
                    m_indices.push_back(k);
            }
    }
    flush(GibPicture::Pool, true);
    begin();
    for (const auto& s : gibs.splats()) {
        if (s.position.dist2(eye) > sq(kStainRange) ||
            !frustum.intersectsSphere(s.position, s.u.mag() + s.v.mag()))
            continue;
        quad(s.position, s.u, s.v, s.normal, withAlpha(s.color, 0.94f * s.alpha()));
    }
    flush(GibPicture::Splat, true);
}

void GibRenderer::drawPieces(const PedGibs& gibs, const Camera& camera, const Frustum& frustum) {
    const Vec3 eye = camera.position();
    begin();
    for (const auto& g : gibs.gibs()) {
        const float scale = g.scale();
        if (scale <= 0.0f || g.transform.m3.dist2(eye) > sq(kPieceRange) ||
            !frustum.intersectsSphere(g.transform.m3, g.mesh->reach + 1.0f))
            continue;
        const Mat34 m = gibs.drawn(g);
        const auto base = static_cast<std::uint32_t>(m_vertices.size());
        for (const auto& v : g.mesh->vertices)
            vertex(m.transform(v.position * scale), m.transformDir(v.normal), v.color, 0.0f, 0.0f);
        for (std::uint32_t i : g.mesh->indices)
            m_indices.push_back(base + i);
    }
    if (m_indices.empty())
        return;
    render::DrawCall call;
    call.vertices =
        m_device.uploadTransient(render::BufferKind::Vertex, std::span<const render::Vertex3D>(m_vertices));
    call.indices =
        m_device.uploadTransient(render::BufferKind::Index, std::span<const std::uint32_t>(m_indices));
    call.indexType = render::IndexType::U32;
    call.count = static_cast<std::uint32_t>(m_indices.size());
    // VertexAlbedo: the pieces' own colours, as the blood's (flush).
    call.constants.flags = render::DrawFlag::VertexColor | render::DrawFlag::Lighting |
                           render::DrawFlag::Fog | render::DrawFlag::VertexAlbedo;
    // As AiRenderer draws the pedestrians.
    call.state.cull = render::CullMode::Back;
    call.state.frontFace = render::FrontFace::CounterClockwise;
    m_device.draw(call);
}

void GibRenderer::drawSpray(const PedGibs& gibs, const Camera& camera, const Frustum& frustum) {
    const Vec3 eye = camera.position();
    const Vec3 up{0, 1, 0};
    const float behind = gibs.behind();
    begin();
    for (const auto& m : gibs.mist()) {
        const Vec3 p = m.position - m.velocity * behind;
        if (p.dist2(eye) > sq(kSprayRange) || !frustum.intersectsSphere(p, m.radius * 1.5f))
            continue;
        const float alpha = 0.55f * clampf(1.0f - m.age / m.life, 0.0f, 1.0f);
        quad(p, camera.transform.m0 * m.radius, camera.transform.m1 * m.radius, up,
             withAlpha(render::packColor(112, 6, 6), alpha));
    }
    flush(GibPicture::Mist, false);
    begin();
    for (const auto& d : gibs.drops()) {
        const Vec3 p = d.position - d.velocity * behind;
        const Vec3 toEye = eye - p;
        if (toEye.mag2() > sq(kSprayRange) || !frustum.intersectsSphere(p, 1.0f))
            continue;
        // A streak along its way, its flat side to the eye.
        const float speed = d.velocity.mag();
        Vec3 a = camera.transform.m0 * d.radius, b = camera.transform.m1 * d.radius;
        if (speed > 0.5f) {
            const Vec3 along = d.velocity * (1.0f / speed);
            const Vec3 side = along.cross(toEye);
            if (side.mag2() > 1.0e-6f) {
                a = side.normalized() * d.radius;
                b = along * (d.radius + std::min(speed * 0.008f, 0.16f));
            }
        }
        quad(p, a, b, up, d.color);
    }
    flush(GibPicture::Drop, false);
}

} // namespace mm2::game::fx

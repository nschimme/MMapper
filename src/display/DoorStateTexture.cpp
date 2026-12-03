// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "DoorStateTexture.h"

#include "../global/logging.h"
#include "../opengl/OpenGL.h"
#include "Textures.h"

#include <algorithm>

#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLPixelTransferOptions>
#include <QOpenGLTexture>

namespace { // anonymous

// GL_MAX_ARRAY_TEXTURE_LAYERS is not in every header Qt exposes.
constexpr GLenum MM_GL_MAX_ARRAY_TEXTURE_LAYERS = 0x88FF;

NODISCARD int widthOf(const Bounds &b)
{
    return b.max.x - b.min.x + 1;
}
NODISCARD int heightOf(const Bounds &b)
{
    return b.max.y - b.min.y + 1;
}
NODISCARD int depthOf(const Bounds &b)
{
    return b.max.z - b.min.z + 1;
}

} // namespace

uint16_t DoorStateTexture::withState(const uint16_t packed, const int dir, const int state)
{
    const int shift = (dir % 6) * 2;
    return static_cast<uint16_t>((packed & ~(0x3u << shift))
                                 | (static_cast<unsigned>(state & 3) << shift));
}

int DoorStateTexture::stateOf(const uint16_t packed, const int dir)
{
    return (packed >> ((dir % 6) * 2)) & 0x3;
}

float DoorStateTexture::ease(const float t)
{
    const float c = std::clamp(t, 0.f, 1.f);
    return 1.f - (1.f - c) * (1.f - c) * (1.f - c);
}

int DoorStateTexture::getState(const Coordinate cell, const ExitDirEnum dir) const
{
    const auto it = m_states.find(cell);
    return it == m_states.end() ? UNKNOWN : stateOf(it->second, static_cast<int>(dir));
}

void DoorStateTexture::setState(const Coordinate cell,
                                const ExitDirEnum dir,
                                const int state,
                                const bool animate,
                                const Clock::time_point now)
{
    const int d = static_cast<int>(dir);
    if (d < 0 || d > 5) {
        return;
    }
    const int before = getState(cell, dir);
    if (before == state) {
        return;
    }
    // A door being watched is shown changing; one learned by looking snaps.
    m_anims.erase(std::remove_if(m_anims.begin(),
                                 m_anims.end(),
                                 [&](const Anim &a) { return a.cell == cell && a.dir == d; }),
                  m_anims.end());
    if (animate && before != UNKNOWN && state != UNKNOWN
        && m_anims.size() < GLRenderState::MAX_DOOR_ANIMS) {
        m_anims.push_back(Anim{cell, d, before, state, now});
    }
    const uint16_t packed = withState(m_states.count(cell) != 0 ? m_states[cell] : uint16_t{0},
                                      d,
                                      state);
    if (packed == 0) {
        m_states.erase(cell);
    } else {
        m_states[cell] = packed;
    }
    m_dirty.push_back(cell);
}

void DoorStateTexture::clear()
{
    for (const auto &entry : m_states) {
        m_dirty.push_back(entry.first);
    }
    m_states.clear();
    m_anims.clear();
}

void DoorStateTexture::setBounds(const std::optional<Bounds> &bounds)
{
    m_bounds = bounds;
}

bool DoorStateTexture::isAnimating(const Clock::time_point now) const
{
    return std::any_of(m_anims.begin(), m_anims.end(), [now](const Anim &a) {
        return now - a.start < DURATION;
    });
}

void DoorStateTexture::release(OpenGL &gl)
{
    if (m_textureId != INVALID_MM_TEXTURE_ID) {
        gl.setTextureLookup(m_textureId, nullptr);
    }
    m_texture.reset();
    m_textureId = INVALID_MM_TEXTURE_ID;
    m_uploadedBounds.reset();
}

bool DoorStateTexture::upload(OpenGL &gl)
{
    release(gl);
    if (!m_bounds) {
        return false;
    }
    const Bounds bounds = *m_bounds;
    const int w = widthOf(bounds);
    const int h = heightOf(bounds);
    const int d = depthOf(bounds);

    QOpenGLContext *const ctx = QOpenGLContext::currentContext();
    if (ctx == nullptr) {
        return false;
    }
    GLint maxSize = 0;
    GLint maxLayers = 0;
    ctx->functions()->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    ctx->functions()->glGetIntegerv(MM_GL_MAX_ARRAY_TEXTURE_LAYERS, &maxLayers);
    if (w > maxSize || h > maxSize || d > maxLayers) {
        MMLOG_WARNING() << "The door state texture is too large for this GPU; doors keep the "
                           "look the map gives them.";
        return false;
    }

    std::vector<uint16_t> contents(static_cast<size_t>(w) * static_cast<size_t>(h)
                                       * static_cast<size_t>(d),
                                   uint16_t{0});
    for (const auto &[cell, packed] : m_states) {
        if (bounds.contains(cell)) {
            const size_t index = (static_cast<size_t>(cell.z - bounds.min.z) * static_cast<size_t>(h)
                                  + static_cast<size_t>(cell.y - bounds.min.y))
                                     * static_cast<size_t>(w)
                                 + static_cast<size_t>(cell.x - bounds.min.x);
            contents[index] = packed;
        }
    }

    auto texture = MMTexture::alloc(
        QOpenGLTexture::Target2DArray,
        [&](QOpenGLTexture &tex) {
            tex.setFormat(QOpenGLTexture::R16U);
            tex.setSize(w, h);
            tex.setLayers(d);
            tex.setMipLevels(1);
            // Integer textures are only complete with nearest filtering and no mipmaps.
            tex.setMinMagFilters(QOpenGLTexture::Nearest, QOpenGLTexture::Nearest);
            tex.setWrapMode(QOpenGLTexture::ClampToEdge);
            tex.allocateStorage(QOpenGLTexture::Red_Integer, QOpenGLTexture::UInt16);
            QOpenGLPixelTransferOptions options;
            options.setAlignment(2);
            // The layer overload: the (x, y, z, w, h, depth) one writes layer 0 only.
            tex.setData(0,
                        0,
                        d,
                        QOpenGLTexture::CubeMapPositiveX,
                        QOpenGLTexture::Red_Integer,
                        QOpenGLTexture::UInt16,
                        contents.data(),
                        &options);
        },
        /*forbidUpdates=*/true);
    if (texture == nullptr || !texture->get()->isCreated()) {
        return false;
    }
    m_textureId = allocateTextureId();
    texture->setId(m_textureId);
    gl.setTextureLookup(m_textureId, texture);
    m_texture = std::move(texture);
    m_uploadedBounds = bounds;
    m_dirty.clear(); // the upload holds everything
    return true;
}

void DoorStateTexture::patchCell(const Coordinate cell)
{
    if (m_texture == nullptr || !m_uploadedBounds || !m_uploadedBounds->contains(cell)) {
        return;
    }
    const Bounds &b = *m_uploadedBounds;
    const auto it = m_states.find(cell);
    const uint16_t value = it == m_states.end() ? uint16_t{0} : it->second;
    QOpenGLPixelTransferOptions options;
    options.setAlignment(2);
    // The z offset of this overload is ignored for array textures: the layer selects the level.
    m_texture->get()->setData(cell.x - b.min.x,
                              cell.y - b.min.y,
                              0,
                              1,
                              1,
                              1,
                              0,
                              cell.z - b.min.z,
                              QOpenGLTexture::Red_Integer,
                              QOpenGLTexture::UInt16,
                              &value,
                              &options);
}

GLRenderState DoorStateTexture::prepare(OpenGL &gl,
                                        const GLRenderState &state,
                                        const Clock::time_point now)
{
    if (!m_bounds) {
        if (m_texture != nullptr) {
            release(gl);
        }
        return state;
    }
    if (m_texture == nullptr || m_uploadedBounds != m_bounds) {
        m_failed = !upload(gl);
    }
    if (m_failed || m_texture == nullptr) {
        return state;
    }
    for (const Coordinate &cell : m_dirty) {
        patchCell(cell);
    }
    m_dirty.clear();

    m_anims.erase(std::remove_if(m_anims.begin(),
                                 m_anims.end(),
                                 [now](const Anim &a) { return now - a.start >= DURATION; }),
                  m_anims.end());

    GLRenderState::DoorUniforms doors;
    const Bounds &b = *m_uploadedBounds;
    doors.min = glm::ivec3{b.min.x, b.min.y, b.min.z};
    doors.size = glm::ivec3{widthOf(b), heightOf(b), depthOf(b)};
    for (const Anim &a : m_anims) {
        const float t = std::chrono::duration<float>(now - a.start)
                        / std::chrono::duration<float>(DURATION);
        auto &out = doors.anims[static_cast<size_t>(doors.numAnims++)];
        out.cell = glm::ivec3{a.cell.x, a.cell.y, a.cell.z};
        out.dir = a.dir;
        out.from = a.from;
        out.to = a.to;
        out.progress = ease(t);
        // A door that was broken in shakes as it goes.
        out.shake = a.to == BROKEN ? (1.f - std::clamp(t, 0.f, 1.f)) * 0.05f
                                         * ((static_cast<int>(t * 24.f) % 2 == 0) ? 1.f : -1.f)
                                   : 0.f;
    }
    return state.withDoors(m_textureId, doors);
}

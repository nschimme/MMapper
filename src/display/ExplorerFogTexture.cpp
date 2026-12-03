// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "ExplorerFogTexture.h"

#include "../configuration/configuration.h"
#include "../global/logging.h"
#include "../opengl/OpenGL.h"
#include "Textures.h"

#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QOpenGLPixelTransferOptions>
#include <QOpenGLTexture>

namespace { // anonymous

// GL_MAX_ARRAY_TEXTURE_LAYERS is not in every header Qt exposes.
constexpr GLenum MM_GL_MAX_ARRAY_TEXTURE_LAYERS = 0x88FF;

// Brightness of an undiscovered base-map room per fog level (0 Off, 1 Subtle, 2 Medium,
// 3 Severe). Off writes no UNDISCOVERED texel at all, so its value is never used.
NODISCARD float exploreFogDim(const int level)
{
    switch (level) {
    case 1:
        return 0.75f;
    case 2:
        return 0.55f;
    case 3:
        return 0.35f;
    default:
        return 1.f;
    }
}

NODISCARD GLRenderState hideEverything()
{
    return GLRenderState{}.withFog(INVALID_MM_TEXTURE_ID, GLRenderState::FogUniforms{});
}

} // namespace

void ExplorerFogTexture::set(const bool active,
                             const std::shared_ptr<const ExplorerFogMask> &base,
                             const std::optional<Coordinate> shown)
{
    m_active = active;
    m_base = base;
    m_shown = shown;
}

void ExplorerFogTexture::release(OpenGL &gl)
{
    if (m_textureId != INVALID_MM_TEXTURE_ID) {
        gl.setTextureLookup(m_textureId, nullptr);
    }
    m_texture.reset();
    m_textureId = INVALID_MM_TEXTURE_ID;
    m_uploadedBase.reset();
    m_uploadedShown.reset();
    m_gpu.clear();
    m_visited.clear();
}

bool ExplorerFogTexture::upload(OpenGL &gl)
{
    release(gl);
    const ExplorerFogMask &mask = *m_base;
    const std::vector<uint8_t> initial = desiredTexels();

    QOpenGLContext *const ctx = QOpenGLContext::currentContext();
    if (ctx == nullptr) {
        return false;
    }
    GLint maxSize = 0;
    GLint maxLayers = 0;
    ctx->functions()->glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
    ctx->functions()->glGetIntegerv(MM_GL_MAX_ARRAY_TEXTURE_LAYERS, &maxLayers);
    MMLOG_INFO() << "Explore fog mask: " << mask.width << "x" << mask.height << "x" << mask.depth
                 << " (" << mask.texels.size() << " bytes), GPU limits " << maxSize << " / "
                 << maxLayers << " layers";
    if (mask.width > maxSize || mask.height > maxSize || mask.depth > maxLayers) {
        MMLOG_WARNING() << "Explore fog mask is too large for this GPU; hiding the whole map.";
        return false;
    }

    auto texture = MMTexture::alloc(
        QOpenGLTexture::Target2DArray,
        [&mask, &initial](QOpenGLTexture &tex) {
            tex.setFormat(QOpenGLTexture::R8_UNorm);
            tex.setSize(mask.width, mask.height);
            tex.setLayers(mask.depth);
            tex.setMipLevels(1);
            // Nearest and no mipmaps: anything else makes the texture incomplete, and
            // texelFetch then reads zeros.
            tex.setMinMagFilters(QOpenGLTexture::Nearest, QOpenGLTexture::Nearest);
            tex.setWrapMode(QOpenGLTexture::ClampToEdge);
            tex.allocateStorage(QOpenGLTexture::Red, QOpenGLTexture::UInt8);
            // Rows are width bytes long, not a multiple of four.
            QOpenGLPixelTransferOptions options;
            options.setAlignment(1);
            // The (x, y, z, width, height, depth) overload writes only layer 0 of an array
            // texture, which would leave every other z level zero (hidden).
            tex.setData(0,
                        0,
                        mask.depth,
                        QOpenGLTexture::CubeMapPositiveX,
                        QOpenGLTexture::Red,
                        QOpenGLTexture::UInt8,
                        initial.data(),
                        &options);
        },
        /*forbidUpdates=*/true);
    if (texture == nullptr || !texture->get()->isCreated()) {
        return false;
    }
    m_gpu = initial;

    m_textureId = allocateTextureId();
    texture->setId(m_textureId);
    gl.setTextureLookup(m_textureId, texture);
    m_texture = std::move(texture);
    m_uploadedBase = m_base;
    return true;
}

bool ExplorerFogTexture::sameLayoutAsUploaded() const
{
    if (m_uploadedBase == nullptr || m_base == nullptr) {
        return false;
    }
    const ExplorerFogMask &a = *m_uploadedBase;
    const ExplorerFogMask &b = *m_base;
    return a.min == b.min && a.width == b.width && a.height == b.height && a.depth == b.depth;
}

std::vector<uint8_t> ExplorerFogTexture::desiredTexels() const
{
    const ExplorerFogMask &mask = *m_base;
    std::vector<uint8_t> out = mask.texels;
    for (const size_t index : m_visited) {
        if (index < out.size()) {
            out[index] = ExplorerFogMask::texelAfterLeaving(out[index]);
        }
    }
    if (m_shown && mask.contains(*m_shown)) {
        out[mask.indexOf(*m_shown)] = ExplorerFogMask::SHOWN;
    }
    return out;
}

void ExplorerFogTexture::patchTo(const std::vector<uint8_t> &desired)
{
    const ExplorerFogMask &mask = *m_uploadedBase;
    const std::vector<TexelSpan> spans = diffTexelSpans(m_gpu,
                                                        desired,
                                                        mask.width,
                                                        mask.height,
                                                        mask.depth);
    QOpenGLPixelTransferOptions options;
    options.setAlignment(1);
    for (const TexelSpan &span : spans) {
        const size_t at = (static_cast<size_t>(span.z) * static_cast<size_t>(mask.height)
                           + static_cast<size_t>(span.y))
                              * static_cast<size_t>(mask.width)
                          + static_cast<size_t>(span.x);
        // The z offset of this overload is ignored for array textures: the layer selects the level.
        m_texture->get()->setData(span.x,
                                  span.y,
                                  0,
                                  span.length,
                                  1,
                                  1,
                                  0,
                                  span.z,
                                  QOpenGLTexture::Red,
                                  QOpenGLTexture::UInt8,
                                  desired.data() + at,
                                  &options);
    }
    m_gpu = desired;
}

GLRenderState ExplorerFogTexture::prepare(OpenGL &gl)
{
    if (!m_active) {
        if (m_texture != nullptr) {
            release(gl);
        }
        m_failed = false;
        return GLRenderState{};
    }
    if (m_base == nullptr || m_base->empty()) {
        // Active, but no mask computed yet (or nothing to show): only fog, no map.
        return hideEverything();
    }

    bool dirty = false;
    if (m_uploadedBase != m_base) {
        if (m_texture != nullptr && sameLayoutAsUploaded()) {
            // Same layout: patch the texture in place. Never replace it, or the map would have
            // nothing to read for a moment and the player's cell would be forgotten.
            m_uploadedBase = m_base;
            dirty = true;
        } else {
            m_failed = !upload(gl);
            if (!m_failed) {
                m_uploadedBase = m_base;
                m_uploadedShown = m_shown;
            }
        }
    }
    if (m_failed || m_texture == nullptr) {
        return hideEverything();
    }

    if (m_shown != m_uploadedShown) {
        // The cell the player left stays discovered even if the base has not caught up.
        if (m_uploadedShown && m_uploadedBase->contains(*m_uploadedShown)) {
            m_visited.insert(m_uploadedBase->indexOf(*m_uploadedShown));
        }
        m_uploadedShown = m_shown;
        dirty = true;
    }
    if (dirty) {
        patchTo(desiredTexels());
    }

    const ExplorerFogMask &mask = *m_uploadedBase;
    GLRenderState::FogUniforms fog;
    fog.min = glm::ivec3{mask.min.x, mask.min.y, mask.min.z};
    fog.size = glm::ivec3{mask.width, mask.height, mask.depth};
    fog.dim = exploreFogDim(getConfig().canvas.exploreFogLevel.get());
    return GLRenderState{}.withFog(m_textureId, fog);
}

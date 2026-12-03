#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/macros.h"
#include "../map/ExitDirection.h"
#include "../map/coordinate.h"
#include "../opengl/OpenGLTypes.h"

#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

class OpenGL;

// What the room shader reads to draw doors by their live state, in every mode (see
// GLRenderState::DoorUniforms). Owns the GPU copy: an R16UI array texture with one texel per map
// cell and two bits per direction. GL thread only.
//
// State is kept on the CPU per cell and written into the texture one texel at a time, so a door
// changing never remeshes anything. A door that changes while it is being watched is also given
// a short animation (DURATION): the shader blends from the old look to the new one.
//
// Fails open: without a usable texture every door looks as the map says.
class NODISCARD DoorStateTexture final
{
public:
    // 0 unknown (the map decides), 1 closed, 2 open, 3 broken.
    static constexpr int UNKNOWN = 0;
    static constexpr int CLOSED = 1;
    static constexpr int OPEN = 2;
    static constexpr int BROKEN = 3;
    static constexpr std::chrono::milliseconds DURATION{250};

    using Clock = std::chrono::steady_clock;

private:
    struct NODISCARD Anim final
    {
        Coordinate cell;
        int dir = 0;
        int from = 0;
        int to = 0;
        Clock::time_point start;
    };

    // Cell -> packed states. Cells with nothing known are absent.
    std::map<Coordinate, uint16_t> m_states;
    std::vector<Coordinate> m_dirty;
    std::vector<Anim> m_anims;
    std::optional<Bounds> m_bounds;

    SharedMMTexture m_texture;
    MMTextureId m_textureId = INVALID_MM_TEXTURE_ID;
    std::optional<Bounds> m_uploadedBounds;
    bool m_failed = false;

private:
    void release(OpenGL &gl);
    NODISCARD bool upload(OpenGL &gl);
    void patchCell(Coordinate cell);

public:
    // The state of one door; UNKNOWN forgets it. `animate` blends from the previous state.
    void setState(Coordinate cell, ExitDirEnum dir, int state, bool animate, Clock::time_point now);
    NODISCARD int getState(Coordinate cell, ExitDirEnum dir) const;
    void clear();
    // The map's extent: the texture covers it, and is rebuilt when it changes.
    void setBounds(const std::optional<Bounds> &bounds);

    // True while an animation is still running, so that the caller keeps drawing frames.
    NODISCARD bool isAnimating(Clock::time_point now) const;
    // `state` with the door texture bound, or `state` unchanged when there is none.
    NODISCARD GLRenderState prepare(OpenGL &gl, const GLRenderState &state, Clock::time_point now);
    void reset(OpenGL &gl) { release(gl); }

    // Pure helpers, tested.
    NODISCARD static uint16_t withState(uint16_t packed, int dir, int state);
    NODISCARD static int stateOf(uint16_t packed, int dir);
    // Ease-out, 0 to 1.
    NODISCARD static float ease(float t);
};

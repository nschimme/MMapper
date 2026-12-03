#pragma once
// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2019 The MMapper Authors

#include "AbstractShaderProgram.h"

#include <memory>
#include <string>

namespace Legacy {

struct NODISCARD AColorPlainShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~AColorPlainShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        setColor("uColor", uniforms.color);
        setMatrix("uMVP", mvp);
    }
};

struct NODISCARD AColorLineShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~AColorLineShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        setColor("uColor", uniforms.color);
        setMatrix("uMVP", mvp);
    }
};

struct NODISCARD UColorLineShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~UColorLineShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        setColor("uColor", uniforms.color);
        setMatrix("uMVP", mvp);
    }
};

struct NODISCARD UColorPlainShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~UColorPlainShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        setColor("uColor", uniforms.color);
        setMatrix("uMVP", mvp);
    }
};

struct NODISCARD AColorTexturedShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~AColorTexturedShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        assert(uniforms.textures[0] != INVALID_MM_TEXTURE_ID);

        setColor("uColor", uniforms.color);
        setMatrix("uMVP", mvp);
        setTexture("uTexture", 0);
    }
};

struct NODISCARD RoomQuadTexShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~RoomQuadTexShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        assert(uniforms.textures[0] != INVALID_MM_TEXTURE_ID);

        setColor("uColor", uniforms.color);
        setMatrix("uMVP", mvp);
        setTexture("uTexture", 0);

        // The fog sampler always points at its own unit, never at unit 0, even when fog is off.
        setTexture("uFogMask", static_cast<int>(GLRenderState::FOG_TEXTURE_UNIT));
        const auto &fog = uniforms.fog;
        const bool bound = uniforms.textures[GLRenderState::FOG_TEXTURE_UNIT]
                           != INVALID_MM_TEXTURE_ID;
        // Fog without a bound texture would sample nothing: hide everything instead.
        setInt("uFogEnabled", fog.has_value() ? 1 : 0);
        const glm::ivec3 fogMin = fog ? fog->min : glm::ivec3{0};
        const glm::ivec3 fogSize = (fog && bound) ? fog->size : glm::ivec3{0};
        setIVec4("uFogMin", glm::ivec4{fogMin, 0});
        setIVec4("uFogSize", glm::ivec4{fogSize, 0});
        setFloat("uFogDim", fog ? fog->dim : 1.f);

        // Found secret exits: without the texture nothing is found (a secret stays a wall).
        setTexture("uFoundMask", static_cast<int>(GLRenderState::FOUND_TEXTURE_UNIT));
        const auto &found = uniforms.found;
        const bool foundBound = uniforms.textures[GLRenderState::FOUND_TEXTURE_UNIT]
                                != INVALID_MM_TEXTURE_ID;
        setInt("uFoundEnabled", (found && foundBound) ? 1 : 0);
        const glm::ivec3 foundMin = found ? found->min : glm::ivec3{0};
        const glm::ivec3 foundSize = (found && foundBound) ? found->size : glm::ivec3{0};
        setIVec4("uFoundMin", glm::ivec4{foundMin, 0});
        setIVec4("uFoundSize", glm::ivec4{foundSize, 0});

        // Live door states: without the texture every door looks as the map says.
        setTexture("uDoorMask", static_cast<int>(GLRenderState::DOOR_TEXTURE_UNIT));
        const auto &doors = uniforms.doors;
        const bool doorsBound = uniforms.textures[GLRenderState::DOOR_TEXTURE_UNIT]
                                != INVALID_MM_TEXTURE_ID;
        setInt("uDoorEnabled", (doors && doorsBound) ? 1 : 0);
        if (doors && doorsBound) {
            setIVec4("uDoorMin", glm::ivec4{doors->min, 0});
            setIVec4("uDoorSize", glm::ivec4{doors->size, 0});
            setInt("uDoorAnimCount", doors->numAnims);
            for (int i = 0; i < doors->numAnims; ++i) {
                const auto &a = doors->anims[static_cast<size_t>(i)];
                const std::string idx = "[" + std::to_string(i) + "]";
                setIVec4(("uDoorAnimCell" + idx).c_str(), glm::ivec4{a.cell, a.dir});
                setIVec4(("uDoorAnimStates" + idx).c_str(), glm::ivec4{a.from, a.to, 0, 0});
                const glm::vec4 t{a.progress, a.shake, 0.f, 0.f};
                setUniform4fv(getUniformLocation(("uDoorAnimT" + idx).c_str()),
                              1,
                              glm::value_ptr(t));
            }
        } else {
            setInt("uDoorAnimCount", 0);
        }
    }
};

struct NODISCARD UColorTexturedShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~UColorTexturedShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        assert(uniforms.textures[0] != INVALID_MM_TEXTURE_ID);

        setColor("uColor", uniforms.color);
        setMatrix("uMVP", mvp);
        setTexture("uTexture", 0);
    }
};

struct NODISCARD FontShader final : public AbstractShaderProgram
{
private:
    using Base = AbstractShaderProgram;

public:
    using Base::AbstractShaderProgram;

    ~FontShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        assert(uniforms.textures[0] != INVALID_MM_TEXTURE_ID);
        auto functions = Base::m_functions.lock();

        setMatrix("uMVP3D", mvp);
        setTexture("uFontTexture", 0);
        setViewport("uPhysViewport", deref(functions).getPhysicalViewport());
    }
};

struct NODISCARD PointShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~PointShader() final;

private:
    void virt_setUniforms(const glm::mat4 &mvp, const GLRenderState::Uniforms &uniforms) final
    {
        setColor("uColor", uniforms.color);
        setMatrix("uMVP", mvp);
    }
};

struct NODISCARD BlitShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~BlitShader() final;

private:
    void virt_setUniforms(const glm::mat4 & /*mvp*/,
                          const GLRenderState::Uniforms & /*uniforms*/) final
    {}
};

struct NODISCARD FullScreenShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~FullScreenShader() final;

private:
    void virt_setUniforms(const glm::mat4 & /*mvp*/, const GLRenderState::Uniforms &uniforms) final
    {
        setColor("uColor", uniforms.color);
    }
};

struct NODISCARD AtmosphereShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~AtmosphereShader() final;

private:
    void virt_setUniforms(const glm::mat4 & /*mvp*/,
                          const GLRenderState::Uniforms & /*uniforms*/) final
    {
        setTexture("uTexture", 0);
    }
};

struct NODISCARD TimeOfDayShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~TimeOfDayShader() final;

private:
    void virt_setUniforms(const glm::mat4 & /*mvp*/,
                          const GLRenderState::Uniforms & /*uniforms*/) final
    {}
};

struct NODISCARD ParticleSimulationShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~ParticleSimulationShader() final;

private:
    void virt_setUniforms(const glm::mat4 & /*mvp*/,
                          const GLRenderState::Uniforms & /*uniforms*/) final
    {}
};

struct NODISCARD ParticleRenderShader final : public AbstractShaderProgram
{
public:
    using AbstractShaderProgram::AbstractShaderProgram;

    ~ParticleRenderShader() final;

private:
    void virt_setUniforms(const glm::mat4 & /*mvp*/,
                          const GLRenderState::Uniforms & /*uniforms*/) final
    {}
};

/* owned by Functions */
struct NODISCARD ShaderPrograms final
{
private:
    Functions &m_functions;

private:
    std::shared_ptr<AColorPlainShader> m_aColorShader;
    std::shared_ptr<UColorPlainShader> m_uColorShader;
    std::shared_ptr<AColorLineShader> m_aLineShader;
    std::shared_ptr<UColorLineShader> m_uLineShader;
    std::shared_ptr<AColorTexturedShader> m_aTexturedShader;
    std::shared_ptr<UColorTexturedShader> m_uTexturedShader;

private:
    std::shared_ptr<RoomQuadTexShader> m_roomQuadTexShader;

private:
    std::shared_ptr<FontShader> m_font;
    std::shared_ptr<PointShader> m_point;
    std::shared_ptr<BlitShader> m_blit;
    std::shared_ptr<FullScreenShader> m_fullscreen;
    std::shared_ptr<AtmosphereShader> m_atmosphere;
    std::shared_ptr<TimeOfDayShader> m_timeOfDay;
    std::shared_ptr<ParticleSimulationShader> m_particleSimulation;
    std::shared_ptr<ParticleRenderShader> m_particleRender;

public:
    explicit ShaderPrograms(Functions &functions)
        : m_functions{functions}
    {}

    DELETE_CTORS_AND_ASSIGN_OPS(ShaderPrograms);

private:
    NODISCARD Functions &getFunctions() { return m_functions; }

public:
    void resetAll();

public:
    // attribute color (aka "Colored")
    NODISCARD const std::shared_ptr<AColorPlainShader> &getPlainAColorShader();
    // uniform color (aka "Plain")
    NODISCARD const std::shared_ptr<UColorPlainShader> &getPlainUColorShader();
    NODISCARD const std::shared_ptr<AColorLineShader> &getLineAColorShader();
    NODISCARD const std::shared_ptr<UColorLineShader> &getLineUColorShader();
    // attribute color + textured (aka "ColoredTextured")
    NODISCARD const std::shared_ptr<AColorTexturedShader> &getTexturedAColorShader();
    // uniform color + textured (aka "Textured")
    NODISCARD const std::shared_ptr<UColorTexturedShader> &getTexturedUColorShader();

public:
    NODISCARD const std::shared_ptr<RoomQuadTexShader> &getRoomQuadTexShader();

public:
    NODISCARD const std::shared_ptr<FontShader> &getFontShader();
    NODISCARD const std::shared_ptr<PointShader> &getPointShader();
    NODISCARD const std::shared_ptr<BlitShader> &getBlitShader();
    NODISCARD const std::shared_ptr<FullScreenShader> &getFullScreenShader();
    NODISCARD const std::shared_ptr<AtmosphereShader> &getAtmosphereShader();
    NODISCARD const std::shared_ptr<TimeOfDayShader> &getTimeOfDayShader();
    NODISCARD const std::shared_ptr<ParticleSimulationShader> &getParticleSimulationShader();
    NODISCARD const std::shared_ptr<ParticleRenderShader> &getParticleRenderShader();

public:
    void early_init();
};

} // namespace Legacy

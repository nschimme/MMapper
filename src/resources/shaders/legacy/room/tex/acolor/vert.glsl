// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

uniform mat4 uMVP;
layout(std140) uniform NamedColorsBlock
{
    vec4 uNamedColors[MAX_NAMED_COLORS];
};

// Explore-mode fog. When uFogEnabled is 0 nothing below is evaluated.
uniform int uFogEnabled;
uniform ivec4 uFogMin;
uniform ivec4 uFogSize;
uniform sampler2DArray uFogMask;
// Brightness of a base-map room the character has not discovered (mask texel UNDISCOVERED).
uniform float uFogDim;

// Secret exits the character has found. A quad tagged in bits 16-20 of aVertTexCol.w (see
// RoomQuadTag.h) is one form of a secret exit: 1 = door form, 2 = wall form, direction in bits
// 18-20. The door form is drawn only where the cell's bit for that direction is set, the wall
// form only where it is not. Without the texture nothing is found, so a secret stays a wall.
uniform int uFoundEnabled;
uniform ivec4 uFoundMin;
uniform ivec4 uFoundSize;
// An explicit precision: GLSL ES has no default for integer array samplers.
uniform highp usampler2DArray uFoundMask;

// Live door states, all modes. A quad tagged as a door (form 1 or 3, direction in bits 18-20)
// is drawn dimmer when its door is open or broken. State per cell and direction: two bits,
// 0 unknown (as the map says), 1 closed, 2 open, 3 broken. A door that changed a moment ago is
// in the animation list instead and blends from its old state to its new one.
uniform int uDoorEnabled;
uniform ivec4 uDoorMin;
uniform ivec4 uDoorSize;
uniform highp usampler2DArray uDoorMask;
uniform int uDoorAnimCount;
uniform ivec4 uDoorAnimCell[8];
uniform ivec4 uDoorAnimStates[8];
uniform vec4 uDoorAnimT[8];

layout(location = 0) in ivec4 aVertTexCol;

out vec4 vColor;
out vec3 vTexCoord;

float doorAlpha(int state)
{
    return (state >= 2) ? 0.35 : 1.0;
}

void main()
{
#if 0
    // GL_TRIANGLE_FAN
    //  3--2
    //  | /|  Triangles 012 and 023 both use CCW order.
    //  |/ |  Notice that the four vertices are in CCW order.
    //  0--1
    const ivec3 ioffsets[4] = ivec3[4](ivec3(0, 0, 0), ivec3(1, 0, 0), ivec3(1, 1, 0), ivec3(0, 1, 0)); // fan
#else
    // GL_TRIANGLE_STRIP
    //  2--3  Note: Triangle strips alternate CCW/CW winding on every other triangle. This means...
    //  |\ |    triangle 012 is CCW order, but triangle 123 is CW order (backwards).
    //  | \|  Keep in mind that OpenGL does not actually draw the triangle backwards,
    //  0--1    so it does not affect glFrontFace() or the gl_FrontFacing variable.
    const ivec3 ioffsets[4] = ivec3[4](ivec3(0, 0, 0), ivec3(1, 0, 0), ivec3(0, 1, 0), ivec3(1, 1, 0)); // strip
#endif
    ivec3 ioffset = ioffsets[gl_VertexID];

    float fogBrightness = 1.0;
    if (uFogEnabled != 0) {
        // One instance is one room cell, so the whole quad is kept or dropped together.
        // A cell outside the mask is hidden, and so is any cell that is not fully shown
        // (hinted cells are hidden until frontier hints exist). An undiscovered base-map
        // room (texel 192/255) is drawn dimmed.
        ivec3 cell = aVertTexCol.xyz - uFogMin.xyz;
        bool shown = all(greaterThanEqual(cell, ivec3(0))) && all(lessThan(cell, uFogSize.xyz));
        if (shown) {
            float texel = texelFetch(uFogMask, cell, 0).r;
            if (texel > 0.99) {
                // fully shown
            } else if (abs(texel - 192.0 / 255.0) < 0.01) {
                fogBrightness = uFogDim;
            } else {
                shown = false;
            }
        }
        if (!shown) {
            vColor = vec4(0.0);
            vTexCoord = vec3(0.0);
            // Outside the clip volume and degenerate: no fragments are generated.
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            return;
        }
    }

    int secretForm = (aVertTexCol.w >> 16) & 3;
    // 1 = door form of a secret exit, 2 = its wall form, 3 = a door of the map.
    if (secretForm == 1 || secretForm == 2) {
        bool found = false;
        if (uFoundEnabled != 0) {
            ivec3 fcell = aVertTexCol.xyz - uFoundMin.xyz;
            if (all(greaterThanEqual(fcell, ivec3(0))) && all(lessThan(fcell, uFoundSize.xyz))) {
                uint bits = texelFetch(uFoundMask, fcell, 0).r;
                found = ((bits >> uint((aVertTexCol.w >> 18) & 7)) & 1u) != 0u;
            }
        }
        // 1 is the door form, which is drawn only once the secret is found.
        if ((secretForm == 1) != found) {
            vColor = vec4(0.0);
            vTexCoord = vec3(0.0);
            gl_Position = vec4(2.0, 2.0, 2.0, 1.0);
            return;
        }
    }

    int texZ = aVertTexCol.w & 0xFF;
    // Bits 16 and up are a secret exit tag (see RoomQuadTag.h); they must not reach the color.
    int colorId = ((aVertTexCol.w >> 8) & 0xFF) % MAX_NAMED_COLORS;

    vColor = uNamedColors[colorId];
    vColor.rgb *= fogBrightness;

    vec3 shake = vec3(0.0);
    if ((secretForm == 1 || secretForm == 3) && uDoorEnabled != 0) {
        int doorDir = (aVertTexCol.w >> 18) & 7;
        int doorState = 0;
        ivec3 dcell = aVertTexCol.xyz - uDoorMin.xyz;
        if (all(greaterThanEqual(dcell, ivec3(0))) && all(lessThan(dcell, uDoorSize.xyz))) {
            doorState = int((texelFetch(uDoorMask, dcell, 0).r >> uint(doorDir * 2)) & 3u);
        }
        float alpha = doorAlpha(doorState);
        for (int i = 0; i < 8; ++i) {
            if (i >= uDoorAnimCount) {
                break;
            }
            if (uDoorAnimCell[i].xyz == aVertTexCol.xyz && uDoorAnimCell[i].w == doorDir) {
                alpha = mix(doorAlpha(uDoorAnimStates[i].x),
                            doorAlpha(uDoorAnimStates[i].y),
                            uDoorAnimT[i].x);
                shake = vec3(uDoorAnimT[i].y, 0.0, 0.0);
            }
        }
        vColor.a *= alpha;
    }
    vTexCoord = vec3(ioffset.xy, float(texZ));
    gl_Position = uMVP * vec4(vec3(aVertTexCol.xyz + ioffset) + shake, 1.0);
}

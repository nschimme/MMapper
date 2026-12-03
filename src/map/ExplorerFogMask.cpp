// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "ExplorerFogMask.h"

#include "RoomHandle.h"

#include <algorithm>

ExplorerFogMask buildExplorerFogMask(const Map &map,
                                     const ExplorerView &view,
                                     const uint8_t undiscoveredTexel)
{
    ExplorerFogMask mask;
    if (!view.isActive()) {
        return mask;
    }
    const auto bounds = map.getBounds();
    if (!bounds) {
        return mask;
    }
    mask.min = bounds->min;
    mask.width = bounds->max.x - bounds->min.x + 1;
    mask.height = bounds->max.y - bounds->min.y + 1;
    mask.depth = bounds->max.z - bounds->min.z + 1;
    mask.texels.assign(static_cast<size_t>(mask.width) * static_cast<size_t>(mask.height)
                           * static_cast<size_t>(mask.depth),
                       ExplorerFogMask::SHOWN);

    map.getRooms().for_each([&](const RoomId id) {
        const Coordinate pos = map.getRoomHandle(id).getPosition();
        if (!mask.contains(pos)) {
            return;
        }
        // Anything not explicitly shown stays hidden.
        mask.texels[mask.indexOf(pos)] = view.isUndiscoveredBase(id) ? undiscoveredTexel
                                         : view.shows(id)            ? ExplorerFogMask::SHOWN
                                                                     : ExplorerFogMask::HIDDEN;
    });
    return mask;
}

std::vector<TexelSpan> diffTexelSpans(const std::vector<uint8_t> &before,
                                      const std::vector<uint8_t> &after,
                                      const int width,
                                      const int height,
                                      const int depth)
{
    std::vector<TexelSpan> spans;
    const size_t w = static_cast<size_t>(width);
    if (before.size() != after.size()
        || before.size() != w * static_cast<size_t>(height) * static_cast<size_t>(depth)) {
        return spans;
    }
    for (int z = 0; z < depth; ++z) {
        for (int y = 0; y < height; ++y) {
            const size_t row = (static_cast<size_t>(z) * static_cast<size_t>(height)
                                + static_cast<size_t>(y))
                               * w;
            size_t first = w;
            size_t last = 0;
            for (size_t x = 0; x < w; ++x) {
                if (before[row + x] != after[row + x]) {
                    first = std::min(first, x);
                    last = x;
                }
            }
            if (first < w) {
                spans.push_back(
                    TexelSpan{static_cast<int>(first), y, z, static_cast<int>(last - first + 1)});
            }
        }
    }
    return spans;
}

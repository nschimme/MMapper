// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 The MMapper Authors

#include "../global/progresscounter.h"
#include "../global/tests.h"
#include "Change.h"
#include "ChangeTypes.h"
#include "ExplorerFogMask.h"

namespace { // anonymous

void testMask()
{
    ProgressCounter pc;
    Map map;
    const auto add = [&](const Coordinate pos, const uint32_t serverId) {
        map = map.applySingleChange(pc, Change{room_change_types::AddPermanentRoom{pos}}).map;
        const RoomId id = map.findRoomHandle(pos).getId();
        map = map.applySingleChange(pc,
                                    Change{
                                        room_change_types::SetServerId{id, ServerRoomId{serverId}}})
                  .map;
        return id;
    };
    const RoomId known = add(Coordinate{0, 0, 0}, 10);
    const RoomId hidden = add(Coordinate{4, 1, 0}, 11);
    const RoomId above = add(Coordinate{0, 0, 2}, 12);
    map = map.applySingleChange(pc,
                                Change{exit_change_types::ModifyExitConnection{ChangeTypeEnum::Add,
                                                                               known,
                                                                               ExitDirEnum::EAST,
                                                                               hidden,
                                                                               WaysEnum::TwoWay}})
              .map;

    // Inactive: nothing is fogged, so the renderer skips the mask altogether.
    TEST_ASSERT(buildExplorerFogMask(map, ExplorerView{}).empty());

    // Active but nothing computed yet: fail closed, only the current room is shown.
    const auto view = ExplorerView::makeActive(nullptr, map, known, {});
    const auto mask = buildExplorerFogMask(map, view);
    TEST_ASSERT(!mask.empty());
    TEST_ASSERT(mask.width == 5 && mask.height == 2 && mask.depth == 3);
    TEST_ASSERT(mask.at(Coordinate{0, 0, 0}) == ExplorerFogMask::SHOWN);
    // One step from the player's room is hidden: there are no frontier hints.
    TEST_ASSERT(mask.at(Coordinate{4, 1, 0}) == ExplorerFogMask::HIDDEN);
    TEST_ASSERT(mask.at(Coordinate{0, 0, 2}) == ExplorerFogMask::HIDDEN);
    // Cells without a room hold nothing to hide, so long connections stay whole.
    TEST_ASSERT(mask.at(Coordinate{2, 1, 1}) == ExplorerFogMask::SHOWN);
    // Outside the bounds is hidden.
    TEST_ASSERT(mask.at(Coordinate{-1, 0, 0}) == ExplorerFogMask::HIDDEN);
    TEST_ASSERT(mask.at(Coordinate{0, 0, 3}) == ExplorerFogMask::HIDDEN);
    (void) above;

    // A shown base reveals its rooms.
    auto base = std::make_shared<ExplorerVisibility>();
    base->visible.insert(above);
    const auto view2 = ExplorerView::makeActive(base, map, std::nullopt, {});
    const auto mask2 = buildExplorerFogMask(map, view2);
    TEST_ASSERT(mask2.at(Coordinate{0, 0, 2}) == ExplorerFogMask::SHOWN);
    TEST_ASSERT(mask2.at(Coordinate{4, 1, 0}) == ExplorerFogMask::HIDDEN);
    TEST_ASSERT(mask2.at(Coordinate{0, 0, 0}) == ExplorerFogMask::HIDDEN);
}

void testUndiscoveredLevel()
{
    ProgressCounter pc;
    Map map;
    const auto add = [&](const Coordinate pos) {
        map = map.applySingleChange(pc, Change{room_change_types::AddPermanentRoom{pos}}).map;
        return map.findRoomHandle(pos).getId();
    };
    const RoomId discovered = add(Coordinate{0, 0, 0});
    const RoomId undiscovered = add(Coordinate{1, 0, 0});
    const RoomId secret = add(Coordinate{2, 0, 0});

    auto base = std::make_shared<ExplorerVisibility>();
    base->visible.insert(discovered);
    base->visible.insert(undiscovered);
    base->undiscoveredBase.insert(undiscovered);
    const auto view = ExplorerView::makeActive(base, map, std::nullopt, {});

    // The default is today's mask: the base map is shown, whatever the fog level will be.
    auto mask = buildExplorerFogMask(map, view);
    TEST_ASSERT(mask.at(Coordinate{0, 0, 0}) == ExplorerFogMask::SHOWN);
    TEST_ASSERT(mask.at(Coordinate{1, 0, 0}) == ExplorerFogMask::SHOWN);
    TEST_ASSERT(mask.at(Coordinate{2, 0, 0}) == ExplorerFogMask::HIDDEN);

    // With a level, only the undiscovered base map changes. A secret stays hidden, a
    // discovered room stays clear, and the base map is never hidden.
    mask = buildExplorerFogMask(map, view, ExplorerFogMask::UNDISCOVERED);
    TEST_ASSERT(mask.at(Coordinate{0, 0, 0}) == ExplorerFogMask::SHOWN);
    TEST_ASSERT(mask.at(Coordinate{1, 0, 0}) == ExplorerFogMask::UNDISCOVERED);
    TEST_ASSERT(mask.at(Coordinate{2, 0, 0}) == ExplorerFogMask::HIDDEN);
    TEST_ASSERT(ExplorerFogMask::UNDISCOVERED != ExplorerFogMask::HIDDEN);
    // Leaving a cell: an undiscovered room becomes discovered, nothing else changes.
    TEST_ASSERT(ExplorerFogMask::texelAfterLeaving(ExplorerFogMask::UNDISCOVERED)
                == ExplorerFogMask::SHOWN);
    TEST_ASSERT(ExplorerFogMask::texelAfterLeaving(ExplorerFogMask::SHOWN)
                == ExplorerFogMask::SHOWN);
    TEST_ASSERT(ExplorerFogMask::texelAfterLeaving(ExplorerFogMask::HIDDEN)
                == ExplorerFogMask::HIDDEN);

    // The player's own room is clear at every level.
    const auto standing = ExplorerView::makeActive(base, map, undiscovered, {});
    mask = buildExplorerFogMask(map, standing, ExplorerFogMask::UNDISCOVERED);
    TEST_ASSERT(mask.at(Coordinate{1, 0, 0}) == ExplorerFogMask::SHOWN);
    (void) secret;
}

} // namespace

static void testDiffTexelSpans()
{
    // 4 x 2 x 2 layout.
    std::vector<uint8_t> a(16, 0);
    std::vector<uint8_t> b = a;
    TEST_ASSERT(diffTexelSpans(a, b, 4, 2, 2).empty());

    b[1] = 9;  // z0 y0 x1
    b[3] = 9;  // z0 y0 x3: same row, one span from 1 to 3
    b[12] = 7; // z1 y1 x0
    const auto spans = diffTexelSpans(a, b, 4, 2, 2);
    TEST_ASSERT(spans.size() == 2);
    TEST_ASSERT(spans[0].x == 1 && spans[0].y == 0 && spans[0].z == 0 && spans[0].length == 3);
    TEST_ASSERT(spans[1].x == 0 && spans[1].y == 1 && spans[1].z == 1 && spans[1].length == 1);

    // Applying the spans turns one image into the other.
    std::vector<uint8_t> c = a;
    for (const TexelSpan &s : spans) {
        for (int i = 0; i < s.length; ++i) {
            const size_t at = (static_cast<size_t>(s.z) * 2 + static_cast<size_t>(s.y)) * 4
                              + static_cast<size_t>(s.x + i);
            c[at] = b[at];
        }
    }
    TEST_ASSERT(c == b);

    // A different layout is refused (fail closed: nothing is patched).
    TEST_ASSERT(diffTexelSpans(a, std::vector<uint8_t>(8, 1), 4, 2, 2).empty());
}

namespace test {
void testExplorerFogMask()
{
    testDiffTexelSpans();
    testMask();
    testUndiscoveredLevel();
}
} // namespace test

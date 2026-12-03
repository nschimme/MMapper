# Explorer Mode: Plan (v2.4, advisor-reviewed, decisions settled)

## 1. Goal

Ship a full MUME map, but let the player see only what their character has discovered. Secret
exits stay walls until found, and what is only reachable through one stays hidden until then.
Rooms that are not hidden (see "Visibility default" below) are shown without being discovered.
Doors animate when they open and close (in every mode).

Non-goals:
- Not anti-cheat. The full map still ships in the file; this is spoiler avoidance.
- Mappers keep full visibility in Map mode.
- No change to the map file format.

## 2. Decisions

Settled:

| Topic | Decision |
|---|---|
| Base | Use MUME/MMapper PR #566 for the GMCP `Room.Known` data layer. Do not use its red-dot overlay as the product. |
| Mode | New `MapModeEnum::EXPLORE` beside `PLAY`, `MAP`, `OFFLINE`. |
| Hidden exits | Closed (a plain wall) until discovered. |
| Server data wins | A live server observation always overrides cached or transient data. |
| Room.Known negotiation | `Room.Known 1` goes in the first `Core.Supports.Set`, before login, when Explore is the configured mode at connect (as the #566 branch did for everyone, which is the only sequence known to work against mume.org). Outside Explore it is not negotiated. Switching to Explore mid-session adds it on demand; an `Add` that changes nothing is not repeated as a `Set`. |
| Fail direction | Fail closed: anything whose status is unknown stays fogged. |
| Visibility default | **Changed (v2.3).** A room that is not hidden is visible without being discovered: reachable from the base map's seed rooms (the rooms "Export Base Map" keeps) through exits that are not secret, or whose secret the character has found. Only what is behind an undiscovered secret stays fogged, plus anything the map cannot reach from a seed. Known rooms (`Room.Known`) and the current room stay visible as before. The walk is the same code as the export (`World::findBaseMapRooms`), with the discovered exits as the one difference. If the map holds none of the seed rooms, Explore falls back to the old rule (known rooms only) and logs it once. |
| Door reset | Every 60 minutes of **real time**; transient door state expires on that interval (monotonic clock, injectable for tests). |
| Name | "Explore" in menus and status, matching "Play" and "Map". |
| Offline mode | Stays a "show everything" mode. Switching to it from Explore warns "This reveals the full map." "Disconnected Explore" means using Explore while not connected, from the cached profile. |
| Rooms with no server ID | Visible when not hidden (reachable from a seed through non-secret exits, see above). Otherwise fogged, unless the path machine has placed the player there this session. They have no stable key, so they cannot be persisted and fog again next session. |
| Group beacons on fogged rooms | The beacon is shown with the room drawn as a bare marker. Your own position is always shown. |
| #566 | Coordinate with its author, rebase onto master, and land the data layer first (the extension path, not a fork). |

**Why the default changed (v2.3), settled.** The fog of war hides true secrets only. The base
map is not a secret (it is what "Export Base Map" publishes), so it is always visible, with or
without the `Room.Known` stream. Fog covers what is behind an undiscovered secret and anything
the base map cannot reach from a seed. Fog levels dim them (section 3.4); they never hide them.
Without this rule a character whose `Room.Known` list never arrives saw an empty map.

**Glimpsed and visited, decided:** they are the same thing. `Room.Known` already includes rooms
seen through an exit, so it is the "visited" set. No separate "entered" tracking is needed.
**Frontier hints were dropped (deleted from the code):** with the base map visible there is
nothing left to hint at.

## 3. UX specification

### 3.1 Vocabulary (menus, status bar, settings, docs)

- **Explore mode**: the mode. Menu "Explore", status "Explore mode".
- **Fog**: the effect hiding true secrets (see "Visibility default"). UI label "Fog".
- **Discovered**: a room your character knows (entered or seen through an exit) or a secret
  exit you found. Never "visited".
- **Frontier** is no longer a concept (see section 2).

### 3.2 Entering and leaving

- Mapper menu gets "Explore" beside Play, Map, Offline. The parser gets `_mode explore`. The
  mode persists in config (`isValidMapMode` must accept it).
- Leaving Explore for Play, Map, or Offline asks for confirmation: "This will show the full
  map." (one click would otherwise be a silent spoiler). A "Don't ask again" box is allowed.
- **Explore is read-only (decided and implemented).** The map refuses every edit while Explore
  is the mode (`MapFrontend::setReadOnly()`: `applyChanges`, undo and redo), whatever the UI
  does. The edit tools are disabled with the tooltip "Switch to Map mode to edit". Tension,
  listed under risks: fixing a stale map needs Map mode, which reveals everything.
- The one exception is the path machine's backfill of server IDs
  (`room_change_types::SetServerId`; `onlyServerIdBackfill()` drops everything else, including
  `HIDDEN` door flags, `NO_MATCH` and room updates). It is applied with
  `MapFrontend::applyBackfill()`: not undoable, and when the map was unmodified the saved map is
  re-baselined to the result before anyone is told, so there is no modified title, Save stays
  disabled and nothing prompts "save changes?". The cost is that backfilled IDs reach the disk
  only through a later explicit save; otherwise the next session fills them in again. A map
  that was already modified stays modified, and its saved map is not touched.

### 3.3 States

| State | Behaviour |
|---|---|
| Connected, list loaded | Normal Explore view. |
| Connected, list loading, cache present | Use the cache; "Updating discoveries..." status item. |
| Connected, list loading, no cache | Current room visible; rooms appear (without animation) as list chunks arrive; the rest stay fogged. Status item explains and shows progress. |
| Server does not offer `Room.Known` | **Stay in Explore**: current room plus any cache, with a persistent notice. Never fall back to a mode that reveals the map. |
| Disconnected | Cached profile if any; otherwise an empty-map hint "Connect to begin exploring". |
| Character not yet identified | Current room only until GMCP identifies the character. |
| Room with no server ID | Fogged (see section 2). |
| Current room | Always visible. |

### 3.4 Fog strength (one control)

The fog levels apply to the **undiscovered base map**: rooms that are not hidden (see
"Visibility default") but that the character has not discovered. They are dimmed, never hidden:
no level removes a base-map room. True secrets are hidden at every level, and the current room
is always clear.

Preferences > Graphics, beside the weather sliders: a preset dropdown **Off / Subtle / Medium /
Severe**. **Subtle is the default** (it was Off until the shader drew the levels and someone had looked at
them on a real map). Off means: the undiscovered base map is then fully clear and only secrets are hidden.
The mask stores the level as the texel of an undiscovered base room (`ExplorerFogMask::
UNDISCOVERED`; Off writes `SHOWN`). The room-cell shader dims that texel by the level's brightness
(`uFogDim`) and hides every other value below `SHOWN`. The levels are brightness-only for now:
no desaturation, parchment tint or softened edge yet, whatever the matrix below says.
There is no switch for frontier hints: they were dropped.

Layer matrix (what an **undiscovered base-map** room shows). The base map is not a secret, so
no layer of such a room is ever hidden: every layer dims with the level.

| Layer | Off | Subtle | Medium | Severe |
|---|---|---|---|---|
| Terrain | clear | dimmed, desaturated | parchment tint, softened edge | strongly dimmed, never dissolved |
| Mob and load overlays (herbs, treasure...) | clear | dimmed | dimmed | strongly dimmed |
| Infomarks and labels | clear | dimmed | dimmed | strongly dimmed |
| Exits, walls, doors | clear | dimmed | dimmed | strongly dimmed |
| Connections from a discovered room toward an undiscovered one | full line | full line | full line | full line |
| Room and door names | clear | dimmed | dimmed | strongly dimmed |

Hidden at every level, whatever the preset: rooms behind an undiscovered secret, undiscovered
secret exits and their door names (`hideUndiscoveredExits` already does this), and infomarks
and labels that sit over a hidden cell (infomarks are positional, so they need the mask in
the infomark and font shaders, not a remesh).

**Decided (v2.3):** every layer dims, none is hidden, so the map never contradicts Find Rooms,
which reports the whole base map. Default level: **Subtle** (decided by the user after looking at it on the shipped map; a public
map only needs a light "you have not been here" cue). **Frontier hints are gone**: with the base
map visible and found secrets part of the walk, there is nothing to hint at.

**Requirement for the shader slice.** When the player leaves a cell whose base value is
`UNDISCOVERED`, patch it to `SHOWN`, not back to the base value: the player has stood there, so
it is discovered, and the mask only catches up when the `Room.Known` update arrives. Every
other value is restored from the base as now.

**Existing issue, outside this work.** "Export Base Map" removes rooms and exits but keeps every
infomark, and infomarks are positional. A mark over a room the export removes would still be
published. Whether any such mark exists on the shipped map has not been checked.

### 3.5 Motion

- **Discoveries:** a room fades in over about 400 ms when a `Room.Known.Add` arrives *after* the
  list transfer has finished and the room is on screen. This covers the rooms revealed through
  exits when you step somewhere new. Adds that arrive during the transfer, and cache loads,
  appear with no animation, so a minute-long first load does not cause thousands of fades.
- **Doors:** a door swings about 250 ms when a live observation changes a fresh state while you
  are in the room. State learned on entry, after a stale gap, or first seen, snaps.
- **Secret exits found:** the door animation plays once.
- **"Animate doors" is a general graphics setting that applies in every mode**, not part of the
  Fog group. "Animate discoveries" lives in the Fog group. A "Reduce motion" option disables
  all animations.

### 3.6 Consistency across the app

- Mapping Hints dots (missing ID, unsaved changes) are suppressed in Explore
  (`MapCanvas::paintDifferences()`; found by looking at the running app: they marked every room).
- Names, door names, infomarks, tooltips, the room panel, Find Rooms, and path commands use the
  same visibility policy, so the map never contradicts itself.
- **Path finding and the path overlay only use discovered rooms and exits.** The overlay is not
  a spoiler only because of this restriction.
- **Group beacons:** a member standing on a fogged room would reveal that it exists. See the
  settled decision in section 2.

## 4. Architecture

### 4.1 Data

| Data | Lifetime | Home | Persisted |
|---|---|---|---|
| Door open/closed/broken | 60 min TTL | `DoorTracker` (session; phase 4) | no |
| Discovered secret exits | permanent, per character | `KnownRoomsTracker` plus `DiscoveredExitsStore` (`.exits` file) | yes |
| Known rooms | permanent, per character | `KnownRoomsTracker` plus `KnownRoomsStore` (`.bin` file) | yes |
| Fog mask, found mask, door-state texture | derived | renderer; patched in place from a CPU mirror (planned: one world-state texture) | no |

- Trackers follow the repo pattern (`AdventureTracker`, `MumeClock`): created in `MainWindow`
  with a `GameObserver&`, subscribed to GMCP signals, exposing state and a change signal.
  `GameObserver` stays a thin signal hub (unlike #566, which put `KnownRooms` in it).
- Keys use `ServerRoomId` (stable across map edits), plus direction for exits.
- Persistence: two small binary files per server and character, not one profile. The known-room
  history (`KnownRoomsStore`, `.bin`, a sorted `uint32` array, so no assumption about the ID
  range) is re-fetchable from the server. The discovered-exit list (`DiscoveredExitsStore`,
  `.exits`) is client-only and irreplaceable, so it is kept apart: a completed room list can
  never touch it, and a damaged file is renamed to `.corrupt` (or the next free `.corrupt.N`)
  rather than overwritten. Both use `QSaveFile` on the GUI thread behind a 2 s single-shot
  timer, flushed on destruction. This removes #566's worker threads.
- Precedence: live server data overwrites cache and transient state. A completed
  `Room.Known.List` replaces the cache. The server omitting a hidden exit updates the door
  state but never deletes a discovered exit.

### 4.2 Visibility policy

One pure-C++ policy answers whether a room is visible (`ExplorerVisibility`, `ExplorerView`),
and provides an effective exit view that hides undiscovered secret exits. Every consumer calls
it.

**The policy does not call #566's `Snapshot::isUndiscovered()`.** That function fails open: it
returns `complete && !contains(id)`, so until the terminated list arrives nothing counts as
undiscovered. Explore needs the opposite. The policy computes visibility itself: a room is
visible if it is in the cache, in the chunks received so far, in the live adds, or is the
current room. Everything else is fogged.

**A partial list is trusted for additions, never removals.** Only a completed
`Room.Known.List` removes stale IDs. So rooms appear as chunks arrive, instead of a new player
facing a fully fogged map for a minute or more.

## 5. Rendering

- **Fog as material.** A small R8 visibility mask (one texel per room cell, per z-layer, with a
  second channel for a reveal timestamp) is sampled by the room-cell shader (terrain, trails,
  overlays, walls and doors) and, later, the font shader. Connection lines do not sample it (see
  'Connection lines'). Layer fading and depth keep working, no extra pass. Patch with
  `glTexSubImage`: no remeshing on discovery.
- **Look.** Noise-threshold dissolve (hand-inked edges), parchment tint, optional time-of-day
  colour coupling; reuse the weather noise texture.
- **Connection lines (decided).** A connection, and the door name on it, is meshed only when
  every room it touches is in the base `visible` set (`exploreConnectionShown()`, checked where
  `ConnectionDrawer` emits geometry). The set is the service's base visibility, which does not
  depend on where the player stands, so stepping never remeshes. Undiscovered base-map rooms are
  in it, so a line from a discovered to an undiscovered room still draws in full. This is done on
  the CPU and not with a fragment test of the fog mask, because the mask keeps empty cells
  shown on purpose (so long lines between shown rooms are not cut): a line between two hidden
  rooms crosses mostly empty cells and its middle would show where they are. A shader fix would
  need both end cells on every vertex. A visibility set that only grows is meshed in the
  background while the old meshes keep drawing; one that loses rooms, or starts Explore, drops
  the meshes at once (`exploreVisibleOnlyGrows()`). On the shipped map, with nothing known or
  found, this culls about 36% of the connection triangle vertices and 38% of the quad vertices.
  Follow-up: infomarks and labels over hidden cells use a different batch path and are not
  culled yet.
- **Hidden exits.** The effective exit view runs in `visitRoom()` and `Connections.cpp`.
  Until Phase 4, finding a secret exit starts a remesh in the background while the current
  meshes keep drawing (`exploreExitsOnlyReveal()`; a change that could hide something still
  drops the meshes at once). That is correct but slow: the door shows only after the whole map
  is meshed again. Phase 4 removes the remesh for the door itself (see the Phase 4 row).
- **Doors (all modes).** A stable door index per door quad; a small state texture or UBO holds
  `(target state, start time)`; the vertex shader swings the leaf about its hinge with ease-out,
  a slam bounce, and a splinter shake for broken doors. Mostly procedural.
- Must compile for desktop GL and WebGL (ES 3.0).

## 6. Spoiler-surface audit

Canvas meshes, connections, room and door names, infomarks, labels, tooltips, room panel, Find
Rooms, selection, path finding and speedwalk, `_dirs` output, zoom-to-fit and scroll extents,
group markers, exports, and **Offline mode's room descriptions and walking** (see section 2).

## 7. Phases (and which modes see changes)

| Phase | Work | Modes affected |
|---|---|---|
| 0 | **Landed on this branch.** Unchanged #566 port, then: no default negotiation, `KnownRoomsStore`, fail-closed semantics, `KnownRoomsTracker` (disabled by default). Coordinating with the #566 author is a separate, human step. | none (one parser change, see below) |
| 1 | **Landed on this branch** (read-only enforcement moved to Phase 2): the tracker (runs while Explore is the mode), `EXPLORE` mode, the visibility policy and effective exit view (`src/map/ExplorerVisibility`), and discovered-exit recording and persistence. The policy has no consumer yet, and its `placedRooms` input is defined but nothing feeds it. | Explore |
| 2 | **Started.** Landed: the visibility service and the first consumer, undiscovered secret exits meshed as plain walls (`hideUndiscoveredExits`, applied to the map on the mesh worker thread). Find Rooms now reports only shown rooms, and no route through a hidden room. Infomarks over hidden rooms are no longer drawn (done, not yet seen in the app; see "Infomarks in Explore" below). Also landed (tested, not yet seen in the app): `ExplorerRestriction` (`MapData::getExplorerRestriction()`) keeps `_dirs`, `_search` and Find Rooms out of hidden rooms and undiscovered secret exits; the click tooltip, room selection (and so its highlight and log preview) skip hidden rooms; a hidden room id in a parser command (`_room goto`, `getOtherRoom`) answers "What RoomId?". Read-only enforcement is done. Done since: `_mark` and the infomark dialog (unreachable in Explore), the id-taking parser commands, `_room goto` (refused), the description panel and the hint dots. Decided as is: group beacons, scroll extents (section 11). Seen in the app on the shipped map (section 11 step 1). | Explore |
| 3 | **Started.** Landed: the pure mask builder (`src/map/ExplorerFogMask`, tested), and the fog in the room-cell vertex shader (`room/tex/acolor`), which covers terrain, trails, overlays, walls and doors in one place. The service builds the base mask on its worker; `ExplorerFogTexture` uploads it (R8 2D array, nearest, alignment 1, limits checked, fail closed) and patches the player's cell each step. Hinted (frontier) cells are hidden until Phase 5. Seen on the shipped map at Subtle and Severe (desktop GL under Mesa); the shader passed glslang for GL 330 and ES 300 before the dimming was added, and the dimming itself has not been run on ES or WebGL. Landed: connection lines and door names are culled at mesh time (see 'Connection lines' under section 5). Landed: the preset dropdown (Off, Subtle, Medium, Severe; Off by default). Landed since: the fog and found textures are patched in place, not replaced (section 11). Next: dim infomarks, labels and names (other shaders) by the same level. (The experimental flag was removed early, at the user's request.) | Explore |
| 4 | **Landed except the items below** (user decision: in scope for this branch). `DoorTracker` (`src/observer/DoorTracker`, tested with an injectable clock) learns doors from `Room.Info` and from `Room.UpdateExits` (what MUME sends when a door changes while you stand in the room; it has no room id and lists only the changed exits), reports every sighting, and animates only a live change in the room you stand in; first sight, re-entry and a stale gap snap; entries expire after 60 minutes. `resolveDoorCells` (`src/observer/DoorCells`, tested) puts a change on both halves of a two-way door. `DoorStateTexture` (R16UI array texture, two bits per direction, one texel patch per change) and the room shader draw a door dimmer when it is open or broken and blend over 250 ms (`animateDoors`, default on, with a checkbox in Preferences > Graphics > Room Details), with a shake for a broken one. Doors of the map carry their direction in the quad tag (`FormEnum::PLAIN_DOOR`). It is a fade, not a swing about the hinge. Seen working offline in Play mode on a hand-made map (section 11); never against real MUME, in Explore, or with the shake. Still to do: secret exits as a door state (so a find plays the door animation and needs no remesh), connection lines and door names reading the state, and "Reduce motion" (Phase 5). | **all modes** |
| 5 | Reveal animation, reduce motion, docs (frontier was dropped, see section 2) | Explore (reduce motion: all) |

Phase 4 (including `DoorTracker`) does not depend on Explore and can ship first.

**Phase 4 design for secret doors.**
- Doors and walls are `RoomQuadTexVert` quads on the same instanced room shader that reads the
  fog mask (`room/tex/acolor`): `w = colorId << 8 | tex_z`, bits 16 to 31 are free, and the wall
  orientation is part of `tex_z`. A door is therefore identified by its cell and orientation;
  no per-quad index is required.
- In Explore, mesh every secret exit twice, as a wall quad and as a door quad. The vertex
  shader drops the one that does not match the door's state, as the fog shader drops a quad.
- Door states are closed, open, broken and undiscovered secret, in a small state texture keyed
  by cell and direction (a plain 2D texture or a texture buffer; if an array texture is
  unavoidable, use only the layer-aware upload calls). Finding a secret is one texel patch plus
  the swing. Fail closed: an unbound or missing texture draws a secret as a wall.
- Connection lines and door names are separate meshes. Until their shaders read the state they
  stay on the background remesh, which is safe because nothing leaks before the find.
- `hideUndiscoveredExits` stays for everything that is not a mesh (Find Rooms, path finding,
  the room panel).
- **Slice A (instant reveal), in order.** (1) The found-secret mask (`ExplorerFoundMask`,
  `ExplorerSecrets`): one byte per cell with a bit per direction, both sides of a door, built on
  the visibility worker beside the fog mask; `foundSecretTexels()` gives the texels one new find
  sets. (2) The tag in bits 16 to 20 of the instance word (`RoomQuadTag.h`: form door/wall and
  direction) and the colour decode `(w >> 8) & 0xFF`. (3) `ExplorerFoundTexture`: an R8UI 2D
  array texture on its own unit (`FOUND_TEXTURE_UNIT = 2`), uploaded and patched only with the
  layer overloads of `QOpenGLTexture`, and the room shader that keeps the door form where the
  bit is set and the wall form where it is not (an unbound texture means not found). A find is
  patched into the texture at once (`MainWindow::patchFoundSecrets`), without waiting for the
  worker; patches only set bits and are re-applied on top of every newer base. The sampler is
  declared `highp`: GLSL ES has no default precision for integer array samplers (the ES prefix
  only declares one for `sampler2DArray`). (4) The mesher (`visitRoomExits()` in
  `MapCanvasRoomDrawer.cpp`) emits both forms for each secret exit when Explore passes it the real
  map (`VisitRoomOptions::secretSource`): the door form is what the real exit draws once found
  (wall, door, up/down marker, from its real data), the wall form is the plain wall it draws
  until then (nothing for up and down). Streams, connection lines and door names are not tagged
  and still come from the map with undiscovered secrets removed, so they appear with the
  background remesh. Outside Explore nothing is tagged and the output is identical to before.
  Checked on the shipped map (29,939 rooms): the 2,822 hidden exits are exactly the tagged ones
  (2,055 horizontal with one wall-form quad each, 767 vertical with none; 2 to 3 door-form quads
  each), the door form equals the old drawing of the real exit, the wall form equals the old
  drawing of the exit with the secret removed, and every other call is unchanged.
- There is no QML canvas in this tree (`libmm_qml_canvas.a` in an old build directory has no
  target), and the room shader has no ES or wasm variant: all of them use
  `legacy/room/tex/acolor`, so one shader covers desktop GL, ES 3.0 and WebGL2. Not yet run on ES
  or WebGL2.
- The rooms behind a found secret appear after the visibility recompute (about 0.85 s on the
  shipped map). An incremental flood from the found exit that patches the fog mask directly is a
  possible later step.

**Infomarks in Explore.** Infomarks are meshed on the GUI thread (`getInfomarksMeshes()`), not
with the room meshes, and are positional, so the fog mask cannot hide them. `drawInfomark()`
(the one place that emits a mark, also used for the selection) skips a mark when
`exploreInfomarkShown()` says so: not when any cell the mark covers holds a room that is not in
the base visible set. A label covers the cell of its anchor, a line or arrow every cell along it
(`infomarkCells()`, sampled half a cell apart; a mark too long to check is hidden). A mark
wholly over empty cells stays, like the fog mask's empty cells; a null set (not exploring)
hides nothing; an empty set (nothing computed yet) hides every mark. A change of the visible
set sets a flag that rebuilds the infomark meshes at the start of the next frame
(`hostPaintGL()`: `updateBatches()` runs before anything is drawn), so no stale mesh is ever
drawn; the room meshes keep their own stricter rule (`exploreVisibleOnlyGrows()`). On the
shipped map (599 marks, nothing known or found) 144 are culled: 127 of 544 labels, 4 of 6
lines and 13 of 49 arrows. Limits: a label's text can extend past its anchor cell, so a label
anchored in an empty cell beside a hidden room is still drawn; marks over the current room are
drawn only if the room is in the base set. "Export Base Map" still keeps every infomark.

**Gating (history):** the flag that hid the menu entry and `_mode explore` was removed early, at
the user's request, before the fog existed. The fog now exists, so Explore is coherent.

## 8. Tests

- Policy matrix: each visibility and exit state against each consumer.
- Precedence: cache before and after a live message.
- Tracker tests with an injectable clock: TTL expiry, re-hide on omission, snap versus animate,
  bulk load does not animate.
- Mask builder; a per-draw-path leak test for every shader drawing map content.
- Mode tests: read-only, leave-Explore confirmation, persistence, `Room.Known` absent.

## 9. Risks

- Fog sampled in material shaders must composite per layer; needs a spike.
- A missed shader leaks a hint; the per-draw-path test mitigates it.
- Mask size on very large maps.
- Browser builds have no durable file store until an IndexedDB layer exists.
- Fixing a stale map needs Map mode, which reveals everything.
- Bundled map loaded read-only in Explore, and what happens to a user's custom map.

## 10. Phase 0 notes for Phase 1

- **Core.Supports.Set resets the module.** If the player's own MUD client sends
  `Core.Supports.Set`, `MudTelnet::resetGmcpModules()` drops `Room.Known`. The tracker re-adds
  it before each list request, but a set arriving mid-transfer can still interrupt that
  transfer. Done: `KnownRoomsTracker::onClientSupportsSet` re-requests, called from the proxy,
  and skipped until a character is known (clients send their Set at connect, before login).
- **Behaviour change outside Explore.** The ported `JsonDoc.h` change makes top-level `null`,
  `true`, and `false` parse as scalars for all GMCP, not only `Room.Known`. It is small and the
  suite passes, but it is not strictly neutral.
- **Shutdown order.** `~MainWindow` deletes the connection listener (and so the `Proxy`, which
  fires the disconnect hooks) in its body, while its child objects, including the tracker, are
  still alive. New MainWindow-owned components hooked to `GameObserver` rely on this.
- **Explore is read-only.** `PathMachine::scheduleAction()` used to apply its change list in
  every mode except Offline. In Explore it now applies only `SetServerId` changes (see section
  3.2); Play, Map and Offline are unchanged. The map itself refuses all other edits while
  Explore is the mode, and `MainWindow::syncEditAccess()` disables the creation tools, the
  selection-based edit actions, the force-room action and undo/redo, switching an armed
  creation tool back to "Move map". Edits made by parser commands (`_set ...`) go through the same
  gate and are refused; the command reports "execute failed".
- **Non-blocking:** Explore reuses `map.png` as its icon, so its
  button looks like Map mode's; and `exploreModePersistenceTest` should snapshot and restore the whole
  configuration through `writeTo`/`readFrom` instead of two fields.
- **Server assumption, verified in the server source** (`add_gmcp_exit` and `can_see_exit` in
  `commands/act.enviro.c`). A closed hidden exit is sent with the `hidden` flag only if the
  character knows it (`knows_hidden_exit`); otherwise it is sent as `NOT_SHOWN` with no flags,
  no keyword and no target id. So `recordHiddenExits` records finds correctly. Two cases to
  know: an open hidden door is visible to everyone and carries the flag (so seeing it open
  counts as finding it), and a wizlit god sees every exit. Not yet confirmed against the live
  mume.org server, which may differ from this source.
- **How modification works, and the read-only decision (decided).** There is no map autosave
  (only remote-edit drafts autosave). `MapFrontend::isModified()` is `m_current != m_saved`, a
  structural comparison, so any path-machine edit made the window modified, enabled Save and
  made `maybeSave` prompt "save changes?" on close, new and open, as it still does in Play. The
  user decided: block all edits except server-ID backfill, never offering the map for saving.
  Implemented by re-baselining the saved map with each allowed backfill (see section 3.2),
  before `sig_onDataChanged` fires, because the title bar and `maybeSave` read `isModified()`.
- **Explore-mode secret exits are removed at one choke point.** Mesh generation reads a map in
  which undiscovered hidden exits are already removed, instead of patching each exit read in
  `visitRoom` and `Connections`. This covers walls, connection lines, flows, door names and
  the other side of the door. It relies on the unverified `"hidden"` assumption above: if the
  server lists unfound secret exits, nothing is hidden, which is never worse than today.

## 11. Handoff to the next session

**State.** Branch `claude/affectionate-thompson-b2n9aj`, last commit at the time of writing
`0ff76a4ae`. `git log @{u}..HEAD` lists exactly the commits that are local only (the remote is
`nils`). There is no PR: ask before pushing or opening one. Phases 0 to 2 are done, Phase 3 is done except for dimming infomarks, labels and
names, Phase 4 is landed except the items below (section 7), Phase 5 is untouched except that
frontier was deleted. The full suite passes (`ASAN_OPTIONS=detect_leaks=0
QT_QPA_PLATFORM=offscreen ctest`; without the first variable fontconfig leaks fail most tests
here).

**What Explore does now** (seen running on the shipped map, no connection): it shows the base
map, hides what is behind an undiscovered secret, and dims the undiscovered base map by the fog
level (Preferences > Graphics, default Subtle). A map without the base map's seed rooms draws
nothing and says so. Explore is read-only; text commands, the description panel, hint dots,
selection, tooltips, Find Rooms, path finding and infomarks all follow the same visibility.

**What doors do now, in every mode.** `DoorTracker` learns door state from `Room.Info` and from
`Room.UpdateExits` (no room id, only the changed exits, `false` for a removed one; applied to the
room of the last `Room.Info`; the enum name was wrongly `Room.Update.Exits`). It reports every
sighting, because the other half of a door may have been seen since; only a live change in the
room you stand in animates. `resolveDoorCells` applies a change to both exits of a two-way door
and lets a fresh state on one side survive the other side expiring. The room shader draws a door
glyph solid when closed or unknown and faint when open or broken, with a 250 ms fade (not the
planned swing). "Animate doors" is in Preferences > Graphics > Room Details. The known-rooms
tracker also reads `hidden` exits from `Room.UpdateExits`, so a secret found in place can show
without leaving the room.

**Decided by the user:** fog default Subtle; Phase 4 is in scope; frontier hints deleted; "Export
Base Map" keeps publishing every infomark (do not change it). Group beacons and scroll extents stay
as they are (section 2).

**Never checked against real MUME** (what the user was about to try with the rebuilt binary, a
restart is needed because an older build was running): opening and closing a door without
leaving the room; finding a secret door without leaving the room; that `Room.UpdateExits` has the
shape the MUME help page (<https://mume.org/help/gmcp_room>) describes; list chunks arriving; an
unfound secret not being in `Room.Info` and being listed with `"hidden"` after it is found; in
Explore a secret drawing as a plain wall until found. Start the next session by asking what the
user saw.

**Session of 2026-12-02: the flash and the lag (read this first).** The user saw the map flash
and lag after a find or a newly known room. Findings, from `[explore-diag]` logs (temporary,
removed again; re-add by logging in `slot_setExplorerExits`, `slot_setExplorerVisible`,
`forceUpdateMeshes`, `finishPendingMapBatches` and each `inputsChanged()` caller):
- **The flash is the mesh being remade.** The user's words: "just the standard map flashing of the
  mesh being remade". Every secret find and every newly known room that adds a visible room starts
  a full background remesh (about 1 to 2 s on the shipped map in a Debug build; a 5 s gap seen once
  was a second remesh queued behind the first). Nothing short of not remeshing removes it.
- **Walking does not remesh.** Most steps log `visible N -> N unchanged`.
- **A step did recompute the whole world** (about 0.85 s, off the GUI thread) because
  `Room.Known.Add` flips undiscovered base rooms to discovered (`setKnown`; `Add` for an already
  known room does not bump the revision). The texels change, the visible set does not.
- **Fixed on this branch (uncommitted at the time of writing):** (1) the fog and found textures
  are patched in place (`diffTexelSpans`, tested): only differing rows are sent, and a texture is
  recreated only when the mask layout changes; the cell the player left stays discovered through a
  `m_visited` set. (2) `ExplorerVisibilityService::resetBaseKeepingPublic()`: a character change or
  disconnect keeps the on-screen base only if it was computed with no known rooms, no finds and no
  placed rooms (`Computed::publicInputs`), so startup no longer blanks the map. A base with
  discoveries is still dropped at once (it could belong to another character). Both tested, each
  guard broken once to prove its test.
- **Still blank at login:** the character changes twice during login. The second change finds a
  base with discoveries and drops the meshes (`exits 0 -> N DROP meshes`, about 1 s). Not
  investigated why it fires twice.
- **Measured:** the shipped map's mask is 623 x 268 x 5 (834,820 cells; 99% of rooms on z=0). At
  8 bytes per cell a world-state texture is about 6.7 MB. The GPU here allows 16384 / 8192 layers;
  WebGL2 only guarantees 2048 per side and 256 layers, so a much bigger world would need tiling
  behind a page table.
- Weather is **not** a precedent for per-area patching: `GLWeather` pushes a few scalars through
  the `UboManager` (a dirty flag per uniform block) and uses a static noise texture. The dirty-flag
  idea is the only thing to reuse.

**Decided direction (user, 2026-12-02): shader-driven visibility, "uber data".** One world-state
texture (an integer 2D array texture, one layer per z, one texel per cell, `texelFetch` with
`highp usampler2DArray`; ES 3.0 and WebGL2 only: no SSBO, texture buffer or geometry shader) that
holds fog, found-secret bits and door state, patched in sections with dirty rectangles from a CPU
mirror. The mesh then depends only on the map, never on discovery. This replaces the open question
that was section 11 item 4 and makes the remesh branches in `slot_setExplorerVisible` and
`slot_setExplorerExits` go away. The user stopped here to continue later; **nothing of this part
is built**. Order (from the advisor, not yet started):
1. **Invariant and its test.** In Explore, meshing the shipped map with empty discovery and with
   full discovery must give identical output. Stop feeding `m_explorerExits` and
   `m_explorerVisible` into `generateBatches` (keep them for the CPU consumers: Find Rooms, paths,
   panel, infomarks).
2. **Merge fog, found and door state into one world-state texture** (texel width: 4 or 8 bytes;
   timestamps for the reveal fade and the door animation do not fit in 4). The worker should send
   deltas, not whole masks. This also lets an incremental flood from a found exit patch the rooms
   behind it at once instead of waiting for the ~0.85 s recompute (tell the user "instant" is only
   true with this step).
3. **Tag everything that is still baked from the visible or exit set.** Today connections draw
   through `ConnectionDrawerBuffers` as `ColorVert` (position and colour only) on the `plain`
   shaders, so they cannot read a texture: they need a new vertex format carrying both end cells
   plus a secret/direction tag, and a shader that samples the world-state texture (a per-fragment
   fog test would leak across empty cells, which is why plan section 5 says both end cells per
   vertex). Same for streams on secret exits (untagged today), door names and room names (the
   `FontVert3d` path and `font` shader; fold in the fog-level dimming from remaining item 2, it
   needs the same sampling). Infomarks stay on the CPU path.
4. **Delete the remesh branches** and their `m_explorerRemeshRequested` flag.
5. Keep the constraints: each sampler its own unit, `highp` on integer samplers in ES, an unbound
   or oversized texture hides everything (fail closed), a leak test per changed shader.
Files to read first: `src/display/Connections.{h,cpp}`, `MapCanvasRoomDrawer.cpp`
(`generateAllLayerMeshes`, `generateMapDataFinisher`), `src/resources/shaders/legacy/{plain,font,room}`,
`src/display/{ExplorerFogTexture,ExplorerFoundTexture,DoorStateTexture}.*`.

**Remaining work, in order:**
1. **Residuals of Phase 4, all unverified:** Explore mode (including a found secret's door form),
   the broken-door shake, the 60 minute expiry, and the fade itself (one capture 0.25 s after the
   send differed from both end states, which fits the fade but does not prove it; a burst of
   frames would). The "Animate doors" checkbox has never been seen rendered.
2. **Dim infomarks, labels and room/door names by fog level** (section 3.4). Dim only; hiding
   stays on the CPU path. Sample the fog mask in the infomark and font shaders instead of dimming
   at mesh time (discovering a base-map room does not change the visible set, so the meshes
   would go stale). A vertex over an empty cell or outside the mask must stay at full
   brightness, the opposite of the room shader's rule.
3. **Phase 5:** reveal animation; two settings per section 3.4, a global "Reduce motion" that
   disables every animation (including door fades) and "Animate discoveries" in the Fog group
   ("Animate doors" already exists and applies in every mode); docs.
4. **Decided (2026-12-02): secret exits as a door state, and connection lines, streams and names
   reading it, as part of the shader-driven plan above.** Not started.
5. Small: label text overhang into a hidden cell; Explore shares Map mode's toolbar icon;
   `exploreModePersistenceTest` should snapshot the whole config; the parchment look of section
   3.4 (the levels are brightness-only); ES 3.0 / WebGL for the shader changes (no glslang here);
   Medium and Subtle fog looked identical in the slice captured (Off versus Severe differ
   clearly, so fog works); the preferences page is not linked into any test target; the
   one-line call that re-requests known rooms after a client `Core.Supports.Set` in `proxy.cpp`
   has no test (the tracker side does, and skips it until a character is known).
6. **Needs the user (desktop):** creation tools greyed with "Switch to Map mode to edit";
   switching to Map mode asks "This will show the full map."; hovering a fogged cell shows no
   tooltip; no modified star after a path-machine ID backfill.

**Offline rig for door changes** (the files lived in a scratchpad that a reboot can wipe; they
were small). The proxy never gets from TLS to plain text when Qt has SSL (`m_state` in
`MumeFallbackSocket` only advances when SSL is unsupported; upstream behaviour, the branch does
not touch `mumesocket.cpp`), so a fake server on the remote port must speak TLS with a
self-signed certificate (the client only queries the peer; `openssl req -x509 -newkey rsa:2048
-nodes -keyout k.pem -out c.pem -days 2 -subj /CN=127.0.0.1`). Profile: `Server name=127.0.0.1`,
remote and local ports other than 4242 (the user's own MMapper listens there),
`TLS encryption=true`, `File name` the test map, `Map%20Mode=0` (Play), and `Game%20Client=2`
(external) in `[%General]`, otherwise the first-run "Play MUME" client panel squeezes the canvas
(it made the Subtle versus Medium comparison inconclusive). The fake server sends `IAC WILL GMCP`, then `IAC SB GMCP Room.Info
{"id":..,"exits":{"e":{"name":"door","flags":["closed"]}}} IAC SE` (flags `["broken"]`, or `[]`
for open), or `Room.UpdateExits {"e":{"name":"door","flags":[]}}`; a stand-in player client must
connect to the local port. The map is a hand-made `.mm2xml`: rooms with `server_id`, `<coord>`,
full direction names (`dir="east"`, not `e`), `<exitflag>DOOR</exitflag>` plus a `doorname` on
both sides of each door, no `<align>`/`<light>` and the other undefined enum elements (empty ones
are rejected), non-empty `<contents>` and `<note>`. The shipped map's room 3326800 was never
located; do not rely on it. Explore needs the base map's seed rooms, so a hand-made map only
works in Play. To check doors in Explore, find a real door of the shipped map (a throwaway test
that loads `build/map/arda` and prints a door exit with its server id near the saved position),
then send `Room.Info` for that id.

**The user's desktop is `:0` and is live** (no Xvfb). Their own MMapper, with a game session, is
open there with a "MMapper Beta" title. Never capture the root and never view a window you did not
launch. Find the test window only by the test map's file name (`grep -F '"test.mm2xml'`), abort
if the id is empty (an empty `-window` once captured the whole screen), and check the image has the
test window's size. `xdotool` input moves their real pointer: ask first (plain scroll zooms,
Ctrl+scroll changes layer). Delete captures when done.

**Process:** build and test on Linux (CI is the real gate), run the whole suite, break each new
guard once to prove its test, format with `clang-format-18 -i --style=file` on changed files,
commit with lowercase subjects and **no attribution lines** (also saved as a memory). Do not
kill processes by name (`pkill -f`, `pgrep -x`): track the PIDs you start, because a pattern can
match your own shell or the user's real MMapper and Python.

**Testing the app yourself:** profile INI via `MMAPPER_PROFILE_PATH` (keys are percent-encoded;
the mode lives in `[%General]` as `Map%20Mode` with 0 Play, 1 Map, 2 Offline, 3 Explore; the map
in `[Auto%20load%20world]` as `File%20name`; the fog level in `[Canvas]` as `explore.fogLevel`).
The shipped map is `build/map/arda`; copy it to a scratch `.mm2`. Run with
`QT_QPA_PLATFORM=xcb` so the window can be captured by id. Old test maps (a 2021 map without
server IDs) only exercise the no-seed-rooms fallback.

**Working notes that cost time before:**
- Revealing a secret no longer blanks the map: the canvas keeps the old meshes and remeshes in
  the background when a change can only show more; a change that could hide a secret drops the
  meshes at once. Rewriting the 2,822 hidden exits takes about 160 ms and the visibility
  recompute about 850 ms, both off the GUI thread.
- Build per `AGENTS.md`: Debug, ccache, `-DWITH_MAP=OFF -DWITH_IMAGES=OFF -DWITH_AUDIO=OFF
  -DWITH_UPDATER=OFF -DWITH_WEBSOCKET=OFF -DWITH_OPENSSL=OFF`. Qt 6.4 and `libimmer-dev` come
  from apt.
- When filtering build output, match `error:` (a filter on " error " hides real failures and
  leaves a stale test binary). A new source needs adding to `src/CMakeLists.txt` and, for tests
  in `TestProxy`, to `tests/CMakeLists.txt` too.
- A 2D array texture upload with `QOpenGLTexture::setData(x, y, z, w, h, depth, ...)` writes
  only layer 0; use the `layer` overloads (`ExplorerFogTexture`, `ExplorerFoundTexture`,
  `DoorStateTexture` do). An integer array sampler needs `highp` in GLSL ES, and every sampler
  must point at its own unit even when unused (`uFogMask` 1, `uFoundMask` 2, `uDoorMask` 3).
- Check tests by deliberately breaking the code and confirming a failure; several first-try
  passes were vacuous.

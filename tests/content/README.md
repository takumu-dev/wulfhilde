# Test content

A content root of hand-written test maps. Each proves one area of the engine's features, with its
cases side by side, and every one of them loads without a problem. The viewer opens any of them:

```sh
wulfhilde-viewer tests/content/sectors.map.json
```

Every map here passes `schema/map.schema.json`, every material `schema/material.schema.json` and
every backdrop `schema/backdrop.schema.json`, which the `lint` preset checks. The viewer's tests load each map and its assets through the assets
module, and render each map's cameras, comparing each image with its reference in
`tests/viewer/references/<map>/<camera>.png`. Each map has a timed benchmark walk, which
`wulfhilde-viewer <map> --benchmark <walk>` plays, apart from the goal-based walks of the viewer's
tests; the walks are a table in `apps/viewer/benchmark_walks.cpp`.

The debug-grid materials in `materials/grid/` are written by `write_debug_content.py`, which
needs Python 3 and nothing beyond its standard library, and their files are committed. There is
one for each role a surface plays: `floor`, `ceiling`, `wall`, `upper_strip`, `lower_strip`, and
`portal_side` for the solid part of a transformed portal's side. Each is a 512 px colour texture
covering 1 m, in a colour of its own, ruled every metre and every 0.25 m, with arrows along +u and
+v from the corner where they start, and the role's name. To change them, change the script, run
it, and commit what it writes. It writes the debug compass backdrops in `backdrops/` too, one in
blue and one in amber, each an equirectangular image of 1024 by 512 px at 2,000 nits: a sky of its
tint above a darker ground, with a dark line along the horizon, rings every 30° of elevation, a
meridian every 45° of turn, `+X`, `+Y`, `-X` and `-Y` at 15° and 45° above and below the horizon,
a light cap straight up and a dark cap straight down.

```sh
python3 tests/content/write_debug_content.py
```

The other materials are written by hand: `materials/lamp`, which glows, and the few CC0 materials
from ambientCG, each a `materials/<name>.material.json` beside its textures in `materials/<name>/`,
whose sources `CREDITS.md` records.

This file is also the manual checklist, run on every release branch before the release is
finished: open each map in the viewer, and look at what it says needs eyes.

## The maps

### `sectors`

A concave sector, the hall: an L of two arms 4 m wide, one 12 m long along X and the other 10 m
long along Y, under a ceiling 4 m up, in white ambient light of 250 lux. The player starts in the
arm along X, facing down it. Its surfaces are dressed in the debug-grid materials of their roles.

At the end of the arm along Y, a doorway 2 m wide opens north into the gallery, a square 4 m on a
side at the hall's heights. The gallery's whole east wall opens into the bay, another square,
whose ceiling is a metre higher, so that the bay's side of that opening has an upper strip.

The arm along X has each long side split into walls whose materials lie differently, each lined up
with its neighbour's grid, strips included. Along the south side, from x = 0: a plain wall to
x = 4.6, split about the opening into the low passage between x = 1 and 3; a wall offset by 4.6 m
along u, which carries the first wall's grid on; and from x = 8.3, a wall offset by 8.3 m, turned
90° and at half the size, whose 0.5 m lines meet the others' 0.25 m and 1 m lines. Along the north
side, from x = 12: a wall at twice the size, split about the foot of the stair between x = 9.5 and
7.5, then one turned 180° and offset by 4.5 m, whose lines still fall on whole metres, split about
the doorway into the nook between x = 6.5 and 5. Each piece is offset by its distance along the
side, so its grid and its strip's carry on from the piece before.

The steps and openings straddle the player's limits, a 0.4 m step and a body 1.8 m tall, with clear
margins. North from the arm along X, a stair of three steps, each 0.3 m high and 0.5 m deep with a
lower strip for its riser, climbs onto the ledge, 0.9 m up; and a doorway 1.5 m wide and 0.5 m deep,
under a ceiling 2 m up that leaves an upper strip on either side, leads into the nook. Through the
hall's west wall between y = 1 and 3, behind the start, is the high step, a sector 0.6 m up; and
through the south wall, to the start's right, the low passage, under a ceiling 1.6 m up.

Up the arm along Y stand two inner loops of the hall, either side of the way from the start to the
gallery's doorway. On the right, a pillar 0.6 m square from (3, 6) to (3.6, 6.6) is a solid inner
loop. On the left, the dais, a sector 1 m by 2 m from (0.4, 7) to (1.4, 9), 0.3 m up, lies inside
an inner loop whose four walls are the sides of portals into it, each with a lower strip for its
rim. The grids of the walls round each run on from wall to wall, as the hall's do.

- **Cases**: a concave sector, which no convex piece needs to be cut from; walls that run to the
  right from their starts as they are seen from inside, with height as v; floors and ceilings along
  X and Y, so the ceiling's grid reads mirrored from below; a surface's offset, scale and
  rotation; sectors beyond wall portals, seen and walked into through their openings; steps the
  player walks up and down, a step too high and a passage too low; a sector with holes in it, one
  round a pillar and one round a dais reached through an inner loop of portals.
- **Cameras**: `mapping`, from the far end of the arm along X back toward the corner where the arm
  along Y opens, showing both split sides of the arm and their strips, the floor and the ceiling;
  `stairs`, from the arm along X up the stair onto the ledge, with the doorway beside it; `holes`,
  from the foot of the arm along Y up it, to the dais on the left and the pillar on the right.
- **Benchmark walk**: `tour`, 19.5 s: down the arm along X to where `mapping` stands, back down
  it, up the arm along Y and through the doorway into the gallery, across into the bay and back,
  then back through the doorway to the start, facing as the start faces.
- **Needs eyes**: the grids stay sharp along the floor and the walls far down the arm, and blur
  there with `--anisotropy 1`; every label reads the right way round, except on the ceiling, which
  is mirrored, and on the walls turned 90° and 180°. From the hall, the gallery and the bay show
  through the doorway with nothing missing at its edges, and the player walks through both openings
  without a hitch; from the bay, the upper strip shows above the opening into the gallery. The
  player walks up the stair onto the ledge and back down without stopping, the eye easing over
  each step rather than jumping, and walks through the doorway into the nook; the high step and the
  low passage stop the player. The floor and the ceiling show no seam round the pillar or the dais,
  whose floor and ceiling meet the hall's grids; the player slides round the pillar without
  snagging, and steps up onto the dais from any side and back down.

### `overlap`

Sectors that share space, and sectors that cross seen from above but share none. The yard, 16 m by
12 m under the blue compass sky 4 m up, in white ambient light of 10,000 lux, has a hut in a notch
of its north side, 4 m on a side. The hut's door, 1.2 m wide, opens into the hall, 10 m by 12 m and
3.5 m high, lit at a tenth of the yard's light: a hall bigger than the hut, which shares the yard's
space on either side of the hut and runs on north of the yard. A point light of 600,000 lumens,
warm at 3,000 K, hangs in the hall 2 m north of the door, and its range of 16 m takes in most of the
yard. The player starts in the yard, facing the door.

South of the yard, a chasm 4 m across falls 3 m to a floor. The bridge, 2 m wide, crosses it at the
yard's height to the bank beyond. Under the bridge's southern half, the passage runs east to west
from one side of the chasm to the other, its ceiling the bridge's floor, so the two cross seen
from above without sharing space. The bridge's northern half is open to the chasm on both sides,
and its southern half walled where the passage runs beneath, since one wall can open onto only one
sector. The chasm's walls below the yard, the bridge and the bank are their lower strips, and above
the passage's mouths, their upper strips.

- **Cases**: a sector that shares another's space, seen through an opening into it from either
  side, confined to the opening and to what lies beyond it, with neither showing through the
  other; a light that shines through the opening onto what lies beyond it, and nowhere else in the
  space the two sectors share; a body in one, held by its own walls alone; and a bridge over a passage, drawn by depth
  alone in one view.
- **Cameras**: `bridge`, from the chasm's floor, east at the passage's mouth under the bridge's
  walled half and the pier under its open half; `hut_outside`, from the yard at the hut's door; `hut_inside`, from the
  hall's north-west, back at the door.
- **Benchmark walk**: `tour`, 21.4 s: into the hall, looking all round it, and back out across the
  yard and the bridge to the bank; back into the yard, then down into the chasm beside the bridge,
  and east under the bridge through the passage to the chasm beyond.
- **Needs eyes**: from the yard, the hall shows only through the door, and from the hall, the yard
  only through the door, with no seam or flicker at the door's edges, and none as the player walks
  through it or stands in it; the hall's light spills out of the door across the yard's floor in a
  patch with the door's shape, and lights nothing of the yard beside the hut; in the hall, the yard's walls about the hut stop nothing; from the
  bridge's open half, the chasm's floor shows below on either side; and from the chasm, the passage
  shows through its mouth below the bridge's walled half, with the chasm beyond at its far end.

### `outdoors`

The yard, a square 8 m on a side under a blue compass sky 6 m up, opens east across its whole wall
into the field, another square under the amber compass sky, shown at 500 nits rather than the
backdrop's 2,000. Both lie in white ambient light of 10,000 lux. The player starts in the yard,
facing south over its edge, where an abyss 6 m across falls to a sky floor 8 m down that shows the
blue backdrop's lower half. A bridge 2 m wide crosses the abyss at the yard's height to the ledge
beyond, and the abyss's walls beside the bridge, the yard and the ledge are their lower strips.

- **Cases**: two neighbouring skies of different backdrops, one at nits of its own; skies fixed to
  their sectors' coordinates, which share the same axes through ordinary portals, so the meridians
  and rings carry on across the opening; and a sky floor that a body falls onto and stands on.
- **Cameras**: `skies`, from the yard's west side, east and up across the opening into the field;
  `abyss`, from the yard's edge, down into the abyss beside the bridge.
- **Benchmark walk**: `tour`, 11.25 s: south across the bridge to the ledge, back into the yard,
  then east into the field, turning to look back.
- **Needs eyes**: `+X` stands at the meridian straight east of the yard, `+Y` to its left and the
  light cap straight up; the meridians and rings run on unbroken from the yard's sky into the
  field's, which is dimmer; no line shows down the backdrop's seam behind `-X`; looking down from
  the bridge, the abyss shows the ground's labels and the dark cap; and a player who steps off the
  bridge falls and stands on the abyss's floor.

### `lights`

The hall, 8 m by 6 m under a ceiling 3.5 m up, lies in the map's white ambient light of 300 lux.
Its floor is glossy limestone tiles, with relief in their normal texture, its south wall is
corrugated steel and its other walls are plaster, the CC0 materials credited in `CREDITS.md`. Two
lamps, each a wall 1 m wide of the same lamp material, glow on its north wall: the right one at the
material's own 400 nits of 3,000 K, and the left one at the 80 nits its surface sets. A doorway
1.5 m wide in the east wall opens into the annex, 4 m square under a ceiling 3 m up, which is lit by
ambient light of its own, 75 lux of a warm white, and whose far wall is corrugated steel too. The
player starts in the hall, facing east toward the doorway.

A doorway 2 m wide in the hall's west wall opens into a dim west wing, under 1 lux of white ambient
light: the lobby, 4 m square, then south through a doorway 2 m wide down a corridor 2 m wide and 4 m
long, and west through a doorway 1.5 m wide at its far end into the gallery, 5 m by 4 m, whose north
wall is corrugated steel. The lobby and the gallery lie round the corner from each other. A point
light of 1,500 lumens hangs in the lobby, warm at 2,700 K, and one of 1,200 lumens in the gallery,
a cool blue its colour sets, each reaching 10 m or more, so that each floods through the corridor
and round the corner into the other's room. A spot light of 4,000 lumens high in the gallery's
east end points west and 20° down at its plaster west wall, at its full level within 10° of its axis
and fading to nothing at 18°. These lights cast shadows.

A doorway 1.5 m wide in the annex's south wall opens into the store, 4 m by 8 m, under 1 lux of white
ambient light too. A wall 0.2 m thick stands out 2.5 m from its west side, halfway down it. Behind
the wall, as seen from the doorway, hangs a white point light of 1,500 lumens whose `shadows` is
`false`, and whose range of 5.5 m ends short of the annex. It leaks past the wall onto the floor
before it, as such a light does.

Two doorways in the hall's south wall lead to transformed portals, all under 1 lux of white ambient
light and ceilings 3 m up. The right one as seen from the hall, 2 m wide, opens into the first of
the chain's four sectors, `chain-1` to `chain-4`, each 3 m wide and 2 m or 3 m long, which lie 22 m
apart and are joined into one straight passage by three transformed portals 2.4 m wide that only move
what passes through. A spot light of 12,000 lumens over the passage's near end points down it: its
light comes through two of the portals, and stops at the third. The left one, 1.5 m wide, opens into
the den, 4 m by 8 m, where a warm point light of 3,000 lumens hangs to one side of a transformed
portal 1.5 m wide in its south wall. The portal moves what passes through it and turns it by 90°,
into the vault, 4 m by 5 m, where a pillar 0.5 m square stands in the light's way.

- **Cases**: a material's emission at its own nits, and at a surface's; the map's ambient light and
  a sector's own, stepping down at the portal between them; glTF's metallic-roughness materials
  with every property, and specular anti-aliasing on a glossy floor with relief; point lights
  flooding round a corner through ordinary portals, one set by its temperature and one by its
  colour; a spot light with inner and outer cones; shadows cast through ordinary portals, by walls
  and by the sides of openings; a light that casts none; a light that shines on through a transformed
  portal that turns it, clipped at the portal and shadowed by the opening's sides and a pillar beyond;
  walls on a light's own side of a transformed portal, which keep its light from coming through;
  and a light down a chain of transformed portals, which stops at the nested light view limit.
- **Cameras**: `emission`, across the hall at the two lamps; `ambient`, from the hall through the
  doorway into the annex; `flood`, from the corridor into the lobby and the gallery round the
  corner; `spot`, across the gallery at the spot light's patch on its west wall; `leak`, from the
  store's north-east corner at the wall that its light leaks past; `virtual`, from the vault's far
  corner back at the portal, through which the den's light falls; `chain`, from the near end of the
  chain down it.
- **Benchmark walk**: `tour`, 6.75 s: east through the doorway into the annex, back into the hall,
  and round to stand facing the lamps.
- **Needs eyes**: the steel reads as metal and the tiles and plaster as stone, and the tiles' joints
  stand in relief; the floor's highlights don't sparkle or crawl as the player walks; the lamps
  glow without lighting the floor or the walls beside them, the right one five times as bright as
  the left; the annex is darker and warmer than the hall, with the step in brightness exactly at
  the opening, and exposure eases between them as the player walks through; in the west wing, the
  lobby is lit warm and the gallery cool, each light reaching into the corridor as far as the sides
  of its doorway let it, the light falling off smoothly with no edge where it ends; the spot light's
  patch is even within its inner cone and fades without a hard edge; no lit surface shows shadow
  acne, which is stripes or specks of shadow that nothing casts, least of all where a light grazes a
  wall or the ceiling beside it; no shadow shows peter-panning, which is a gap of light between it
  and the foot of the wall that casts it, nor does light leak along the corners of a sector; shadows
  don't crawl or flicker as the player walks, nor pop in as a light comes into sight; and in the
  store, the floor before the wall is lit by the light behind it, with no shadow; through the vault's
  portal, the light lies on the floor without a seam or a line at the opening, as it would through a
  doorway, with the vault dark to either side of it; and down the chain, the floor is lit as far as
  the third portal and dark past it, with none of the lobby's warm light, which the hall's walls
  stop.

### `slopes`

The hall, 12 m along X and 8 m along Y under a ceiling 4 m up, in white ambient light of 250 lux,
has a slope or a sloped sector through each of its sides. The player starts in its middle, facing
+X. Its surfaces are dressed in the debug-grid materials of their roles.

Through the hall's diagonal north-east corner, the ramp rises north-east at a gradient of 0.424
(23°), hinged on that diagonal wall, from the hall's floor to the landing's, 1.2 m up and 2.83 m
on. Its side walls stand on the slope. North, the attic's flat floor lies under a ceiling hinged
on its doorway at the hall's height, which falls to 2.5 m at its far wall. West, the opposed
sector's floor rises west from its doorway at a gradient of 0.2, while its ceiling, hinged on its
south wall, falls north at 0.25, so its doorway's top slopes too and leaves a triangle of upper
strip on the hall's side. South, side by side, the gentle slope rises at 30° and the steep slope
at 60°, either side of the player's steepest walkable slope, 45°, with clear margins.

- **Cases**: floors and ceilings sloped from a hinge on any wall of their sector, diagonal ones
  included, and at negative gradients; a floor's grid lying on its slope, along its hinge; walls
  standing on sloped floors and under sloped ceilings, and strips whose edges slope; slopes the
  player walks up and down, and one too steep, which stops the player at its foot.
- **Cameras**: `ramp`, from the hall north-east up the ramp onto the landing; `ceiling`, from the
  hall north and up into the attic; `opposed`, from the hall west into the opposed sector.
- **Benchmark walk**: `tour`, 10.5 s: east across the hall in line with the middle of the ramp, up
  the ramp onto the landing and back down, then west into the opposed sector, turning to look
  back.
- **Needs eyes**: the ramp's grid runs along its diagonal hinge, and its lines stay square across
  the slope; the ramp's side walls meet its slope with no gap; the attic's ceiling meets the
  hall's at its doorway, and the opposed sector's strip runs to a point at its doorway's south end.
  The player walks up the ramp and the gentle slope without a hitch, the eye rising smoothly rather
  than stepping, walks back down them without leaving the slope, and is stopped at the foot of the
  steep slope without hopping up it.

### `portals`

Transformed portals, which carry one side onto the other. The start room, 6 m square under a ceiling
3 m up, lies in the map's white ambient light of 250 lux, with a doorway 2 m wide in each side. The
player starts in its middle, facing north. Its walls, floors and ceilings are dressed in the
debug-grid materials of their roles, and a transformed portal's sides in `portal_side`.

North, a leg 2 m wide runs 8 m to a corner, where the top leg turns east for 8 m to a second corner,
where the east leg turns south for 12 m. Its end is a portal turned 90 degrees right, standing in
for the fourth corner, which leads west into the start room through its east doorway: a loop of
three corners. West, a portal translated 2,987 m along X, 3,000 m along Y and 100 m up leads into
the annex, lit warmer, and through a doorway on the annex's diagonal into the hub, an octagon 8 m
across lit cooler, whose four long sides are portals that lead back into it, north to south and east
to west, so that it is seen through them beside itself in every direction. South, the mirror
corridor, 10 m long, opens off the start room, and its two ends are a portal that leads each into
the other, so that it is seen in itself without end.

- **Cases**: a loop closed by a portal turned about the vertical, which turns the player with it; a
  portal translated between distant sectors at different heights; two facing portals that nest views
  past the nested view limit of 4, where the opening left is filled flat; and a hub that needs more
  than the 16 views a frame draws, where the openings left are filled flat too.
- **Cameras**: `turn`, from the start room east through the turned portal up the east leg; `loop`,
  from the east leg south at its end and the start room beyond, turned; `recursion`, east along the
  mirror corridor into itself; `budget`, from the middle of the hub toward its north-east corner.
- **Benchmark walk**: `tour`, 13 s: round the loop through the turned portal back into the start
  room, then west through the translated portal into the annex, turning to look back.
- **Needs eyes**: the east leg and the start room show through the turned portal as if they met at a
  corner, with no seam at its edges, and the player walking through it turns with it without a jump
  in the view; the annex shows through the translated portal 100 m up as if next door; the mirror
  corridor's openings shrink into the distance and end in a flat grey; the hub repeats in every
  direction, and where its views run out the openings are flat, of the hub's cool tint.

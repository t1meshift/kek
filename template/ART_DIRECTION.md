# Art direction

The game's look, for whoever makes its models and textures — you, or an agent
following the `kek-models` skill. The engine's hard limits are in that skill;
this file is the taste on top of them, and wins wherever it is stricter.

**Status: not decided yet.** Until the sections below are filled in, an agent
asks instead of guessing. Replace each _Decide_ with the answer and delete
this paragraph.

## The look in one paragraph

_Decide:_ what the game should feel like, and two or three references, games
or anything else. Say what to take from each: the palette, the shapes, the
level of detail.

## Palette

Every colour is an index into the 256-entry palette (kek's default is VGA's;
`kek_set_palette` replaces it). The default's layout:

| Indices | What |
| --- | --- |
| 0–15 | The 16 classic colours (0 black, 7 light grey, 8 dark grey, 15 white) |
| 16–31 | Greys, black to white |
| 32–55 | 24 hues round the wheel, bright and saturated, from blue (32) through red (40) and yellow (44) to green (48) |
| 56–79, 80–103 | The same hues, bright and less saturated, then pale |
| 104–175 | The three rings again, darker |
| 176–247 | The three rings again, darkest |
| 248–255 | Black |

Shading darkens a face along the palette (`KEK_PALETTE_SHADING_LEVELS`
steps) by picking the nearest darker entry, so a colour that is already dark
has less room to shade, and a colour with no darker relatives in the palette
shades into something else: in VGA's default, skin in shadow turns grey-blue.
A game with characters wants its own palette, built as ramps — a few shades of
each material from lit to dark — the way Tomb Raider's per-level palettes
were.

_Decide:_ the indices this game uses, by role. For example: walls, floors,
skin, the player's colour, enemies' colour, pickups, danger. A short list of
indices per role keeps assets consistent; anything off the list needs a reason.
Or decide on a palette of the game's own.

## Budgets

The skill's defaults, in triangles: pickup 6–40, prop 8–80, character or
enemy 80–250, view weapon 30–120.

_Decide:_ budgets for this game's kinds of asset, at or under those, and how
many of each can be on screen at once.

## Shapes and proportions

_Decide:_ how blocky or rounded, how exaggerated, the scale of characters
against the 1.6 m player, what has to read at 10 metres on a 320×200 screen.

## Textures

_Decide:_ textured or face colours only, or which kinds of asset get a
texture; sizes (16, 32, 64); pixel-art rules: outlines or not, dithering or
flat fills, how much of the palette a texture may use.

## Lighting and atmosphere

The scene sets one directional light, ambient and fog (`kek_3d_set_light`,
`kek_3d_set_fog`); models do not carry light.

_Decide:_ the light direction and ambient per area, fog distance and colour,
and how dark is too dark to read.

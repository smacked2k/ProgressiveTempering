# Progressive Tempering

An SKSE plugin for Skyrim SE/AE. Tempering advances **one level per bench action** instead of
jumping straight to the maximum your perks allow, and every attempt carries a chance of ruining the
item.

Built and tested on **1.6.1170**.

## What it does

- **One level per attempt** — two above the sixth tier, so perk mods that add tiers past Legendary
  don't turn the climb into a grind.
- **Every attempt can fail.** Chance is set per target level, then reduced by Smithing skill and by
  the Steady Hand perk. The confirmation prompt shows the real odds before you commit.
- **Protected items downgrade instead of being destroyed** — Daedric artifacts and quest items by
  default, anything else via a keyword distributed with KID.
- **Worn items are repaired, not gambled.** With a durability mod installed, a damaged item's bench
  visit repairs it - same material cost as a temper, but no roll and nothing to lose. Items already
  at the perk ceiling can be repaired too, which the bench normally refuses.
- **The crafting menu is corrected** — vanilla previews the perk ceiling, which is wrong for every
  item under this mod.

## Building

Requires CMake 3.21+, Visual Studio 2022, and vcpkg.

```
cmake --preset default
cmake --build build --preset release
```

CommonLibSSE-NG comes from an overlay port in `cmake/ports/`. Drop a `local.cmake` beside
`CMakeLists.txt` to copy the built DLL into a mod folder on each build; it's gitignored and included
`OPTIONAL`, so its absence is fine.

If vcpkg was extracted from a ZIP rather than cloned, it has no `.git` and **`builtin-baseline` must
be omitted from `vcpkg.json`** or configure fails on every dependency.

## Layout

| Path | |
|---|---|
| `src/` | plugin source |
| `include/` | vendored `SKSEMenuFramework.h` (see Credits) |
| `dist/` | the shipped files — ini, ESP, KID lists, Perk Adjuster config |
| `patches/forgemaster-heartstone/` | optional Forgemaster script patch, source and compiled |
| `cmake/ports/` | vcpkg overlay port for CommonLibSSE-NG |

## Notes for anyone reading the source

Several things here are non-obvious and cost real time to establish:

- **The engine tells us the ceiling.** The game writes the full perk-derived maximum health before
  our code runs, so the mod only clamps that result. It never reimplements the perk maths, which is
  why it's automatically correct alongside Forgemaster, Adamant, Ancient Knowledge and Portable
  Tempering's negative perks.
- **Temper level lives in `ExtraHealth.health`,** where level N is the band
  `(1.0 + (N-1)/10, 1.0 + N/10]`. The mod always writes the *top* of a band, leaving a full level of
  durability headroom. All arithmetic is in integer ten-thousandths.
- **`RE::ItemCrafted` fires for tempering on 1.6.1170.** The tempering-specific call site used by
  PapyrusExtenderSSE (`RELOCATION_ID(50476, 51369)`) does not — tempering routes through the
  *smithing* site. No trampolines are used anywhere in this plugin.
- **CommonLibSSE-NG mistypes `SmithingItemEntry`.** `row+0x00` is an `InventoryEntryData*`, not the
  `TESForm*` the header declares — it has no vtable, so vtable-based validation silently rejects it.
  `+0x1C` is the projected health, not an actor value. `+0x18` is current health but floors at
  `1.0000`, so durability wear below 1.0 is invisible there. And `TESForm::formID` is at `0x14`.
- **The bench greys a row from a NATIVE field, not the Flash one.** `SmithingItemEntry+0x20` is the
  engine's "already as good as your perks allow" marker; its verdict is
  `enabled == (materials present && marker == 0)`. The Flash `enabled` member is *regenerated* from
  native on every list rebuild, so writing it succeeds, reads back correctly, and changes nothing.
  Clearing the native marker lets the engine enable, render and craft the row by its own rules -
  which is why no part of the craft has to be reimplemented.
- **Row addresses are recycled** when the list rebuilds after a craft, so anything cached per row
  must carry the row's `InventoryEntryData` as identity or it will be applied to a different item.
- **SkyUI columns are user-definable** in `interface/skyui/config.txt`; no SkyUI patch is needed to
  add one.

## Credits

- **SKSE Menu Framework** — the vendored `include/SKSEMenuFramework.h`, used for the in-game settings
  menu. It resolves its exports at runtime, so the framework is a soft dependency.
- **CommonLibSSE-NG** (CharmedBaryon).
- The optional Forgemaster patch modifies a script belonging to **Forgemaster** by its author, and is
  included only as a compatibility patch.

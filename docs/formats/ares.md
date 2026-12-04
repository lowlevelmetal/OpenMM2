# MM1 archives (`.AR`, "AngelRes")

Reader: `src/vfs/AresArchive.{h,cpp}`. Tool: `mm2tool ls <mm1 core.ar>`, `mm2tool cat`, `mm2tool extract`.

Midtown Madness 1 packs its data (`CORE.AR`, `AUDIO.AR`, `UI.AR`) in this
format. MM2 replaced it with DAVE (`dave.md`) and never reads it. OpenMM2
reads it for its MM1 cities (Chicago, see `mm1city.md`), straight from the
player's MM1 disc or installation on every start: nothing is converted or
copied. `mm2tool` picks the reader by the magic, since both formats use `.ar`.

`vfs::mountMm1Source` (`src/vfs/Mm1Source.{h,cpp}`) mounts the archives
under the `mm1/` prefix (`mm1/city/chicago.cells`) at priority -100, below
MM2's archives and any add-on, so no MM1 file can replace an MM2 one. It
takes an MM1 disc image, a folder holding `CORE.AR` (a disc copy or an
installation), or `CORE.AR` itself; in each case `UI.AR` (menu pictures,
city info) and `AUDIO.AR` (sounds) beside `CORE.AR` are mounted too when
present. `SoundBank` indexes the sounds under `mm1/aud/` with an `mm1:`
name prefix (`mm1:tireskid1`), so they never replace MM2's samples.

Source: Open1560 `code/midtown/stream/vfsystem.{h,cpp}` (GPL-3.0,
`VirtualFileSystem`). Verified: the retail MM1 `CORE.AR` (13,872 files) lists
completely, with every node passing `ValidateNodes`' checks (the retail test
`AresArchive.RetailArchivesListCompletely`, with `OPENMM2_MM1_SOURCE` set).

OpenMM2 also checks that the directories form a tree (every node a root or
the child of exactly one directory, at most 32 levels deep) and rejects an
archive where a node is reached twice: shared or self-containing child
ranges would make the walk revisit them once per path to them. MM1's own
`ValidateNodes` does not check this; its retail archives pass.

Names and paths are held to what MM1's buffers hold: `ExpandName` writes
into 256 bytes and `Lookup` normalises the path it is asked for into 128, so
MM1 uses at most 255 characters of a name and 127 of a path. OpenMM2 refuses
an archive with a name (or extension) longer than 255 characters (no NUL
within 256 bytes) or expanding past 255 characters, a path longer than 127
characters, or more than 16 MiB of paths in all (each is kept as stored and
lowercased). These bound the reader's work and memory on a corrupt archive
(a name table without a NUL would otherwise be read to its end for every
node). The retail `CORE.AR`'s longest path has 45 characters, its 13,872
paths 0.35 MiB.

## Layout (little-endian)

```
char[4]  "ARES"
u32      nodeCount
u32      rootCount            nodes [0, rootCount) are the top directory
u32      namesSize
node[nodeCount]               12 bytes each
char     names[namesSize]     NUL-terminated strings, indexed by offset
```

Node:

```
u32  f0    file: data offset in the archive; directory: index of its first child
u32  f4    bits 0-22: file size / directory child count
           bits 23-31: offset of the extension string (0 = none)
u32  f8    bit 0: directory
           bits 1-13: name number
           bits 14-31: offset of the name string
```

A node's name is its name string with each `\1` replaced by the name number in
decimal, then `.` and the extension string if there is one. One string thus
names a numbered series (`CULL\1_H` → `CULL1000_H`). Names are stored in
uppercase, and each directory's children are sorted by expanded name
(`VirtualFileSystem::Lookup` binary-searches them). Files are stored
uncompressed. Sizes are 23 bits, so no file exceeds 8 MiB.

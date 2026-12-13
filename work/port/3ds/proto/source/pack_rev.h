/* The data revision of the asset pack this source expects. One number, one place: the game compiles it in
 * (packstamp.c) and tools/pack_all.py reads it from this file when it stamps a pack root ("data_rev=<N>").
 *
 * Raise it by one, in the same commit, when
 *   - the format or meaning of a pack file changes so that this source reads an older pack wrongly, or
 *     an older source reads a newer pack wrongly; or
 *   - the game starts to require a pack file (or a manifest/stamp field) that older packs do not have.
 * Do not raise it for a new optional file the game runs without, or for new content in an existing format.
 * Keep the line below as "#define PACK_DATA_REV <digits>": pack_all.py parses it. */
#ifndef PACK_REV_H
#define PACK_REV_H

#define PACK_DATA_REV 1

#endif

#ifndef MSR_ASSET_HASH_H
#define MSR_ASSET_HASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define ASSET_FNV32_INIT UINT32_C(2166136261)
#define ASSET_MESH_MAX_BYTES (64u * 1024u * 1024u)
#define ASSET_ROUTE_MAX_BYTES 65536u

static inline uint32_t assetFnv32(uint32_t hash, const void *data, size_t size)
{
    const unsigned char *p = data;
    while (size--) hash = (hash ^ *p++) * UINT32_C(16777619);
    return hash;
}

static inline bool assetFileMatches(const char *path, size_t limit, uint32_t expected)
{
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    unsigned char bytes[4096];
    size_t count = 0;
    uint32_t hash = ASSET_FNV32_INIT;
    while (count < limit) {
        size_t remaining = limit - count;
        size_t want = remaining < sizeof bytes ? remaining : sizeof bytes;
        size_t got = fread(bytes, 1, want, file);
        hash = assetFnv32(hash, bytes, got);
        count += got;
        if (got < want) break;
    }
    bool valid = count && fgetc(file) == EOF && !ferror(file) && hash == expected;
    if (fclose(file) != 0) valid = false;
    return valid;
}

#endif

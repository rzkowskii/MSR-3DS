/* Port of the retail AI-spline loader (main line). Sources: 0x8c0a6544 (0x8c0a6616..0x8c0a682c),
 * 0x8c0a64ba and the first pass of 0x8c0a59c8 (0x8c0a59c8..0x8c0a5b06), SH-4 disassembly. */
#include "aidriver_path.h"
#include "aidriver_math.h"
#include <stdbool.h>
#include <string.h>

#define SEG(i) (seg + (int32_t)(i) * AI_SEG_SIZE)

float aiAngleWrap(float d) {
    if (d > 2048.0f) return d - 4096.0f;
    if (-2048.0f > d) return d + 4096.0f;
    return d;
}

static void cornerPass(uint8_t *seg, int32_t n) {
    for (int32_t k = 0; k < n; k++) SEG(k)[0x2a] = 0;
    int8_t inCorner = 0; int32_t best = 0, r12 = 0; float bestA = 0.0f;
    for (int32_t i = 0; i < n; i++) {
        int32_t r13 = i; float sum = 0.0f;
        for (int r8 = 0; r8 < 3; r8++) {
            int32_t j = (r13 == n - 1) ? 0 : r13 + 1;
            if (r8 == 2) r12 = r13;
            float d = aiAngleWrap(aiSegF(SEG(j), 0x1c) - aiSegF(SEG(r13), 0x1c));
            sum = sum + d;
            r13 = (r13 == n - 1) ? 0 : r13 + 1;
        }
        float a = (0.0f > sum) ? -sum : sum;
        if (a > 1100.0f) SEG(r12)[0x2a] = 1;
        if (SEG(r12)[0x2a] != 0) {
            if (inCorner != 0) {
                if (a > bestA) { SEG(best)[0x2a] = 0; best = r12; bestA = a; }
            } else { inCorner = 1; best = r12; bestA = a; }
        } else { bestA = 0.0f; inCorner = 0; }
    }
}

void aiPathLoadMain(AiPath *path, uint8_t *arena, uint32_t arenaAddr, uint32_t segOffset, int32_t n) {
    uint8_t *seg = arena + segOffset;
    path->arena = arena; path->arenaAddr = arenaAddr; path->base = seg; path->count = n;
    for (int32_t i = 0; i < n; i++) {
        int32_t j = (i == n - 1) ? 0 : i + 1;
        float dx = aiSegF(SEG(j), 0) - aiSegF(SEG(i), 0);
        float dz = aiSegF(SEG(j), 8) - aiSegF(SEG(i), 8);
        float u = aiMsrRadTo4096(aiMsrAtan2(-dz, dx));
        aiSegSetF(SEG(i), 0x1c, 1024.0f - u);
        aiSegSetF(SEG(i), 0x1c, aiSegF(SEG(i), 0x1c) + 4096.0f);
        aiSegSetF(SEG(i), 0x1c, aiMsrFmod(aiSegF(SEG(i), 0x1c), 4096.0f));
    }
    float dist = 0.0f;
    aiSegSetF(SEG(0), 0x0c, dist);
    aiSegSetF(SEG(0), 0x14, aiSegF(SEG(0), 0x14) * 1.0f);
    aiSegSetF(SEG(0), 0x18, aiSegF(SEG(0), 0x18) * -1.0f);
    int16_t zero = 0; memcpy(SEG(0) + 0x28, &zero, 2);
    for (int32_t i = 1; i < n; i++) {
        int16_t idx = (int16_t)i; memcpy(SEG(i) + 0x28, &idx, 2);
        aiSegSetF(SEG(i), 0x18, aiSegF(SEG(i), 0x18) * -1.0f);
        float dx = aiSegF(SEG(i), 0) - aiSegF(SEG(i - 1), 0);
        float dz = aiSegF(SEG(i), 8) - aiSegF(SEG(i - 1), 8);
        dx = dx * dx; dz = dz * dz;
        dist = dist + aiMsrSqrt(dx + dz);
        aiSegSetF(SEG(i), 0x0c, dist);
        if (i == n - 1) {
            float lx = aiSegF(SEG(0), 0) - aiSegF(SEG(n - 1), 0);
            float lz = aiSegF(SEG(0), 8) - aiSegF(SEG(n - 1), 8);
            float sq = lz * lz; float p = lx * lx; sq = sq + p;
            path->lapLength = dist + aiMsrSqrt(sq);
        }
    }
    /* 0x8c0a64ba */
    for (int32_t i = 0; i < n; i++) aiSegSetU(SEG(i), 0x20, 0);
    for (int32_t i = 1; i < n; i++) aiSegSetU(SEG(i), 0x24, aiPathAddr(path, SEG(i - 1)));
    aiSegSetU(SEG(0), 0x24, aiPathAddr(path, SEG(n - 1)));
    cornerPass(seg, n);
}

/* ---- chunk tree (all offsets relative to the arena) ---- */
typedef struct {
    size_t start, limit, end, child, payload;
    uint32_t kind;
} AiChunk;

static uint32_t chunkWord(const uint8_t *arena, size_t offset) {
    uint32_t word;
    memcpy(&word, arena + offset, sizeof word);
    return word;
}

static bool readChunk(const uint8_t *arena, size_t start, size_t limit, bool outer, AiChunk *out) {
    if (start > limit || limit - start < 8) return false;
    uint32_t flags = chunkWord(arena, start);
    /* The outer route chunk's link goes to the route terminator. Stay within the supplied record. */
    uint32_t step = outer ? 0 : chunkWord(arena, start + 4);
    if (step && (step < 8 || step > limit - start - 8)) return false;
    size_t end = step ? start + step : limit;
    size_t child = 0, payload = start + 8;
    if (flags & 0x80000000u) {
        if (flags & 0x40000000u) {
            if (end - payload < 4) return false;
            uint32_t skip = chunkWord(arena, payload);
            payload += 4;
            if (skip > end - payload) return false;
            child = payload + skip;
        } else {
            child = payload;
            payload = 0;
        }
        if (end - child < 8) return false;
    }
    *out = (AiChunk){start, limit, end, child, payload, (flags >> 8) & 0xffffu};
    return true;
}

/* The containing limit travels with a result so the next search can resume at it. */
static int findKind(const uint8_t *arena, size_t start, size_t limit, uint32_t kind,
                    bool skipFirst, unsigned depth, AiChunk *found) {
    if (depth > 64) return -1;
    for (;;) {
        AiChunk chunk;
        if (!readChunk(arena, start, limit, false, &chunk)) return -1;
        if (chunk.kind == kind && !skipFirst) {
            *found = chunk;
            return 1;
        }
        if (chunk.child) {
            int result = findKind(arena, chunk.child, chunk.end, kind, false, depth + 1, found);
            if (result != 0) return result;
        }
        if (chunk.end == limit) return 0;
        start = chunk.end;
        skipFirst = false;
    }
}

static int32_t scanItems(uint8_t *arena, uint32_t arenaAddr, const AiChunk *section, AiPath *path) {
    AiChunk item;
    int result = findKind(arena, section->start, section->limit, 0x25u, false, 0, &item);
    int32_t branches = 0;
    bool foundMain = false;
    while (result > 0) {
        if (item.payload) {
            size_t end = item.child ? item.child : item.end;
            if (end - item.payload < 12) return -1;
            int16_t index;
            memcpy(&index, arena + item.payload + 6, sizeof index);
            uint32_t count = chunkWord(arena, item.payload + 8);
            size_t segments = item.payload + 12;
            if (count > (end - segments) / AI_SEG_SIZE) return -1;
            if (index != 0) {
                branches++;
            } else {
                if (!count || count > INT16_MAX + 1u) return -1;
                foundMain = true;
                if (path) aiPathLoadMain(path, arena, arenaAddr, (uint32_t)segments, (int32_t)count);
            }
        }
        result = findKind(arena, item.start, item.limit, 0x25u, true, 0, &item);
    }
    return result == 0 && foundMain ? branches : -1;
}

int32_t aiPathLoadContainer(AiPath *path, uint8_t *arena, size_t arenaBytes, uint32_t arenaAddr, uint32_t container) {
    if (!path || !arena || !arenaBytes || arenaBytes > (size_t)PTRDIFF_MAX || arenaBytes - 1 > UINT32_MAX - arenaAddr) return -1;
    AiChunk root, section;
    if (!readChunk(arena, container, arenaBytes, true, &root) || root.kind != 0x22u || !root.child ||
        findKind(arena, root.child, root.end, 0x24u, false, 0, &section) != 1) return -1;
    /* Validate before writing. The segment extents stop before child and sibling headers. */
    if (scanItems(arena, arenaAddr, &section, NULL) < 0) return -1;
    return scanItems(arena, arenaAddr, &section, path);
}

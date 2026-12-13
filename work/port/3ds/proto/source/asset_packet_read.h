#ifndef MSR_ASSET_PACKET_READ_H
#define MSR_ASSET_PACKET_READ_H

#include "asset_packet.h"
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>

/* Transfer an opened stream to the caller on success. */
static inline AssetPacketStatus assetPacketOpen(const char *path, FILE **out)
{
    FILE *file = fopen(path, "rb");
    if (!file) {
        if (errno != ENOENT) return ASSET_PACKET_IO;
        /* SDMC may report ENOENT for a directory. On the host, a dangling
         * link is also an unusable entry. */
        struct stat entry;
#ifdef __3DS__
        int found = stat(path, &entry);
#else
        int found = lstat(path, &entry);
#endif
        return found != 0 && errno == ENOENT ? ASSET_PACKET_MISSING : ASSET_PACKET_IO;
    }
    *out = file;
    return ASSET_PACKET_READY;
}

/* A NULL buffer checks only whether the stream opens and closes. Otherwise,
 * read an entire bounded stream and let the caller validate its format. */
static inline AssetPacketStatus assetPacketRead(const char *path, unsigned char *buffer,
                                               size_t capacity, size_t *size)
{
    FILE *file;
    AssetPacketStatus status = assetPacketOpen(path, &file);
    if (status != ASSET_PACKET_READY) return status;
    if (!buffer) return fclose(file) == 0 ? ASSET_PACKET_READY : ASSET_PACKET_IO;
    size_t count = fread(buffer, 1, capacity, file);
    int extra = count == capacity ? fgetc(file) : EOF;
    int readError = ferror(file);
    if (fclose(file) != 0 || readError) return ASSET_PACKET_IO;
    if (extra != EOF) return ASSET_PACKET_INVALID;
    *size = count;
    return ASSET_PACKET_READY;
}

#endif

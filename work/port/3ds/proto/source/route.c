#if defined(__APPLE__)
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE 1
#endif
#elif !defined(_GNU_SOURCE)
#define _GNU_SOURCE 1
#endif

#include "route.h"
#include "asset_hash.h"
#include <errno.h>
#include <math.h>
#include "portmath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

void routeFree(Route *r) { free(r->points); memset(r, 0, sizeof *r); }

typedef struct {
    FILE *source;
    uint32_t hash;
    size_t bytes;
    bool required;
} RouteStream;

static ssize_t readRouteBytes(void *cookie, char *buffer, size_t capacity)
{
    RouteStream *stream = cookie;
    if (stream->required) {
        size_t remaining = ASSET_ROUTE_MAX_BYTES + 1 - stream->bytes;
        if (capacity > remaining) capacity = remaining;
    }
    size_t read = fread(buffer, 1, capacity, stream->source);
    if (ferror(stream->source)) return -1;
    /* The byte limit applies to event fingerprints. The route parser can
     * keep reading longer files and accept their geometry for standalone use. */
    if (stream->bytes <= ASSET_ROUTE_MAX_BYTES) {
        if (read > ASSET_ROUTE_MAX_BYTES - stream->bytes) stream->bytes = ASSET_ROUTE_MAX_BYTES + 1;
        else {
            stream->hash = assetFnv32(stream->hash, buffer, read);
            stream->bytes += read;
        }
    }
    if (stream->required && stream->bytes > ASSET_ROUTE_MAX_BYTES) {
        errno = EFBIG;
        return -1;
    }
    return (ssize_t)read;
}

#if defined(__APPLE__)
static int readRouteDarwin(void *cookie, char *buffer, int capacity)
{
    return (int)readRouteBytes(cookie, buffer, (size_t)capacity);
}
#endif

static FILE *openRouteStream(RouteStream *state)
{
#if defined(__APPLE__)
    return fropen(state, readRouteDarwin);
#else
    return fopencookie(state, "r", (cookie_io_functions_t){.read = readRouteBytes});
#endif
}

static bool parseRoute(FILE *f, Route *route)
{
    char magic[16]; unsigned n;
    bool ok = fgets(magic, sizeof magic, f) && !strcmp(magic, "MSRRT1\n") &&
              fscanf(f, "%u", &n) == 1 && n >= 2 && n <= 4096;
    if (ok) {
        route->points = calloc(n, sizeof *route->points); route->count = n;
        ok = route->points != NULL;
    }
    for (unsigned i = 0; ok && i < route->count; i++) {
        RoutePoint *p = &route->points[i];
        ok = fscanf(f, "%f %f", &p->x, &p->z) == 2 && isfinite(p->x) && isfinite(p->z) &&
             fabsf(p->x) <= 16384 && fabsf(p->z) <= 16384;
    }
    if (ok) {
        int c; do { c = fgetc(f); } while (c == ' ' || c == '\n' || c == '\r' || c == '\t');
        ok = c == EOF && !ferror(f);
        for (unsigned i = 0; i < route->count; i++) {
            RoutePoint a = route->points[i], b = route->points[(i+1)%route->count];
            route->length += pmHypotf(b.x-a.x, b.z-a.z);
        }
        ok = ok && route->length > 0 && isfinite(route->length);
    }
    return ok;
}

bool routeLoadWithFingerprint(Route *r, const char *path, RouteFingerprint *fingerprint, bool required)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    RouteStream stream = {.source = f, .hash = ASSET_FNV32_INIT, .required = required};
    FILE *tracked = fingerprint ? openRouteStream(&stream) : NULL;
    Route tmp = {0};
    bool ok = (tracked || !required) && parseRoute(tracked ? tracked : f, &tmp) && !ferror(f);
    if (tracked && fclose(tracked) != 0) ok = false;
    if (fclose(f) != 0) ok = false;
    bool available = stream.bytes > 0 && stream.bytes <= ASSET_ROUTE_MAX_BYTES;
    if (!ok || (required && !available)) { routeFree(&tmp); return false; }
    routeFree(r);
    *r = tmp;
    if (fingerprint)
        *fingerprint = (RouteFingerprint){.available = available, .hash = available ? stream.hash : 0};
    return true;
}

bool routeLoad(Route *r, const char *path)
{
    return routeLoadWithFingerprint(r, path, NULL, false);
}

RoutePoint routeSample(const Route *r, float distance)
{
    if (!r->count || !isfinite(distance)) return (RoutePoint){0};
    distance = fmodf(distance, r->length);
    if (distance < 0) distance += r->length;
    for (unsigned i = 0; i < r->count; i++) {
        RoutePoint a = r->points[i], b = r->points[(i+1)%r->count];
        float length = pmHypotf(b.x-a.x, b.z-a.z);
        if (length > 0 && distance <= length) {
            float t = distance / length;
            return (RoutePoint){a.x+(b.x-a.x)*t, a.z+(b.z-a.z)*t};
        }
        distance -= length;
    }
    return r->points[0];
}

void routeSegmentStations(const Route *r, float *stations)
{
    float walked=0.0f;
    for (unsigned i=0;i<r->count;i++) {
        const RoutePoint a=r->points[i], b=r->points[(i+1)%r->count];
        stations[i]=walked;
        walked+=pmHypotf(b.x-a.x,b.z-a.z);
    }
    stations[r->count]=walked;
}

RouteSectionProjection routeProjectSection(const Route *r, RoutePoint point, float start, float end,
                                           float *offset, double *horizontalError)
{
    return routeProjectSectionFrom(r,point,start,end,NULL,offset,horizontalError);
}

RouteSectionProjection routeProjectSectionFrom(const Route *r, RoutePoint point, float start, float end,
                                               const float *stations, float *offset, double *horizontalError)
{
    if (r->count<2 || !isfinite(r->length) || !isfinite(point.x) || !isfinite(point.z) ||
        !isfinite(start) || !isfinite(end) || start<0.0f || end<0.0f ||
        start>=r->length || end>=r->length || start==end) return ROUTE_SECTION_UNRESOLVED;
    const double stationTolerance=0.001;
    const bool wraps=end<start;
    const double limit=wraps ? (double)end+r->length : end;
    double bestError=INFINITY, bestStation=0.0;
    bool ambiguous=false;
    for (unsigned pass=0;pass<=(unsigned)wraps;pass++) {
        float walked=0.0f;
        unsigned first=0;
        /* Segments that end before start are skipped by the test below without any effect on
         * the result; with the station table jump over them without the hypot per segment.
         * Only the first lap pass starts at start; the wrapped pass starts at the seam. */
        if (stations && pass==0)
            while (first+1<r->count && (double)stations[first+1]<start) first++;
        if (first) walked=stations[first];
        for (unsigned i=first;i<r->count;i++) {
            const RoutePoint a=r->points[i], b=r->points[(i+1)%r->count];
            const float dx=b.x-a.x, dz=b.z-a.z, length=pmHypotf(dx,dz);
            const double lapBase=pass ? r->length : 0.0;
            const double segmentStart=lapBase+walked;
            walked+=length;
            const double segmentEnd=lapBase+walked;
            const double span=segmentEnd-segmentStart;
            /* Use cumulative stations for both endpoints so a shared vertex
             * or the seam has the same distance from either adjacent edge. */
            if (segmentStart>limit) break;
            if (span<=0.0 || segmentEnd<start) continue;
            const double lo=fmax(0.0,((double)start-segmentStart)/span);
            const double hi=fmin(1.0,(limit-segmentStart)/span);
            const double norm=(double)dx*dx+(double)dz*dz;
            double t=(((double)point.x-a.x)*dx+((double)point.z-a.z)*dz)/norm;
            t=fmax(lo,fmin(hi,t));
            const double ex=(double)point.x-(a.x+t*dx), ez=(double)point.z-(a.z+t*dz);
            const double error=ex*ex+ez*ez, candidate=segmentStart+t*span;
            if (error<bestError) {
                bestError=error;
                bestStation=candidate;
                ambiguous=false;
            } else if (error==bestError && fabs(candidate-bestStation)>stationTolerance) {
                ambiguous=true;
            }
        }
    }
    if (!isfinite(bestError) || ambiguous) return ROUTE_SECTION_UNRESOLVED;
    *offset=(float)(bestStation-start);
    *horizontalError=sqrt(bestError);
    if (bestStation-start<=stationTolerance || limit-bestStation<=stationTolerance)
        return ROUTE_SECTION_BOUNDARY;
    return ROUTE_SECTION_INTERIOR;
}

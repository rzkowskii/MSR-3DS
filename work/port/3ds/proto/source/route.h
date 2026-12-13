#ifndef MSR_ROUTE_H
#define MSR_ROUTE_H
#include <stdbool.h>
#include <stdint.h>
typedef struct { float x, z; } RoutePoint;
typedef struct { RoutePoint *points; unsigned count; float length; } Route;
typedef struct { uint32_t hash; bool available; } RouteFingerprint;
bool routeLoad(Route *route, const char *path);
/* Report the FNV-1a of the bytes parsed from this open. When required, reject
 * at the event byte limit. Failure leaves both outputs intact. */
bool routeLoadWithFingerprint(Route *route, const char *path, RouteFingerprint *fingerprint, bool required);
void routeFree(Route *route);
RoutePoint routeSample(const Route *route, float distance);
typedef enum { ROUTE_SECTION_UNRESOLVED, ROUTE_SECTION_INTERIOR, ROUTE_SECTION_BOUNDARY } RouteSectionProjection;
/* Project onto the forward interval from start to end; it may cross the
 * route seam. Stations are in [0,length). Offset is measured from start.
 * Horizontal error is the distance from the car to the estimated point.
 * A projection at either limit is reported as a boundary. Equally near
 * points at different distances are unresolved and leave outputs unchanged. */
RouteSectionProjection routeProjectSection(const Route *route, RoutePoint point, float start, float end,
                                           float *offset, double *horizontalError);
/* Cumulative station of every segment start, count+1 floats (the last is the total), accumulated in
 * the same float order routeProjectSection walks, so the two agree bit for bit. */
void routeSegmentStations(const Route *route, float *stations);
/* Same result as routeProjectSection, but skips the segments before start using that table (NULL = no table). */
RouteSectionProjection routeProjectSectionFrom(const Route *route, RoutePoint point, float start, float end,
                                               const float *stations, float *offset, double *horizontalError);
#endif

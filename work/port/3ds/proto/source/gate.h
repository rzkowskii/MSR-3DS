#ifndef MSR_GATE_H
#define MSR_GATE_H

typedef struct { float x, y, z; } GatePoint;
typedef enum { GATE_MISS = 0, GATE_COLLINEAR = 1, GATE_POINT = 2 } GateHit;

/* Signed line value using the same arithmetic as the segment predicate. */
float gateSignedSide(const GatePoint *a, const GatePoint *b, const GatePoint *point);

/* Reviewed X/Z segment predicate from the original live crossing consumer.
 * Both travel directions and endpoints are admitted. Lap order belongs to
 * the caller. POINT writes X/Z only; Y and output on other returns survive.
 */
GateHit gateIntersect(const GatePoint *a, const GatePoint *b,
                      const GatePoint *previous, const GatePoint *current,
                      GatePoint *intersection);

#endif

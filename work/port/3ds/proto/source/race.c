#include "race.h"

#include <math.h>
#include "portmath.h"

CoursePoint raceCoursePoint(float distance)
{
	const float half = COURSE_STRAIGHT_HALF;
	const float radius = COURSE_RADIUS;
	const float bend = COURSE_PI * radius;
	distance = fmodf(distance, COURSE_LENGTH);
	if (distance < 0.0f) distance += COURSE_LENGTH;

	if (distance < half)
		return (CoursePoint){-radius, distance, 1.0f, 0.0f};
	distance -= half;
	if (distance < bend) {
		float angle = distance / radius;
		float c = pmCosf(angle), s = pmSinf(angle);
		return (CoursePoint){-radius * c, half + radius * s, c, -s};
	}
	distance -= bend;
	if (distance < 2.0f * half)
		return (CoursePoint){radius, half - distance, -1.0f, 0.0f};
	distance -= 2.0f * half;
	if (distance < bend) {
		float angle = distance / radius;
		float c = pmCosf(angle), s = pmSinf(angle);
		return (CoursePoint){radius * c, -half - radius * s, -c, s};
	}
	return (CoursePoint){-radius, distance - bend - half, 1.0f, 0.0f};
}

void raceRestart(Race *race)
{
	float best = race->bestLap;
	CoursePoint start = raceCoursePoint(-7.0f);
	*race = (Race){.x = start.x, .z = start.z, .bestLap = best};
}

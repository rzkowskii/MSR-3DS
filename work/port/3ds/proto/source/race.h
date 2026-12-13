#ifndef DRIVING_DEMO_RACE_H
#define DRIVING_DEMO_RACE_H

#include <stdbool.h>

#define COURSE_RADIUS 23.0f
#define COURSE_STRAIGHT_HALF 28.0f
#define COURSE_ROAD_HALF 5.4f
#define COURSE_PI 3.14159265358979323846f
#define COURSE_LENGTH (4.0f * COURSE_STRAIGHT_HALF + 2.0f * COURSE_PI * COURSE_RADIUS)

typedef struct {
	float x, z;
	float rightX, rightZ;
} CoursePoint;

typedef struct {
	float x, y, z, yaw, speed;
	float elapsed, lastLap, bestLap;
	unsigned laps, nextGate;
	bool timing;
} Race;

CoursePoint raceCoursePoint(float distance);
void raceRestart(Race *race);

#endif

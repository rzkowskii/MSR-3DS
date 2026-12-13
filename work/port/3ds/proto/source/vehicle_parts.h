#ifndef MSR_VEHICLE_PARTS_H
#define MSR_VEHICLE_PARTS_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint32_t first,count; float x,y,z,radius; unsigned front,drawSlot;
} VehiclePart;
typedef struct { VehiclePart part[32]; unsigned count; } VehicleParts;
bool vehiclePartsLoad(VehicleParts *parts,const char *path,uint32_t corners);
const VehiclePart *vehiclePartForRange(const VehicleParts *parts,uint32_t first,uint32_t count);
float vehicleRoll(float signedTravel,float radius);
void vehicleTransform(const VehiclePart *part,float travel,float steer,const float point[3],float out[3]);
#endif

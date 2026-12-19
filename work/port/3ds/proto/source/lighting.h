#ifndef MSR_LIGHTING_H
#define MSR_LIGHTING_H
#include <stdbool.h>
#include <stdint.h>
/* Index 256 is an explicit unlit corner; source lit IDs occupy 0..255. */
typedef struct {uint32_t index;float u,v;} VehicleLightCorner;
typedef struct {VehicleLightCorner *corners;uint32_t count,uvFactor;float directions[256][3];} VehicleLighting;
void lightingDirection(uint8_t index,float normal[3]);
bool lightingBuild(const float directions[256][3],const float transform[16],const float worldLight[3],float table[256]);
bool lightingLoad(VehicleLighting *lighting,const char *path,uint32_t expectedCorners);
void lightingFree(VehicleLighting *lighting);
/* The original draws a car model in the PVR's intensity mode: the face colour is car+0x3d0, the mean ground colour under the wheels
 * (0xAARRGGBB, 0x8c037b84 -> 0x8c0dcb90), and each vertex carries the intensity of lightingBuild. The RGB channels equal face * values[i] for the
 * lit ids 0..255; id 256 (unlit) is left grey values[256]. The rounding of the product is the PVR's and was not measured. */
/* Expand to the GPU's RGBA order here so the vertex loop can copy a whole colour. */
void lightingTint(uint32_t face,const uint8_t values[257],uint8_t rgba[257][4]);
/* Face colour of wheel k (0x8c03811e..0x8c03817e): every byte of the car colour times one side's light, truncated. side = table[8] of
 * lightingBuild for the right wheels (k 1, 3), table[136] for the left (k 0, 2). */
uint32_t lightingWheelFace(uint32_t face,float side);
/* Face colour of a brake disc (0x8c038194..0x8c038234): red + trunc(60 * heat) on the wheel colour, what passes 255 is taken from
 * green and blue, then R, G and B are halved. heat = wheel record +0x68 (vehicle_tyre.c). */
uint32_t lightingDiscFace(uint32_t wheelFace,float heat);
/* Face colour of the number plate model car+0x4cc (0x8c037bb4..0x8c037c3c): the car colour, at night + 0x40 per channel up to 255. */
uint32_t lightingPlateFace(uint32_t face,bool night);
/* Colour of the driver model (0x8c0a7882..0x8c0a78e6): the car colour - 0x40 (roof 0, topless) or - 0x50 (1 hard, 2 soft), floor 0. */
uint32_t lightingDriverFace(uint32_t face,unsigned roof);
/* A corner range of the car mesh; count 0 = absent. */
typedef struct {uint32_t first,count;} LightingSpan;
/* models/vehicle_plate.txt, "MSRNP1 <first> <count>": the plate's corners in the car mesh (tools/vehicle_plate.py). False and an
 * empty span when the file is absent or does not fit a mesh of `corners` corners. */
bool lightingPlateLoad(const char *path,uint32_t corners,LightingSpan *plate);
/* Repaints the parts of the car mesh that the original draws with their own face colour, over a buffer already filled for the body.
 * part[0..3] wheels, [4..7] discs, [8..11] calipers, each group in the order FL, FR, RL, RR; side = {table[136], table[8]} of
 * lightingBuild; car = native record for the disc heat, NULL = cold. rgba holds the indexed vertices. These parts use flat colours with alpha 255. */
void lightingCarParts(uint32_t vertices,uint32_t face,const float side[2],const uint8_t *car,
                      const LightingSpan part[12],LightingSpan plate,bool night,uint8_t (*rgba)[4]);
#endif

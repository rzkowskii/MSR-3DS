#include "vehicle_parts.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

bool vehiclePartsLoad(VehicleParts *out,const char *path,uint32_t corners) {
    FILE *f=fopen(path,"rb");if (!f) return false;
    VehicleParts result={0};char line[256];uint32_t next=0;
    bool header=fgets(line,sizeof line,f)!=NULL;
    bool version2=header && !strcmp(line,"MSRP2\n");
    bool ok=version2 || (header && !strcmp(line,"MSRP1\n"));
    const VehiclePart *slots[13]={0};
    while (ok && fgets(line,sizeof line,f)) {
        if (result.count==32) {ok=false;break;}
        VehiclePart *p=&result.part[result.count];unsigned first,count,front,slot=0;char extra;
        int fields=version2 ? sscanf(line,"%u %u %f %f %f %f %u %u %c",
                                     &first,&count,&p->x,&p->y,&p->z,&p->radius,&front,&slot,&extra) :
                             sscanf(line,"%u %u %f %f %f %f %u %c",
                                     &first,&count,&p->x,&p->y,&p->z,&p->radius,&front,&extra);
        if (fields!=(version2 ? 8 : 7) || slot>12 ||
            first!=next || !count || count%3 || next>corners || count>corners-next || front>1 ||
            !isfinite(p->x)||!isfinite(p->y)||!isfinite(p->z)||!isfinite(p->radius)||p->radius<0||p->radius>10) {ok=false;break;}
        if (version2) {
            bool frontSlot=slot && (slot-1)%4<2;
            if (slots[slot] || ((result.count==0)!=(slot==0)) ||
                ((p->radius>0)!=(slot>=1 && slot<=8)) || front!=frontSlot) {ok=false;break;}
            slots[slot]=p;
        }
        p->first=first;p->count=count;p->front=front;p->drawSlot=slot;next+=count;result.count++;
    }
    ok=ok&&!ferror(f)&&result.count&&next==corners;fclose(f);
    for (unsigned wheel=0;ok && version2 && wheel<4;wheel++) {
        const VehiclePart *tyre=slots[1+wheel],*disc=slots[5+wheel],*caliper=slots[9+wheel];
        if (!tyre || (disc && tyre->radius!=disc->radius) ||
            (caliper && (!disc || caliper->x!=disc->x || caliper->y!=disc->y || caliper->z!=disc->z)))
            ok=false;
    }
    if (ok) *out=result;
    return ok;
}

const VehiclePart *vehiclePartForRange(const VehicleParts *parts,uint32_t first,uint32_t count) {
    for (unsigned i=0;i<parts->count;i++) {
        const VehiclePart *p=&parts->part[i];
        if (first>=p->first && first-p->first<=p->count && count<=p->count-(first-p->first)) return p;
    }
    return NULL;
}

float vehicleRoll(float travel,float radius) {
    return isfinite(travel)&&radius>0?remainderf(travel/radius,6.28318530718f):0;
}

void vehicleTransform(const VehiclePart *p,float travel,float steer,const float point[3],float out[3]) {
    float roll=vehicleRoll(travel,p->radius),s=sinf(roll),c=cosf(roll);
    float angle=p->front?steer:0,sy=sinf(angle),cy=cosf(angle);
    float x=point[0]-p->x,y=point[1]-p->y,z=point[2]-p->z;
    float ry=c*y-s*z,rz=s*y+c*z;
    out[0]=cy*x+sy*rz+p->x;out[1]=ry+p->y;out[2]=-sy*x+cy*rz+p->z;
}

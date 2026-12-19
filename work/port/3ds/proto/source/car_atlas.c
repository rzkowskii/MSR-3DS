/* Group small car materials without changing triangle order or sampling a
 * neighbour's texels. The input UVs are the game's already quantised shorts.
 * An unsupported format or an unsuccessful allocation leaves the originals. */
#ifdef __3DS__
#include "car_atlas.h"
#include "diag.h"
#include <limits.h>
#include <stdlib.h>
#include <string.h>

/* One 64 KiB sheet. With 16-bit signed coordinates this leaves 8
 * fractional bits per texel. Never round a source coordinate to fit. */
enum { SIDE=128, SUB=CAR_ATLAS_FACTOR/SIDE };
typedef struct {
	C3D_Tex *tex;
	int u,v,endU,endV;
	int x,y;
	u32 first;
	bool skip;
} Tile;

/* Plate art can change per car even when the body is shared. */
static bool plate(const CarDetail *d,const CityBatch *b)
{
	if (d) for (unsigned i=0;i<CAR_DETAIL_LEVELS;i++) for (unsigned side=0;side<2;side++) {
		CarDetailSpan p=d->level[i].plate[side];
		if (p.count && b->first<p.first+p.count && p.first<b->first+b->count) return true;
	}
	return false;
}

static int floorTexel(int n,int sub)
{
	return n>=0 ? n/sub : -1-((-1-n)/sub);
}

static bool suitable(const C3D_Tex *tex)
{
	int w=tex->width,h=tex->height;
	if (!tex->data || w<8 || h<8 || w>SIDE || h>SIDE || (w&(w-1)) || (h&(h-1)) || tex->maxLevel) return false;
	return tex->fmt==GPU_RGB565 || tex->fmt==GPU_RGBA5551 || tex->fmt==GPU_RGBA4;
}

static bool measure(Tile *t,const fuv *uv,u32 n,int factor)
{
	if (!n || !suitable(t->tex)) return false;
	int w=t->tex->width,h=t->tex->height;
	for (u32 i=0;i<n;i++) {
		int x=uv[i].u*w*SUB,y=uv[i].v*h*SUB;
		if (x%factor || y%factor) return false;
		/* Include a full wrap texel on each edge for bilinear filtering. */
		int u=floorTexel(x/factor,SUB),v=floorTexel(y/factor,SUB);
		if (t->u>u-1) t->u=u-1;
		if (t->v>v-1) t->v=v-1;
		if (t->endU<u+2) t->endU=u+2;
		if (t->endV<v+2) t->endV=v+2;
	}
	return t->endU-t->u<=SIDE && t->endV-t->v<=SIDE;
}

static unsigned at(int w,int h,int u,int v)
{
	static const u8 spread[8]={0,1,4,5,16,17,20,21};
	unsigned s=(unsigned)u&(w-1),row=(h-1)-((unsigned)v&(h-1));
	return (row&~7u)*w+(s&~7u)*8+spread[s&7]+2*spread[row&7];
}

static u32 expand(u16 p,GPU_TEXCOLOR fmt)
{
	if (fmt==GPU_RGBA4) return ((p>>12)<<24 | ((p>>8)&15)<<16 | ((p>>4)&15)<<8 | (p&15))*17u;
	u32 r=p>>11,g=(p>>6)&31,b=(p>>1)&31,a=p&1 ? 255 : 0;
	r=(r<<3)|(r>>2);
	if (fmt==GPU_RGB565) {
		g=(p>>5)&63;
		g=(g<<2)|(g>>4);
		b=p&31;
		a=255;
	} else g=(g<<3)|(g>>2);
	b=(b<<3)|(b>>2);
	return (r<<24)|(g<<16)|(b<<8)|a;
}

/* A tyre strip can repeat around the wheel more than ten times. Put the
 * tread, hub and rim in adjacent columns. Each column repeats along its
 * full height, so a wrap cannot blend in another material vertically. */
enum { STRIP=256, USUB=CAR_ATLAS_FACTOR/STRIP, MAX_WHEEL_TILES=6 };

static bool onWheel(const CityBatch *b,const CarDetail *d,const VehiclePart *part)
{
	if (!d) return part && part->drawSlot<=4;
	for (unsigned i=0;i<CAR_DETAIL_LEVELS;i++) for (unsigned slot=1;slot<=4;slot++) {
		CarDetailSpan s=d->level[i].part[slot].corners;
		if (b->first>=s.first && b->first-s.first<s.count && b->count<=s.count-(b->first-s.first)) return true;
	}
	return false;
}

/* Shift all three corners by the same whole number of source repeats.
 * Applying the modulus to each corner would change interpolation. */
static bool stripTriangle(const Tile *t,fuv *uv,int factor,bool write)
{
	const int w=t->tex->width,h=t->tex->height;
	int v[3],u[3],lo=INT_MAX,hi=INT_MIN;
	for (int j=0;j<3;j++) {
		int x=uv[j].u*w*USUB,y=uv[j].v*h*SUB;
		if (x%factor || y%factor) return false;
		u[j]=x/factor;
		v[j]=y/factor;
		if (v[j]<lo) lo=v[j];
		if (v[j]>hi) hi=v[j];
	}
	const int period=h*SUB;
	int shift=0;
	if (lo<INT16_MIN || hi>INT16_MAX) {
		shift=floorTexel(lo-INT16_MIN,period)*period;
		if (hi-shift>INT16_MAX) return false;
	}
	if (write) for (int j=0;j<3;j++)
		uv[j]=(fuv){(s16)(u[j]+(t->x-t->u)*USUB),(s16)(v[j]-shift)};
	return true;
}

C3D_Tex *carWheelAtlas(CityBatch *b,u32 count,fuv *uv,int factor,const CarDetail *d,const VehiclePart *const *parts)
{
	if (!b || !uv || (!d && !parts) || (factor!=2048 && factor!=4096) || linearSpaceFree()<(6u<<20)) return NULL;
	Tile tiles[MAX_WHEEL_TILES];
	unsigned n=0,uses=0;
	for (u32 i=0;i<count;i++) {
		if (!onWheel(&b[i],d,parts ? parts[i] : NULL)) continue;
		if (!b[i].explicitTwoSided || !b[i].texture || !b[i].count || b[i].count%3) return NULL;
		C3D_Tex *tex=b[i].texture;
		unsigned k=0;
		while (k<n && tiles[k].tex!=tex) k++;
		if (k==n) {
			if (n==MAX_WHEEL_TILES || !suitable(tex)) return NULL;
			if (tex!=&b[i].ownedTexture) {
				/* The Astra, for example, uses its wheel material on
				 * the body first. Preserve that earlier owner. */
				u32 j=0;
				while (j<i && &b[j].ownedTexture!=tex) j++;
				if (j==i || b[j].texture!=tex || onWheel(&b[j],d,parts ? parts[j] : NULL)) return NULL;
			}
			tiles[n++]=(Tile){.tex=tex,.first=i,.u=INT_MAX,.endU=INT_MIN};
		}
		Tile *t=&tiles[k];
		for (u32 j=b[i].first;j<b[i].first+b[i].count;j+=3) {
			if (!stripTriangle(t,uv+j,factor,false)) return NULL;
			for (int m=0;m<3;m++) {
				int x=floorTexel(uv[j+m].u*tex->width,factor);
				if (t->u>x-1) t->u=x-1;
				if (t->endU<x+2) t->endU=x+2;
			}
		}
		uses++;
	}
	if (n<2 || uses<8) return NULL;
	int width=0;
	for (unsigned k=0;k<n;k++) {
		Tile *t=&tiles[k];
		t->x=width;
		width+=t->endU-t->u;
		if (width>STRIP) return NULL;
		if (t->tex!=&b[t->first].ownedTexture) continue;
		/* A wheel-owned image is replaced. Refuse a later body alias. */
		for (u32 i=t->first+1;i<count;i++) if (b[i].texture==t->tex && !onWheel(&b[i],d,parts ? parts[i] : NULL))
			return NULL;
	}
	C3D_Tex sheet;
	if (!C3D_TexInit(&sheet,STRIP,SIDE,GPU_RGBA8)) return NULL;
	C3D_TexSetFilter(&sheet,GPU_LINEAR,GPU_LINEAR);
	C3D_TexSetWrap(&sheet,GPU_REPEAT,GPU_REPEAT);
	u32 *dst=sheet.data;
	memset(dst,0,STRIP*SIDE*sizeof *dst);
	for (unsigned k=0;k<n;k++) {
		const Tile *t=&tiles[k];
		const u16 *src=t->tex->data;
		for (int y=0;y<SIDE;y++) for (int x=t->u;x<t->endU;x++) {
			u16 px=src[at(t->tex->width,t->tex->height,x,y)];
			dst[at(STRIP,SIDE,t->x+x-t->u,y)]=expand(px,t->tex->fmt);
		}
	}
	if (R_FAILED(GSPGPU_FlushDataCache(sheet.data,STRIP*SIDE*sizeof *dst))) {
		C3D_TexDelete(&sheet);
		return NULL;
	}
	/* Keep ownership on the first wheel batch, even when that
	 * batch originally borrowed the texture of an earlier body. */
	C3D_Tex *owner=&b[tiles[0].first].ownedTexture;
	for (u32 i=tiles[0].first;i<count;i++) {
		if (!onWheel(&b[i],d,parts ? parts[i] : NULL)) continue;
		for (unsigned k=0;k<n;k++) if (b[i].texture==tiles[k].tex) {
			for (u32 j=b[i].first;j<b[i].first+b[i].count;j+=3)
				stripTriangle(&tiles[k],uv+j,factor,true);
			b[i].texture=owner;
			break;
		}
	}
	for (unsigned k=0;k<n;k++)
		if (tiles[k].tex==&b[tiles[k].first].ownedTexture) C3D_TexDelete(tiles[k].tex);
	*owner=sheet;
	diagLog("WHEEL ATLAS tiles=%u batches=%u width=%d",n,uses,width);
	return owner;
}

/* Different regional and paint variants can use the same images. Only
 * compare corresponding owners, never names or checksums alone. Detail
 * material textures are immutable and still in linear memory here. */
u32 carShareTextures(CityBatch *dst,const CityBatch *src,u32 count,C3D_Tex **atlas,C3D_Tex **wheelAtlas)
{
	u32 saved=0;
	for (u32 i=0;i<count;i++) {
		C3D_Tex *a=dst[i].texture,*b=src[i].texture;
		if (a!=&dst[i].ownedTexture || b!=&src[i].ownedTexture || a==b ||
		    !a->data || !b->data || a->fmt!=b->fmt || a->width!=b->width || a->height!=b->height ||
		    a->param!=b->param || a->border!=b->border || a->lodParam!=b->lodParam) continue;
		u32 bytes,other;
		const void *local=C3D_Tex2DGetImagePtr(a,-1,&bytes);
		const void *shared=C3D_Tex2DGetImagePtr(b,-1,&other);
		if (!local || !shared || !bytes || bytes!=other || memcmp(local,shared,bytes)) continue;
		for (u32 j=i;j<count;j++) if (dst[j].texture==a) dst[j].texture=b;
		if (*atlas==a) *atlas=b;
		if (*wheelAtlas==a) *wheelAtlas=b;
		C3D_TexDelete(a);
		saved+=bytes;
	}
	return saved;
}

/* Cache a skyline per column. Prefer the low end of the sheet. */
static bool place(Tile *tile,unsigned short skyline[SIDE])
{
	int w=tile->endU-tile->u,h=tile->endV-tile->v;
	int best=SIDE+1;
	for (int x=0;x+w<=SIDE && best;x++) {
		int y=0;
		for (int j=x;j<x+w;j++) if (skyline[j]>y) y=skyline[j];
		if (y<best) {
			tile->x=x;
			best=y;
		}
	}
	if (best+h>SIDE) return false;
	tile->y=best;
	for (int i=0;i<w;i++) skyline[tile->x+i]=best+h;
	return true;
}

static int byArea(const void *a,const void *b)
{
	const Tile *t=a,*s=b;
	if (t->skip!=s->skip) return t->skip ? 1 : -1;
	if (!t->skip) {
		int size=(t->endU-t->u)*(t->endV-t->v)-(s->endU-s->u)*(s->endV-s->v);
		if (size) return size;
	}
	return (t->first>s->first)-(t->first<s->first);
}

C3D_Tex *carAtlasBuild(CityBatch *batches,u32 count,fuv *uv,u32 factor,const CarDetail *detail)
{
	if (!batches || count<3 || !uv || (factor!=2048 && factor!=4096) || linearSpaceFree()<(5u<<20)) return NULL;
	Tile *tiles=calloc(count,sizeof *tiles);
	if (!tiles) return NULL;
	u32 n=0;
	for (u32 i=0;i<count;i++) {
		CityBatch *b=&batches[i];
		if (!b->explicitTwoSided || !b->texture) {free(tiles);return NULL;}
		u32 k=0;
		while (k<n && tiles[k].tex!=b->texture) k++;
		if (k==n) {
			if (b->texture!=&b->ownedTexture) {free(tiles);return NULL;}
			tiles[n++]=(Tile){.tex=b->texture,.first=i,.u=INT_MAX,.v=INT_MAX,.endU=INT_MIN,.endV=INT_MIN};
		}
		if (!tiles[k].skip && (plate(detail,b) || !measure(&tiles[k],uv+b->first,b->count,(int)factor)))
			tiles[k].skip=true;
	}
	qsort(tiles,n,sizeof *tiles,byArea);
	unsigned short skyline[SIDE]={0};
	u32 used=0;
	for (u32 k=0;k<n;k++) if (!tiles[k].skip) {
		if (place(&tiles[k],skyline)) used++;
		else tiles[k].skip=true;
	}
	C3D_Tex sheet;
	if (used<3 || !C3D_TexInit(&sheet,SIDE,SIDE,GPU_RGBA8)) {free(tiles);return NULL;}
	C3D_TexSetFilter(&sheet,GPU_LINEAR,GPU_LINEAR);
	C3D_TexSetWrap(&sheet,GPU_REPEAT,GPU_REPEAT);
	memset(sheet.data,0,SIDE*SIDE*sizeof(u32));
	for (u32 k=0;k<n;k++) {
		Tile *t=&tiles[k];
		if (t->skip) continue;
		const u16 *src=t->tex->data;
		u32 *dst=sheet.data;
		for (int y=t->v;y<t->endV;y++) for (int x=t->u;x<t->endU;x++) {
			u16 px=src[at(t->tex->width,t->tex->height,x,y)];
			unsigned p=at(SIDE,SIDE,t->x+x-t->u,t->y+y-t->v);
			dst[p]=expand(px,t->tex->fmt);
		}
	}
	if (R_FAILED(GSPGPU_FlushDataCache(sheet.data,SIDE*SIDE*sizeof(u32)))) {
		C3D_TexDelete(&sheet);
		free(tiles);
		return NULL;
	}
	/* Nothing refers to the original texels after remapping all uses. Keep
	 * ownership in the first material so freeMaterials still frees it once. */
	C3D_Tex *owner=NULL;
	for (u32 i=0;i<count;i++) {
		CityBatch *b=&batches[i];
		u32 k=0;
		while (k<n && tiles[k].tex!=b->texture) k++;
		if (k==n || tiles[k].skip) continue;
		const Tile *t=&tiles[k];
		if (!owner) owner=t->tex;
		for (u32 j=b->first;j<b->first+b->count;j++) {
			uv[j].u=(s16)(uv[j].u*t->tex->width*SUB/(int)factor+(t->x-t->u)*SUB);
			uv[j].v=(s16)(uv[j].v*t->tex->height*SUB/(int)factor+(t->y-t->v)*SUB);
		}
		b->texture=owner;
	}
	for (u32 k=0;k<n;k++) if (!tiles[k].skip) C3D_TexDelete(tiles[k].tex);
	*owner=sheet;
	diagLog("CAR ATLAS packed=%lu sources=%lu detail=%d",(unsigned long)used,(unsigned long)n,detail!=NULL);
	free(tiles);
	return owner;
}
#endif

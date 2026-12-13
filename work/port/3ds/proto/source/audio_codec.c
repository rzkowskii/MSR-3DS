/* Portable audio core (track: audioplayer).  See audio_codec.h and qa/AUDIOPLAYER.md. */
#include "audio_codec.h"
#include <math.h>
#include <string.h>

#define AUDIO_PI 3.14159265358979323846

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static int16_t clamp16(int32_t v) { return (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

int audioParseCityTable(const uint8_t *data, size_t size, const char *circuit, AudioCityTable *table)
{
    static const char *const areas[] = {
        "FISHERMANS", "FINANCIAL", "PACIFIC", "STJAMES", "TRAFALGAR",
        "WESTMINSTER", "ASAKUSA", "SHIBUYA", "SHINJUKU"
    };
    static const uint8_t cityBanks[] = {2, 1, 3};
    if (!data || !circuit || !table || size < 860u || size > AUDIO_CITY_MAX_SIZE ||
        memcmp(data, "MSAE", 4) || (data[4] != 1 && data[4] != 2) || data[5] >= sizeof(areas)/sizeof(areas[0])) return -1;

    const char *area = areas[data[5]];
    size_t nameSize = strlen(area);
    unsigned bank = cityBanks[data[5] / 3], layouts = data[7];
    if (strncmp(circuit, area, nameSize) || circuit[nameSize] != ' ' ||
        data[6] != bank || !layouts || layouts > AUDIO_CITY_MAX_LAYOUTS) return -2;
    for (unsigned i = 8; i < 20; ++i) if (data[i] >= layouts) return -3;
    size_t cursor = data[4] == 1 ? 860u : AUDIO_CITY_HEADER_SIZE;
    if (cursor > size) return -3;
    for (unsigned i = 20; i < cursor; i += 2) if (rd16(data + i) > 512) return -3;

    AudioCityTable result = {.layoutCount = layouts, .cityBank = bank};
    for (unsigned layout = 0; layout < layouts; ++layout) {
        if (cursor == size) return -4;
        result.layoutOffset[layout] = (uint16_t)cursor;
        unsigned count = data[cursor++];
        if (count > AUDIO_CITY_MAX_EMITTERS || count > (size - cursor) / AUDIO_CITY_RECORD_SIZE) return -4;
        result.emitterCount += count;
        int previous = -1;
        for (unsigned i = 0; i < count; ++i, cursor += AUDIO_CITY_RECORD_SIZE) {
            const uint8_t *record = data + cursor;
            int slot = record[4];
            unsigned variant = record[5] >> 4;
            if (slot <= previous || slot >= (int)AUDIO_CITY_MAX_EMITTERS || (record[5] & 15u) > 5u ||
                (variant && variant != bank) || record[3] != (variant ? 4u : 1u)) return -5;
            if (data[4] == 2 && (record[5] & 15u) == 4u &&
                (record[38] >= 9 || !record[41] || record[41] > 60 ||
                 record[44] > record[40] || rd16(record + 76) < 2)) return -5;
            if (data[4] == 2 && (record[5] & 15u) == 5u) {
                if (rd16(record + 24) == 1) return -5;
                for (unsigned row = 38; row < AUDIO_CITY_RECORD_SIZE; row += 8) {
                    const uint8_t *sequence = record + row;
                    if (sequence[3] && (sequence[0] >= 9 || sequence[1] > 1 || sequence[3] > 60 ||
                        sequence[4] > 59 || sequence[5] > 59 || sequence[6] > sequence[2])) return -5;
                }
            }
            previous = slot;
            for (unsigned offset = 8; offset <= 20; offset += 4) {
                uint32_t bits = rd32(record + offset);
                float value;
                memcpy(&value, &bits, sizeof value);
                if (!isfinite(value) || (offset == 20 && value <= 0.0f)) return -5;
            }
        }
    }
    if (cursor != size) return -4;
    *table = result;
    return 0;
}

void audioReadCityEmitter(const uint8_t record[AUDIO_CITY_RECORD_SIZE], AudioCityEmitter *emitter)
{
    emitter->slot = record[4];
    emitter->mode = record[5] & 15u;
    emitter->variant = record[5] >> 4;
    emitter->program = record[6];
    emitter->gain = record[7];
    for (unsigned axis = 0; axis < 3; ++axis) {
        uint32_t bits = rd32(record + 8 + 4 * axis);
        memcpy(&emitter->position[axis], &bits, sizeof bits);
    }
    uint32_t bits = rd32(record + 20);
    memcpy(&emitter->radius, &bits, sizeof bits);
}

unsigned audioCityDistanceGain(float distance, float near, float radius)
{
    if (!(distance < radius) || !(near < radius)) return 0;
    if (distance <= near) return 255;
    float inverseSpan = 1.0f / (radius - near);
    if (distance < (radius + 2.0f * near) / 3.0f)
        return (unsigned)(255.0f + 384.0f * ((near - distance) * inverseSpan));
    return (unsigned)(190.5f * ((radius - distance) * inverseSpan));
}

unsigned audioCityPan(float right, float forward)
{
    if (!isfinite(right) || !isfinite(forward) || right == 0.0f) return 127;
    float angle = fabsf(atan2f(right, forward));
    if (angle > (float)(AUDIO_PI / 2)) angle = (float)AUDIO_PI - angle;
    /* Fold rear angles into the front half and clamp at the retail pan limit. */
    float swing = fminf(96.0f, angle * (96.0f * 0x1.b2995cp-1f));
    return (unsigned)(127.0f + copysignf(swing, right));
}

void audioCityPanGains(unsigned pan, float *left, float *right)
{
    unsigned level = (pan < 128 ? 127 - pan : pan - 128) >> 3;
    float opposite = level >= 15 ? 0.0f : exp2f(-0.5f * level);
    *left = pan < 128 ? 1.0f : opposite;
    *right = pan < 128 ? opposite : 1.0f;
}

/* ------------------------------------------------------------------ music header */
int audioParseMusicHeader(const uint8_t *b, size_t n, AudioMusicHeader *h)
{
    uint64_t need;
    if (!b || n < AUDIO_HEADER_SIZE || memcmp(b, "MSRA", 4)) return -1;
    h->version = rd16(b + 4); h->codec = rd16(b + 6); h->rate = rd32(b + 8);
    h->channels = rd16(b + 12); h->highpass = rd16(b + 14); h->frames = rd32(b + 16);
    h->dataOffset = rd32(b + 20); h->dataSize = rd32(b + 24); h->loopStart = rd32(b + 28);
    if (h->version != 1 || h->channels < 1 || h->channels > 2 || h->rate < 1000 || h->rate > 192000) return -2;
    if (h->frames == 0 || h->dataOffset < AUDIO_HEADER_SIZE) return -3;
    if (h->loopStart != AUDIO_LOOP_NONE && h->loopStart >= h->frames) return -4;
    if (h->codec == AUDIO_CODEC_PCM16) need = (uint64_t)h->frames * h->channels * 2u;
    else if (h->codec == AUDIO_CODEC_ADX) need = ((uint64_t)h->frames + 31u) / 32u * h->channels * 18u;
    else return -5;
    if (h->dataSize < need) return -6;
    return 0;
}

/* ------------------------------------------------------------------ decoders */
void audioAdxCoefs(uint32_t highpass, uint32_t rate, int32_t *c1, int32_t *c2)
{
    double a = sqrt(2.0) - cos(2.0 * AUDIO_PI * (double)highpass / (double)rate);
    double b = sqrt(2.0) - 1.0;
    double c = (a - sqrt((a + b) * (a - b))) / b;
    *c1 = (int32_t)(c * 2.0 * 4096.0);
    *c2 = (int32_t)(-c * c * 4096.0);
}

void audioAdxFrame(const uint8_t *fr, int32_t c1, int32_t c2, int32_t *hist, int16_t *out, int stride)
{
    int32_t scale = ((((int32_t)fr[0] << 8) | fr[1]) & 0x1fff) + 1;
    int32_t s1 = hist[0], s2 = hist[1];
    for (int k = 0; k < 16; k++) {
        int v = fr[2 + k];
        for (int half = 0; half < 2; half++) {
            int32_t nib = half ? (v & 15) : (v >> 4);
            if (nib > 7) nib -= 16;
            int64_t pred = ((int64_t)c1 * s1 + (int64_t)c2 * s2) >> 12;
            int16_t s = clamp16((int32_t)(nib * scale + pred));
            *out = s; out += stride;
            s2 = s1; s1 = s;
        }
    }
    hist[0] = s1; hist[1] = s2;
}

static const int8_t AICA_QM[16] = {1, 3, 5, 7, 9, 11, 13, 15, -1, -3, -5, -7, -9, -11, -13, -15};
static const int16_t AICA_IS[8] = {0xe6, 0xe6, 0xe6, 0xe6, 0x133, 0x199, 0x200, 0x266};

uint32_t audioAicaAdpcm(const uint8_t *src, uint32_t n, int16_t *out)
{
    int32_t sig = 0, q = 0x7f;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t b = src[i >> 1];
        int nib = (i & 1) ? (b >> 4) : (b & 15);
        int32_t t = q * AICA_QM[nib];
        sig += t / 8;                                /* C division truncates toward zero, as the reference */
        sig = clamp16(sig);
        out[i] = (int16_t)sig;
        q = (q * AICA_IS[nib & 7]) >> 8;
        q = q < 0x7f ? 0x7f : q > 0x6000 ? 0x6000 : q;
    }
    return n;
}

void audioPcm8(const uint8_t *src, uint32_t n, int16_t *out)
{
    for (uint32_t i = 0; i < n; i++) out[i] = (int16_t)((int8_t)src[i] * 256);
}

/* ------------------------------------------------------------------ stream */
#define AUDIO_RESET_HISTORY(s) memset((s)->hist, 0, sizeof((s)->hist))

uint32_t audioStreamSize(void) { return (uint32_t)sizeof(AudioStream); }

static size_t memRead(void *ctx, void *dst, size_t n)
{
    AudioStream *s = (AudioStream *)ctx;
    size_t left = s->memPos < s->memSize ? s->memSize - s->memPos : 0;
    if (n > left) n = left;
    memcpy(dst, s->mem + s->memPos, n);
    s->memPos += n;
    return n;
}

static int memSeek(void *ctx, uint32_t off)
{
    AudioStream *s = (AudioStream *)ctx;
    if (off > s->memSize) return -1;
    s->memPos = off;
    return 0;
}

static int adxBlock(AudioStream *s)
{
    uint8_t fr[36];
    size_t want = (size_t)18 * s->h.channels;
    if (s->read(s->ctx, fr, want) != want) { s->error = 1; return -1; }
    if (s->loop && !s->haveAdxLoopHistory && s->h.loopStart != 0 &&
        s->h.loopStart != AUDIO_LOOP_NONE && s->pos == (s->h.loopStart & ~31u)) {
        memcpy(s->adxLoopHistory, s->hist, sizeof s->adxLoopHistory);
        s->haveAdxLoopHistory = 1;
    }
    for (int c = 0; c < s->h.channels; c++)
        audioAdxFrame(fr + 18 * c, s->c1, s->c2, s->hist[c], s->block + c, s->h.channels);
    s->blockFill = 32; s->blockPos = 0;
    return 0;
}

static int rewindTo(AudioStream *s, uint32_t start)
{
    uint32_t first = start & ~31u;
    uint64_t offset = (uint64_t)s->h.dataOffset + (uint64_t)(first / 32u) * s->h.channels * 18u;
    if (s->haveAdxLoopHistory && start == s->h.loopStart && offset <= UINT32_MAX) {
        if (s->seek(s->ctx, (uint32_t)offset)) { s->error = 1; return -1; }
        memcpy(s->hist, s->adxLoopHistory, sizeof s->hist);
    } else {
        if (s->seek(s->ctx, s->h.dataOffset)) { s->error = 1; return -1; }
        AUDIO_RESET_HISTORY(s);
        first = 0;
    }
    s->pos = first; s->blockFill = s->blockPos = 0;
    if (!start) return 0;
    if (s->h.codec == AUDIO_CODEC_PCM16) {
        if (s->seek(s->ctx, s->h.dataOffset + start * 2u * s->h.channels)) { s->error = 1; return -1; }
        s->pos = start;
        return 0;
    }
    while (start - s->pos >= 32u) {                  /* Fallback when the predictor checkpoint is unavailable. */
        if (adxBlock(s)) return -1;
        s->pos += 32u;
    }
    if (s->pos < start) {
        if (adxBlock(s)) return -1;
        s->blockPos = start - s->pos;
        s->pos = start;
    } else {
        s->blockFill = s->blockPos = 0;
    }
    return 0;
}

int audioStreamOpen(AudioStream *s, const AudioMusicHeader *h, AudioReadFn rd, AudioSeekFn sk, void *ctx, int loop)
{
    const uint8_t *mem = s->mem; size_t memSize = s->memSize;
    memset(s, 0, sizeof(*s));
    s->mem = mem; s->memSize = memSize;
    s->h = *h; s->read = rd; s->seek = sk; s->ctx = ctx; s->loop = loop;
    if (h->codec == AUDIO_CODEC_ADX) audioAdxCoefs(h->highpass, h->rate, &s->c1, &s->c2);
    return rewindTo(s, 0);
}

int audioStreamOpenMemory(AudioStream *s, const uint8_t *buf, size_t n, int loop)
{
    AudioMusicHeader h;
    int r = audioParseMusicHeader(buf, n, &h);
    if (r) return r;
    if ((uint64_t)h.dataOffset + h.dataSize > n) return -7;
    s->mem = buf; s->memSize = n;
    return audioStreamOpen(s, &h, memRead, memSeek, s, loop);
}

uint32_t audioStreamRead(AudioStream *s, int16_t *out, uint32_t frames)
{
    uint32_t done = 0, ch = s->h.channels;
    while (done < frames && !s->error) {
        if (s->pos >= s->h.frames) {
            if (!s->loop) break;
            if (rewindTo(s, s->h.loopStart == AUDIO_LOOP_NONE ? 0 : s->h.loopStart)) break;
            continue;
        }
        uint32_t n = frames - done, left = s->h.frames - s->pos;
        if (n > left) n = left;
        if (s->h.codec == AUDIO_CODEC_PCM16) {
            size_t bytes = (size_t)n * ch * 2u;
            if (s->read(s->ctx, out + (size_t)done * ch, bytes) != bytes) { s->error = 1; break; }
        } else {
            if (s->blockPos >= s->blockFill && adxBlock(s)) break;
            uint32_t avail = s->blockFill - s->blockPos;
            if (n > avail) n = avail;
            memcpy(out + (size_t)done * ch, s->block + s->blockPos * ch, (size_t)n * ch * 2u);
            s->blockPos += n;
        }
        s->pos += n; done += n;
    }
    return done;
}

/* ------------------------------------------------------------------ resampler and pitch */
uint32_t audioResampleStep(double ratio)
{
    double v = floor(ratio * 65536.0 + 0.5);
    if (!(v >= 1.0)) v = 1.0;
    if (v > 4294967295.0) v = 4294967295.0;
    return (uint32_t)v;
}

uint32_t audioResampleLinear(const int16_t *src, uint32_t frames, int channels, uint32_t step, uint32_t *pos,
                             int16_t *dst, uint32_t dstMax)
{
    uint32_t p = *pos, n = 0;
    while (n < dstMax && (p >> 16) < frames) {
        uint32_t i = p >> 16;
        int32_t frac = (int32_t)(p & 0xffffu);
        for (int c = 0; c < channels; c++) {
            int32_t s0 = src[i * channels + c];
            int32_t s1 = (i + 1 < frames) ? src[(i + 1) * channels + c] : s0;
            dst[n * channels + c] = (int16_t)(s0 + (int32_t)(((int64_t)(s1 - s0) * frac) >> 16));
        }
        n++; p += step;
    }
    *pos = p;
    return n;
}

double audioKeyRatio(int note, int root, int cents)
{
    return pow(2.0, (double)(note - root) / 12.0 + (double)cents / 1200.0);
}

double audioAicaRate(int oct4, uint32_t fns)
{
    int o = oct4 & 15;
    if (o >= 8) o -= 16;
    return 44100.0 * pow(2.0, (double)o) * (double)(1024u + (fns & 1023u)) / 1024.0;
}

/* ------------------------------------------------------------------ settings */
void audioSettingsDefault(AudioSettings *s)
{
    s->enabled = 0; s->masterPercent = 0; s->musicPercent = 100; s->sfxPercent = 100;
}

static int isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\v' || c == '\f'; }

static void trim(const char **a, const char **b)
{
    while (*a < *b && isSpace(**a)) (*a)++;
    while (*b > *a && isSpace((*b)[-1])) (*b)--;
}

static int keyIs(const char *a, const char *b, const char *k)
{
    size_t n = strlen(k);
    return (size_t)(b - a) == n && !memcmp(a, k, n);
}

void audioSettingsParse(AudioSettings *s, const char *text, size_t n)
{
    const char *p = text, *end = text + n;
    while (p < end) {
        const char *ls = p, *le = p, *eq, *ka, *kb, *va, *vb;
        while (le < end && *le != '\n') le++;
        p = le < end ? le + 1 : le;
        for (const char *q = ls; q < le; q++) if (*q == '#') { le = q; break; }
        for (eq = ls; eq < le && *eq != '='; eq++) {}
        if (eq >= le) continue;
        ka = ls; kb = eq; va = eq + 1; vb = le;
        trim(&ka, &kb); trim(&va, &vb);
        int neg = 0, digits = 0, val = 0;
        if (va < vb && *va == '-') { neg = 1; va++; }
        for (const char *q = va; q < vb; q++) {
            if (*q < '0' || *q > '9') { digits = -1; break; }
            digits++;
            val = val * 10 + (*q - '0');
            if (val > 1000) val = 1000;
        }
        if (digits <= 0) continue;
        if (neg) val = -val;
        int pct = val < 0 ? 0 : val > 100 ? 100 : val;
        if (keyIs(ka, kb, "enabled")) s->enabled = val ? 1 : 0;
        else if (keyIs(ka, kb, "master_volume")) s->masterPercent = pct;
        else if (keyIs(ka, kb, "music_volume")) s->musicPercent = pct;
        else if (keyIs(ka, kb, "sfx_volume")) s->sfxPercent = pct;
    }
}

float audioSettingsMaster(const AudioSettings *s)
{
#ifdef AUDIO_FORCE_MUTE
    (void)s;
    return 0.0f;
#else
    return s->enabled ? (float)s->masterPercent / 100.0f : 0.0f;
#endif
}

float audioSettingsChannel(const AudioSettings *s, int which)
{
    return audioSettingsMaster(s) * (float)(which ? s->sfxPercent : s->musicPercent) / 100.0f;
}

/* ------------------------------------------------------------------ sample bank */
int audioParseSfxBank(const uint8_t *b, size_t n, uint32_t *count, uint32_t *dataOffset, uint32_t *dataSize)
{
    uint32_t c, o, z, ec;
    if (!b || n < AUDIO_HEADER_SIZE || memcmp(b, "MSRS", 4) || rd16(b + 4) != 1) return -1;
    c = rd16(b + 6); o = rd32(b + 8); z = rd32(b + 12); ec = rd32(b + 16);
    if ((uint64_t)o < AUDIO_HEADER_SIZE + (uint64_t)AUDIO_SFX_ENTRY_SIZE * c || o > n || z > n - o) return -2;
    if (ec > AUDIO_ENGINE_MAX) return -3;
    for (uint32_t k = 0; k < ec; k++) if (rd16(b + 20 + 2 * k) >= c) return -4;
    *count = c; *dataOffset = o; *dataSize = z;
    return 0;
}

uint32_t audioRootRate(uint32_t rate, unsigned root)
{
    if (!root || root > 127u || root == 60u) return rate;
    return (uint32_t)lround((double)rate * pow(2.0, (60.0 - (double)root) / 12.0));
}

int audioSfxEntry(const uint8_t *b, size_t n, uint32_t i, AudioSfxEntry *e)
{
    uint32_t c, o, z;
    const uint8_t *p;
    if (audioParseSfxBank(b, n, &c, &o, &z) || i >= c) return -1;
    p = b + AUDIO_HEADER_SIZE + AUDIO_SFX_ENTRY_SIZE * i;
    e->prog = rd16(p); e->layer = p[2]; e->flags = p[3]; e->rate = rd32(p + 4); e->offset = rd32(p + 8);
    e->frames = rd32(p + 12); e->loopStart = rd32(p + 16); e->root = p[20]; e->srcFormat = p[21];
    if ((e->offset & 1u) || (uint64_t)e->offset + (uint64_t)e->frames * 2u > z) return -2;
    if (e->rate < 1000 || e->rate > 192000) return -3;
    e->rate = audioRootRate(e->rate, e->root);
    return 0;
}

int audioSfxEngineCount(const uint8_t *b, size_t n)
{
    uint32_t c, o, z;
    if (audioParseSfxBank(b, n, &c, &o, &z)) return 0;
    return (int)rd32(b + 16);
}

int audioSfxEngineEntry(const uint8_t *b, size_t n, int k)
{
    if (k < 0 || k >= audioSfxEngineCount(b, n)) return -1;
    return rd16(b + 20 + 2 * k);
}

/* SoundSet order of the retail table at 0x8c0f09f0 (MX5, ALFA_SPIDER, TVR, MGF, RX7, MEGANE, BARCHETTA), as the file stems of
 * the banks; the same list as tools/engine_layers_pack.py SETS. */
static const char *const kEngineBank[AUDIO_ENGINE_SETS] = {
    "audio/sfx/MX5.mss", "audio/sfx/ALFASPIDER.mss", "audio/sfx/TVR.mss",
    "audio/sfx/MGF.mss", "audio/sfx/RX7.mss", "audio/sfx/MEGANE.mss", "audio/sfx/BARCHETTA.mss"
};
static const char *const kEngineLayers[AUDIO_ENGINE_SETS] = {
    "audio/engine_layers_MX5.msel", "audio/engine_layers_ALFASPIDER.msel", "audio/engine_layers_TVR.msel",
    "audio/engine_layers_MGF.msel", "audio/engine_layers_RX7.msel", "audio/engine_layers_MEGANE.msel",
    "audio/engine_layers_BARCHETTA.msel"
};

int audioEngineSoundSet(const char *bankPath)
{
    if (!bankPath) return -1;
    for (unsigned i = 0; i < AUDIO_ENGINE_SETS; ++i)
        if (!strcmp(bankPath, kEngineBank[i])) return (int)i;
    return -1;
}

const char *audioEngineBankRel(int soundSet) { return soundSet >= 0 && soundSet < AUDIO_ENGINE_SETS ? kEngineBank[soundSet] : NULL; }
const char *audioEngineLayersRel(int soundSet) { return soundSet >= 0 && soundSet < AUDIO_ENGINE_SETS ? kEngineLayers[soundSet] : NULL; }

int audioEngineSoundSetOfCar(int car)
{
    /* SoundSet key of CARS.INI for the 56 cars, in file order (BARCHETTA, MX5, MIATA, EUNOS, MGF, ASTRA_COUPE, MEGANE,
     * ASTRA_SPORT, ALFA_SPIDER, 206, ... UKBUS, USBUS, JBUS); tools/test_audio_soundset.py compares it with the disc. */
    static const uint8_t setOfCar[AUDIO_ENGINE_CARS] = {
        6, 0, 0, 0, 3, 3, 5, 3, 1, 3, 5, 1, 0, 0, 5, 4, 5, 5, 3, 1, 1, 1, 6, 1,
        1, 1, 6, 5, 5, 5, 0, 0, 6, 6, 2, 1, 1, 1, 1, 3, 1, 1, 5, 1, 4, 2, 5, 2,
        2, 2, 2, 2, 2, 2, 2, 2
    };
    return car >= 1 && car <= AUDIO_ENGINE_CARS ? setOfCar[car - 1] : -1;
}

int audioEngineSoundSetOfVehicleRoot(const char *vehicleRoot)
{
    static const char tag[] = "vehicles/retail-";
    if (!vehicleRoot) return -1;
    const char *at = strstr(vehicleRoot, tag);
    if (!at) return -1;
    at += sizeof tag - 1;
    if (at[0] < '0' || at[0] > '9' || at[1] < '0' || at[1] > '9' || at[2] != '-') return -1;
    return audioEngineSoundSetOfCar((at[0] - '0') * 10 + (at[1] - '0'));
}

int audioEngineBankForCar(const char *vehicleRoot, AudioFileExists exists, void *user, char *out, size_t size, int *setOut)
{
    const int set = audioEngineSoundSetOfVehicleRoot(vehicleRoot);
    if (setOut) *setOut = set;
    if (set < 0 || !exists || !out) return 0;
    const char *bank = audioEngineBankRel(set), *layers = audioEngineLayersRel(set);
    if (strlen(bank) >= size || !exists(user, bank) || !exists(user, layers)) return 0;
    memcpy(out, bank, strlen(bank) + 1);
    return 1;
}

int audioParseEngineLayers(const uint8_t *data, size_t size, int soundSet,
                           const uint8_t *bank, size_t bankSize, AudioEngineProfile *out)
{
    static const uint8_t programs[AUDIO_ENGINE_LAYER_COUNT] = {0, 2, 3, 5, 8, 11};
    if (!data || !out || size != AUDIO_ENGINE_LAYER_SIZE || soundSet < 0 || soundSet > 6 ||
        memcmp(data, "MSEL", 4) || data[4] != 1 || data[5] != soundSet ||
        data[6] != 4 || data[7] != 2) return -2;
    if (audioSfxEngineCount(bank, bankSize) != AUDIO_ENGINE_LAYER_COUNT) return -3;
    AudioEngineProfile parsed;
    for (unsigned i = 0; i < AUDIO_ENGINE_LAYER_COUNT; ++i) {
        const uint8_t *row = data + 8 + 32 * i;
        float f[6];
        for (unsigned j = 0; j < 6; ++j) {
            uint32_t bits = rd32(row + 4 * j);
            memcpy(&f[j], &bits, sizeof bits);
            if (!isfinite(f[j])) return -2;
        }
        uint32_t pitch = rd32(row + 24), key = rd32(row + 28);
        unsigned prog = programs[i];
        if (f[0] < 0.0f || f[0] > f[4] || f[1] < -1.0f ||
            f[1] > f[2] || f[2] > f[3] || f[3] > f[4] || f[5] < 0.0f || f[5] > 255.0f ||
            pitch < 128 || pitch > 511 || key != (0x02000000u | (prog << 8) | prog)) return -2;
        int entry = audioSfxEngineEntry(bank, bankSize, (int)i);
        AudioSfxEntry sample;
        if (entry < 0 || audioSfxEntry(bank, bankSize, (uint32_t)entry, &sample) ||
            sample.prog != prog || sample.rate != 44100 || sample.flags != 1 ||
            sample.loopStart >= sample.frames) return -3;
        parsed.layers[i] = (AudioEngineLayer){f[0], f[1], f[2], f[3], f[4], f[5], (int)pitch};
    }
    *out = parsed;
    return 1;
}

int audioSfxFindProgram(const uint8_t *b, size_t n, int prog)
{
    uint32_t c, o, z;
    if (audioParseSfxBank(b, n, &c, &o, &z)) return -1;
    for (uint32_t i = 0; i < c; i++)
        if (rd16(b + AUDIO_HEADER_SIZE + AUDIO_SFX_ENTRY_SIZE * i) == (uint32_t)prog) return (int)i;
    return -1;
}

/* ------------------------------------------------------------------ output policy (audio wiring) */
int audioConfigInt(const char *text, size_t n, const char *key, int dflt)
{
    const char *p = text, *end = text + n;
    int out = dflt;
    if (!text || !key) return dflt;
    while (p < end) {
        const char *ls = p, *le = p, *eq, *ka, *kb, *va, *vb;
        while (le < end && *le != '\n') le++;
        p = le < end ? le + 1 : le;
        for (const char *q = ls; q < le; q++) if (*q == '#') { le = q; break; }
        for (eq = ls; eq < le && *eq != '='; eq++) {}
        if (eq >= le) continue;
        ka = ls; kb = eq; va = eq + 1; vb = le;
        trim(&ka, &kb); trim(&va, &vb);
        if (!keyIs(ka, kb, key)) continue;
        int neg = 0, digits = 0, val = 0;
        if (va < vb && *va == '-') { neg = 1; va++; }
        for (const char *q = va; q < vb; q++) {
            if (*q < '0' || *q > '9') { digits = -1; break; }
            digits++;
            val = val * 10 + (*q - '0');
            if (val > 1000) val = 1000;
        }
        if (digits > 0) out = neg ? -val : val;
    }
    return out;
}

void audioOutputPlan(const AudioSettings *s, int ndspRequested, int compiledMute, int testRun, AudioOutputPlan *p)
{
    p->muteReasons = 0;
    if (!s->enabled || s->masterPercent <= 0) p->muteReasons |= AUDIO_MUTE_CONFIG;
    if (compiledMute) p->muteReasons |= AUDIO_MUTE_COMPILED;
    if (testRun) p->muteReasons |= AUDIO_MUTE_TEST;
    p->master = p->muteReasons ? 0.0f : audioSettingsMaster(s);
    p->sink = ndspRequested ? AUDIO_SINK_NDSP : AUDIO_SINK_NULL;
}

void audioSettingsForBuild(AudioSettings *s, int *ndspRequested, const char *cfg, size_t n, int hwBuild)
{
    audioSettingsDefault(s);
    *ndspRequested = 0;
    if (hwBuild) { s->enabled = 1; s->masterPercent = AUDIO_HW_DEFAULT_MASTER; *ndspRequested = 1; }
    if (cfg && n) {
        audioSettingsParse(s, cfg, n);
        *ndspRequested = audioConfigInt(cfg, n, "ndsp_output", *ndspRequested) ? 1 : 0;
    }
    if (hwBuild) {
        s->enabled = 1;
        if (s->masterPercent <= 0) s->masterPercent = AUDIO_HW_DEFAULT_MASTER;
        *ndspRequested = 1;
    }
}

float audioGateMaster(unsigned muteReasons, int userMute, float v)
{
    if (muteReasons || userMute || !(v > 0.0f)) return 0.0f;
    return v > 1.0f ? 1.0f : v;
}

/* ------------------------------------------------------------------ buffer tap */
void audioTapReset(AudioTap *t)
{
    memset(t, 0, sizeof(*t));
    for (int i = 0; i < AUDIO_TAP_CHANNELS; i++) t->ch[i].hash = AUDIO_FNV_OFFSET;
}

void audioTapFeed(AudioTap *t, int ch, const int16_t *pcm, uint32_t samples)
{
    if (!t || ch < 0 || ch >= AUDIO_TAP_CHANNELS || (!pcm && samples)) return;
    AudioTapChannel *c = &t->ch[ch];
    uint64_t h = c->hash;
    int32_t peak = c->peak;
    for (uint32_t i = 0; i < samples; i++) {
        uint16_t u = (uint16_t)pcm[i];
        h = (h ^ (u & 0xffu)) * AUDIO_FNV_PRIME;
        h = (h ^ (u >> 8)) * AUDIO_FNV_PRIME;
        int32_t a = pcm[i] < 0 ? -(int32_t)pcm[i] : pcm[i];
        if (a > peak) peak = a;
    }
    c->hash = h; c->peak = peak; c->samples += samples; c->buffers++;
}

static uint64_t fnvWord(uint64_t h, uint64_t v)
{
    for (int i = 0; i < 8; i++) h = (h ^ ((v >> (8 * i)) & 0xffu)) * AUDIO_FNV_PRIME;
    return h;
}

uint64_t audioTapDigest(const AudioTap *t)
{
    uint64_t h = AUDIO_FNV_OFFSET;
    /* Preserve historic digests for runs without cues on the added channels. */
    int channels = AUDIO_TAP_CHANNELS;
    while (channels > 11 && !t->ch[channels - 1].buffers) --channels;
    for (int i = 0; i < channels; i++) {
        h = fnvWord(h, t->ch[i].buffers); h = fnvWord(h, t->ch[i].samples); h = fnvWord(h, t->ch[i].hash);
    }
    return h;
}

/* ------------------------------------------------------------------ console policy helpers */
int audioTapWanted(int hwBuild, int testRun, int cfgTap) { return !hwBuild || testRun || cfgTap; }

void audioReaderPlan(int mainPriority, int newModel, AudioReaderPlan *p)
{
    p->priority = mainPriority >= 0x18 && mainPriority <= 0x3f ? mainPriority : 0x30;
    p->core = newModel ? AUDIO_READER_NEW_CORE : AUDIO_READER_DEFAULT_CORE;
    p->stack = AUDIO_READER_STACK;
}

int audioFlushShouldRetry(int consecutiveFailures) { return consecutiveFailures > 0 && consecutiveFailures < AUDIO_FLUSH_RETRY_FRAMES; }

/* ------------------------------------------------------------------ engine linkage */
#define AUDIO_IDLE_RPM 800.0f   /* the drivetrain idle floor, vehicle_drivetrain.c VD_IDLE_RPM (0x8c0e015c) */

static int audioFinite(float v) { return v == v && v - v == 0.0f; }

void audioEngineInputFromCar(float rpm, float throttle, float maxRevs, int soundPitch, AudioEngineInput *o)
{
    /* SoundPitch (r2-sfx, MSR.BIN 0x8c01ff28 / 0x8c027aac): a signed offset in 1/256 frequency-ratio units, added unscaled
     * to the pitch of every engine layer voice (0x100 = unity). The six-layer mixer takes pitchTrimQ8. */
    int sp = soundPitch < -128 ? -128 : soundPitch > 255 ? 255 : soundPitch;
    o->idleRpm = AUDIO_IDLE_RPM;
    o->maxRpm = audioFinite(maxRevs) && maxRevs > AUDIO_IDLE_RPM + 100.0f ? maxRevs : 7000.0f;
    o->rpm = audioFinite(rpm) ? (rpm < 0.0f ? 0.0f : rpm > o->maxRpm * 1.5f ? o->maxRpm * 1.5f : rpm) : AUDIO_IDLE_RPM;
    o->throttle = audioFinite(throttle) ? (throttle < 0.0f ? 0.0f : throttle > 1.0f ? 1.0f : throttle) : 0.0f;
    o->pitchTrimQ8 = sp;
}

/* ------------------------------------------------------------------ level law and headroom (see audio_codec.h) */
unsigned audioSliderByte(unsigned setting)
{
    if (setting > AUDIO_SETTING_MAX) setting = AUDIO_SETTING_MAX;
    return setting * 10u * 255u / 100u;
}

unsigned audioLevelByte(unsigned v, unsigned master, unsigned category)
{
    if (v > 255u) v = 255u;
    if (master > 255u) master = 255u;
    if (category > 255u) category = 255u;
    return master * category * v / 65025u;
}

float audioLevelGain(unsigned byte)
{
    static float table[256];
    static int built;
    if (!built) {
        for (unsigned b = 1; b < 256; b++)
            table[b] = (float)pow((double)((b >> 1) * 2 + 1) / 255.0, AUDIO_LEVEL_EXPONENT);
        built = 1;
    }
    return table[byte > 255u ? 255u : byte];
}

float audioHeadroomStep(float k, float sum, float ticks)
{
    float target = AUDIO_MIX_K0;
    if (sum * AUDIO_MIX_K0 > AUDIO_MIX_CEILING) target = AUDIO_MIX_CEILING / sum;
    if (!(k > 0.0f) || target <= k) return target;
    if (!(ticks > 0.0f)) return k;
    float up = k * powf(10.0f, AUDIO_MIX_RISE_DB * ticks / 20.0f);
    return up < target ? up : target;
}

/* ------------------------------------------------------------------ tyre skid cue (see audio_codec.h) */
unsigned audioRand15(uint32_t *state)
{
    *state = *state * 0x41c64e6du + 0x3039u;
    return (*state >> 16) & 0x7fffu;
}

int audioSurfaceMode(const int16_t surfaces[4])
{
    int sum = surfaces[0] + surfaces[1] + surfaces[2] + surfaces[3];
    if (!sum) return 0;
    return surfaces[0] == 2 || surfaces[1] == 2 || surfaces[2] == 2 || surfaces[3] == 2 ? 2 : 1;
}

void audioTyreReset(AudioTyre *t)
{
    t->counter = 0;
    t->program = 0;
    t->life = 0;
}

void audioTyreStep(AudioTyre *t, float slip, float speed, int surfaceMode, int paused, AudioTyreStep *out)
{
    *out = (AudioTyreStep){0, 0, 0, -1, -1};
    if (slip > 4.0f) slip = 4.0f;
    if (!(slip > 0.5f) || !(speed > 0.1f) || paused) {
        out->off = t->program;
        audioTyreReset(t);
        return;
    }
    t->counter++;
    unsigned r = audioRand15(&t->rng);
    if (t->counter % 13u == r % 13u) t->jitter = audioRand15(&t->rng) & 31u;
    int v = (int)((slip - 0.5f) * 40.0f + 60.0f) - (int)t->jitter;
    v = v < 0 ? 0 : v > 255 ? 255 : v;
    if (!t->program) {
        if (surfaceMode != 1) t->program = AUDIO_TYRE_LOOP_PROGRAM;
        else if (t->counter == 1u) t->program = AUDIO_TYRE_SHOT_PROGRAM;
        if (t->program) {
            out->key = t->program;
            out->volume = 0;                  /* audible from the next tick */
            t->basePitch = t->pitch = 246u + audioRand15(&t->rng) % 40u;
            out->pitch = (int)t->pitch;
            t->life = t->program == AUDIO_TYRE_SHOT_PROGRAM ? AUDIO_TYRE_SHOT_LIFE : 0u;
        }
    } else {
        r = audioRand15(&t->rng);
        if (t->counter % 5u == r % 5u) {
            t->pitch = t->basePitch - 10u + audioRand15(&t->rng) % 20u;
            out->pitch = (int)t->pitch;
        }
        out->volume = v;
    }
    /* the sound system's update after the game's: 0x8c087800..0x8c087834 */
    if (t->life && --t->life == 1u) {
        t->life = 0;
        t->program = 0;
        out->freed = 1;
    }
}

float audioTyreReleaseDb(unsigned pitch)
{
    return AUDIO_RELEASE_END_DB * 1000.0f / ((pitch < 256u ? 790.0f : 920.0f) * 30.0f);
}

const char *audioWeatherBank(unsigned rain) { return rain >= 2 ? "audio/sfx/RAIN.mss" : NULL; }

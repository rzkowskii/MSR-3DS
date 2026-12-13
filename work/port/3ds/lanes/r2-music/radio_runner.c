/* r2-music: radio runner port.  See radio_runner.h.  Addresses in comments are MSR.BIN (Dreamcast USA Rev A, base 0x8c010000). */
#include "radio_runner.h"
#include "radio_data.h"
#include <string.h>

static int gv(uint32_t idx) { return idx < RADIO_GTAB_N; }
/* index -1 reads the 8 bytes in front of the table in MSR.BIN (secs 0xffff); retail code does this after a failed script pick */
int radio_gtab_secs(uint32_t idx) { return gv(idx) ? k_radio_gtab[idx].secs : idx == RADIO_NO_IDX ? 65535 : 0; }
int radio_gtab_part(uint32_t idx) { return gv(idx) ? k_radio_gtab[idx].part : 0; }
int radio_gtab_id(uint32_t idx) { return gv(idx) ? k_radio_gtab[idx].id : 0; }
int32_t radio_vol(unsigned level) { return k_radio_voltab[level & 255]; }
const char *radio_station_name(int city, int stn) { return k_radio_stn[city * 3 + stn].name; }

#define RAND(e) ((e)->rand15((e)->user))
#define BASES(r) (r)->base

static RadioRec *rec_of(Radio *r) { return &r->rec[r->city][r->stn]; }
static RadioSong *song_of(Radio *r) { return &rec_of(r)->song[r->song]; }

/* FUN_8c098888(master*fade): unsigned division by 255 -> volume table index */
static void vol_set(Radio *r, const RadioEnv *e, int ch)
{
    unsigned f = ch == RADIO_CH_A ? r->fadeA : r->fadeB;
    e->setvol(e->user, ch, radio_vol((unsigned)r->master * f / 255u));
}

/* FUN_8c0cf254 */
static void reset_hist(Radio *r) { memset(r->sel, 0xff, 5); memset(r->cursor, 0xff, 5); }

/* FUN_8c0cf282: slot picker; first use per slot seeds (minute&1, second%3) from the RTC */
static int pick(Radio *r, const RadioEnv *e, unsigned p)
{
    int mn, sc, v;
    p &= 0xff;
    if (r->sel[p] == 0xff) {
        e->clock_ms(e->user, &mn, &sc);
        r->sel[p] = (uint8_t)(mn & 1);
        r->cursor[p] = (uint8_t)(sc % 3);
    }
    v = r->perm[r->sel[p]][r->cursor[p]];
    if ((int8_t)r->cursor[p] < 2) r->cursor[p]++; else r->cursor[p] = 0;
    return v;
}

/* FUN_8c0cf10c: London script chooser; returns a global index or -1 */
static uint32_t script_next(Radio *r, RadioRec *rc)
{
    unsigned n = rc->n_el, tries = 0;
    RadioEl *el;
    RadioItem *it;
    if (n == 0) return RADIO_NO_IDX;
    el = &rc->el[rc->cur_el];
    if (el->n == 0) return RADIO_NO_IDX;
    it = &el->item[el->cur];
    rc->cur_el = (rc->cur_el + 1) % n;
    el->cur = (uint16_t)((el->cur + 1) % el->n);
    {
        uint32_t skip = r->f547 ? 1u : 2u;
        if (it->flag == skip) {
            do {
                el = &rc->el[rc->cur_el];
                it = &el->item[el->cur];
                rc->cur_el = (rc->cur_el + 1) % n;
                el->cur = (uint16_t)((el->cur + 1) % el->n);
                tries++;
                if (it->flag != skip) break;
            } while (tries < n);
        }
    }
    if (tries == n) return RADIO_NO_IDX;
    return it->idx;
}

/* FUN_8c0ceef4: choose the next clip for state r->st; sets r->cur, r->duck; out = (id, part) of the clip */
static void choose(Radio *r, const RadioEnv *e, int *id, int *part)
{
    RadioRec *rc = rec_of(r);
    switch (r->st) {
    case 0:
        r->duck = 0;
        if ((RAND(e) & 1) == 0) r->cur = rc->voice[RAND(e) % 3];
        else r->cur = rc->voice[3 + (RAND(e) & 1)];
        break;
    case 1: r->duck = 0; r->cur = rc->voice[5 + pick(r, e, 0)]; break;
    case 2:
        r->duck = 0;
        if (r->tgl559 == 0) { r->cur = rc->voice[8 + r->tgl55a]; r->tgl55a = (uint8_t)(1 - r->tgl55a); }
        else r->cur = rc->voice[10 + r->f547 * 2 + r->f548];
        r->tgl559 = (uint8_t)(1 - r->tgl559);
        break;
    case 3: r->duck = 0; r->cur = script_next(r, rc); break;
    case 4: r->duck = 0x78; r->cur = rc->song[r->song].tri[r->cue].voice; break;
    case 5: r->duck = 0x78; r->cur = rc->song[r->song].music; break;
    default: break;
    }
    if (r->cur == RADIO_NO_IDX) { *id = 0; *part = 0; }
    else { *id = radio_gtab_id(r->cur); *part = radio_gtab_part(r->cur); }
}

static int32_t secs_of(Radio *r, const RadioEnv *e, int ch)
{
    int32_t s, rate;
    (void)r;
    e->pos(e->user, ch, &s, &rate);
    return rate == 0 ? 0 : s / rate;
}
static int idle(const RadioEnv *e, int ch) { int s = e->status(e->user, ch); return s == 5 || s == 0; }
static int dur(const Radio *r) { return radio_gtab_secs(r->cur); }

/* FUN_8c0ced64: fade A up */
static void a_up(Radio *r, const RadioEnv *e) { if (r->fadeA < 0xfb) { r->fadeA = (uint8_t)(r->fadeA + 5); vol_set(r, e, RADIO_CH_A); } }
/* FUN_8c0cedb8 */
static void a_up_if_b_idle(Radio *r, const RadioEnv *e) { if (idle(e, RADIO_CH_B)) a_up(r, e); }
/* FUN_8c0cecb8: song/voice sequence finished */
static void next_seq(Radio *r, const RadioEnv *e)
{
    if ((r->mode == 1 && r->nsongs == 3) || (r->mode == 2 && r->nsongs != 0)) {
        r->stn = r->stn < 2 ? r->stn + 1 : 0;
        r->active = 0;
    } else {
        int mn, sc; (void)mn; (void)sc;
        r->song = (uint32_t)pick(r, e, 2) & 0xff;
        r->tmpl = (uint8_t)(RAND(e) % 14);
        r->tcur = 0;
        r->cue = (uint16_t)(RAND(e) % 3);
        r->st = k_radio_tmpl[r->tmpl][r->tcur];
    }
}
/* FUN_8c0cee04 */
static void a_down_or_next(Radio *r, const RadioEnv *e)
{
    if (r->duck + 4u < r->fadeA) { r->fadeA = (uint8_t)(r->fadeA - 5); vol_set(r, e, RADIO_CH_A); }
    else next_seq(r, e);
}
/* FUN_8c0cee5e */
static void a_down_or_st4(Radio *r, const RadioEnv *e)
{
    if (r->duck + 4u < r->fadeA) { r->fadeA = (uint8_t)(r->fadeA - 5); vol_set(r, e, RADIO_CH_A); }
    else {
        int id, part;
        r->st = 4;
        choose(r, e, &id, &part);
        e->start(e->user, RADIO_CH_B, part, id);
    }
}

/* shared tail of the "start the song on A" paths: fadeA already set */
static void start_song_a(Radio *r, const RadioEnv *e)
{
    int id, part;
    r->st = 5;
    vol_set(r, e, RADIO_CH_A);
    choose(r, e, &id, &part);
    e->start(e->user, RADIO_CH_A, part, id);
    r->nsongs++;
}

/* FUN_8c0ce840: advance through the cue template (states 0..3, 6).  The retail code recurses after a failed pick (cur == -1) and
 * then runs the fade block a second time on the way out; this port keeps that. */
static void advance(Radio *r, const RadioEnv *e)
{
    RadioSong *sg = song_of(r);
    uint8_t next = k_radio_tmpl[r->tmpl][r->tcur];
    int id, part;
    if (next == 4 && sg->tri[r->cue].mode == 1) {
        if (!idle(e, RADIO_CH_B)) return;
        r->fadeA = 0xff;
        start_song_a(r, e);
        return;
    }
    if (next == 4 && sg->tri[r->cue].mode == 2) {
        if (r->st == 6) {
            if (!idle(e, RADIO_CH_A)) return;
            r->fadeA = 0xff;
            start_song_a(r, e);
            return;
        } else {
            int32_t p = secs_of(r, e, RADIO_CH_B);
            int d = dur(r);
            int thr = sg->t10 < d ? d - sg->t10 : 0;
            if ((uint16_t)p < (unsigned)thr) return;
            r->fadeA = sg->t10 == 0 ? 0xff : 0x78;
            start_song_a(r, e);
            return;
        }
    }
    if (r->st == 6) {
        int32_t p = secs_of(r, e, RADIO_CH_A);
        if ((uint16_t)p < (unsigned)(dur(r) - 1)) goto fades;
        r->st = next;
        choose(r, e, &id, &part);
        if (r->cur != RADIO_NO_IDX) {
            e->start(e->user, RADIO_CH_B, part, id);
            r->fadeB = 0;
            vol_set(r, e, RADIO_CH_B);
            r->tcur++;
            goto fades;
        }
    } else {
        if (!idle(e, RADIO_CH_B)) goto fades;
        r->st = next;
        choose(r, e, &id, &part);
        if (r->cur != RADIO_NO_IDX) {
            e->start(e->user, RADIO_CH_B, part, id);
            r->tcur++;
            goto fades;
        }
    }
    r->tcur++;
    advance(r, e);
fades:
    if (r->duck + 4u < r->fadeA) { r->fadeA = (uint8_t)(r->fadeA - 5); vol_set(r, e, RADIO_CH_A); }
    if (r->fadeB < 0xfb) { r->fadeB = (uint8_t)(r->fadeB + 5); vol_set(r, e, RADIO_CH_B); }
}

void radio_update(Radio *r, const RadioEnv *e)
{
    if (e->snd_state(e->user) != 3) {
        if (r->active) { e->stop(e->user, RADIO_CH_A); e->stop(e->user, RADIO_CH_B); r->active = 0; }
        return;
    }
    if (!r->active) {                                   /* tune in */
        if (r->mode == 2) (void)RAND(e);
        reset_hist(r);
        r->active = 1;
        r->song = (uint32_t)pick(r, e, 2) & 0xff;
        r->nsongs = 0;
        r->tcur = 0;
        r->tmpl = (RAND(e) & 1) == 0 ? 7 : 2;
        r->st = 6;
        r->cue = (uint16_t)(RAND(e) % 3);
        e->stop(e->user, RADIO_CH_A);
        e->stop(e->user, RADIO_CH_B);
        e->setvol(e->user, RADIO_CH_A, radio_vol(r->master));
        if (RAND(e) & 1) { e->start(e->user, RADIO_CH_A, 2, 13); r->cur = r->base[2] + 13; }
        else { e->start(e->user, RADIO_CH_A, 2, 14); r->cur = r->base[2] + 14; }
        return;
    }
    if (r->st == 4) {
        RadioSong *sg = song_of(r);
        RadioTri *t = &sg->tri[r->cue];
        int32_t s, rate;
        int id, part;
        if (t->mode == 0) {
            int32_t p = secs_of(r, e, RADIO_CH_B);
            int d = radio_gtab_secs(r->cur);
            int thr = t->cue < d ? d - t->cue : 0;
            if ((unsigned)thr <= (uint16_t)p) {
                r->fadeA = t->cue == 0 ? 0xff : 0x78;
                start_song_a(r, e);
            }
        } else if (t->mode == 1) {
            e->pos(e->user, RADIO_CH_A, &s, &rate);
            if (s != 0 && idle(e, RADIO_CH_B)) { r->cur = sg->music; r->st = 5; }
        } else if (t->mode == 2) {
            e->pos(e->user, RADIO_CH_A, &s, &rate);
            if (s == 0) {
                r->st = 5;
                r->fadeA = 0xff;
                vol_set(r, e, RADIO_CH_A);
                choose(r, e, &id, &part);
                e->start(e->user, RADIO_CH_A, part, id);
                r->nsongs++;
            } else if (idle(e, RADIO_CH_B)) next_seq(r, e);
        }
        return;
    }
    if (r->st == 5) {
        RadioSong *sg = song_of(r);
        RadioTri *t = &sg->tri[r->cue];
        int32_t p = secs_of(r, e, RADIO_CH_A);
        int d = radio_gtab_secs(r->cur);
        if (t->mode == 0) {
            int thr = sg->t12 < d ? d - sg->t12 : 0;
            if ((unsigned)thr <= (uint16_t)p) { a_down_or_next(r, e); return; }
            a_up_if_b_idle(r, e);
            return;
        }
        if (t->mode == 1) {
            uint16_t u = (uint16_t)p;
            if (d - (int)sg->t12 <= (int)u) { a_down_or_next(r, e); return; }
            if ((unsigned)t->cue + (unsigned)radio_gtab_secs(t->voice) <= u) { a_up(r, e); return; }
            if (u < t->cue) { a_up_if_b_idle(r, e); return; }
        } else if (t->mode == 2) {
            if ((int)((uint16_t)p) < d - (int)t->cue) { a_up_if_b_idle(r, e); return; }
        } else return;
        a_down_or_st4(r, e);
        return;
    }
    advance(r, e);
}

void radio_init(Radio *r, const RadioEnv *e)
{
    memset(r, 0, sizeof *r);
    memcpy(r->base, radioData.bases, sizeof radioData.bases);
    r->master = 0xff; r->fadecur = 0xff; r->fadedir = 0; r->gapinit = 0x1e;
    r->mode = 1; r->st = 0xff;
    r->city = 2;
    r->fadeA = 0xff; r->fadeB = 0xff;
    reset_hist(r);
    r->tgl559 = (uint8_t)(RAND(e) & 1);
    r->tgl55a = (uint8_t)(RAND(e) & 1);
    r->duck = 0x78;
    r->perm[0][0] = 0; r->perm[0][1] = 1; r->perm[0][2] = 2;     /* the builder stores 0 1 2 0 2 1 at R+0x51d */
    r->perm[1][0] = 0; r->perm[1][1] = 2; r->perm[1][2] = 1;
}

void radio_build(Radio *r, const RadioEnv *e)
{
    static const uint8_t el_n[4] = {1, 2, 11, 2};
    static const uint8_t el_first[4] = {9, 10, 12, 23};
    int c, s, k, j;
    for (c = 0; c < 3; c++) for (s = 0; s < 3; s++) {
        RadioRec *rc = &r->rec[c][s];
        memset(rc, 0, sizeof *rc);
        for (k = 0; k < 14; k++) rc->voice[k] = k_radio_stn[c * 3 + s].voice[k];
        for (j = 0; j < 3; j++) {
            rc->song[j].music = k_radio_stn[c * 3 + s].song[j].music;
            for (k = 0; k < 3; k++) {
                rc->song[j].tri[k].voice = k_radio_stn[c * 3 + s].song[j].tri[k].voice;
                rc->song[j].tri[k].mode = k_radio_stn[c * 3 + s].song[j].tri[k].mode;
                rc->song[j].tri[k].cue = k_radio_stn[c * 3 + s].song[j].tri[k].cue;
            }
            rc->song[j].t10 = k_radio_stn[c * 3 + s].song[j].t10;
            rc->song[j].t12 = k_radio_stn[c * 3 + s].song[j].t12;
        }
    }
    for (s = 0; s < 3; s++) {                           /* London scripts: FUN_8c0ce0ac(rec,4) + 4x FUN_8c0ce0f4 */
        RadioRec *rc = &r->rec[1][s];
        rc->n_el = 4;
        rc->cur_el = RAND(e) % 4;
        for (k = 0; k < 4; k++) {
            RadioEl *el = &rc->el[k];
            el->n = el_n[k];
            el->cur = (uint16_t)(RAND(e) % el_n[k]);
            for (j = 0; j < el_n[k]; j++) { el->item[j].idx = r->base[0] + el_first[k] + (unsigned)j; el->item[j].flag = 0; }
        }
    }
}

void radio_tick(Radio *r, const RadioEnv *e)
{
    if (r->on) radio_update(r, e);
    if (r->fadedir == 1) {
        if (r->fadecur < r->master) r->fadecur++;
        else { r->fadecur = r->master; r->fadedir = 0; }
        e->setvol(e->user, RADIO_CH_A, radio_vol(r->fadecur));
        e->setvol(e->user, RADIO_CH_B, radio_vol(r->fadecur));
    } else if (r->fadedir == 2) {
        if (r->fadecur == 0) { r->fadecur = 0; r->fadedir = 0; } else r->fadecur--;
        e->setvol(e->user, RADIO_CH_A, radio_vol(r->fadecur));
        e->setvol(e->user, RADIO_CH_B, radio_vol(r->fadecur));
    }
}

void radio_set_master(Radio *r, const RadioEnv *e, unsigned v)
{
    r->master = (uint8_t)v;
    e->setvol(e->user, RADIO_CH_A, radio_vol(v));
    e->setvol(e->user, RADIO_CH_B, radio_vol(v));
}
void radio_set_city(Radio *r, unsigned c) { r->city = c > 2 ? 2 : c; r->active = 0; }
void radio_set_station(Radio *r, unsigned s) { r->stn = s < 3 ? s : 2; r->active = 0; }
void radio_next_station(Radio *r) { r->stn = r->stn < 2 ? r->stn + 1 : 0; r->active = 0; }
void radio_prev_station(Radio *r) { r->stn = r->stn == 0 ? 2 : r->stn - 1; r->active = 0; }
void radio_set_on(Radio *r, int on) { r->on = on ? 1 : 0; }
void radio_set_flags(Radio *r, int a, int b) { r->f547 = (uint8_t)a; r->f548 = (uint8_t)b; }
void radio_pause(Radio *r, const RadioEnv *e, int paused)
{
    if (r->on) { e->pause(e->user, RADIO_CH_A, paused); e->pause(e->user, RADIO_CH_B, paused); }
    else e->pause(e->user, RADIO_CH_A, paused);
}

void radio_cd_play(Radio *r, const RadioEnv *e, unsigned track)
{
    if (!r->on) {
        uint32_t g = k_radio_playlist[track % 30];
        e->start(e->user, RADIO_CH_A, radio_gtab_part(g), radio_gtab_id(g));
    }
    e->set_snd_state(e->user, 3);
}
void radio_cd_stop(const Radio *r, const RadioEnv *e)
{
    if (r->on) { e->stop(e->user, RADIO_CH_A); }
    e->stop(e->user, r->on ? RADIO_CH_B : RADIO_CH_A);
    e->set_snd_state(e->user, 6);
}
int radio_cd_poll(Radio *r, const RadioEnv *e, int skip_flag)
{
    int32_t s, rate, st;
    int ch;
    for (ch = 0; ch < 2; ch++) {
        e->pos(e->user, ch, &s, &rate);
        if (ch == 0) r->pos24 = rate ? s / rate : 0; else r->pos28 = rate ? s / rate : 0;
    }
    if (r->on) return 0;
    st = e->status(e->user, RADIO_CH_A);
    if (r->cdgap == 0) {
        if (skip_flag == 2 && r->pos24 > 4) r->cdgap = 1;
        else if (e->snd_state(e->user) == 3 && (st == 5 || st == 0)) {
            if (r->gapinit == 0) return 1;
            r->cdgap = r->gapinit;
        }
    } else {
        r->cdgap--;
        if (r->cdgap == 0) return 1;
    }
    return 0;
}

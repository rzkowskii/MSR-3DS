#ifndef RADIO_RUNNER_H
#define RADIO_RUNNER_H
/* r2-music: port of the MSR radio runner (MSR.BIN 0x8c0ce164..0x8c0cf2c8, public API 0x8c0cc006..0x8c0cc36a, tick 0x8c0cbc84,
 * CD mode 0x8c0cbd4e/0x8c0cbf58/0x8c0cbfcc).  Load the station table before running the state machine.  The host supplies a RadioEnv (two music
 * channels A=0 and B=1, a 15-bit LCG, the wall clock).  Global music indices address k_radio_gtab (partition, id, seconds);
 * partitions are 0 london, 1 sanfran, 2 tokyo, 3 voice (StartAfs Partition,ID).  Nothing here makes sound. */
#include <stdint.h>

int radio_load_tables(const char *root);

#define RADIO_CH_A 0
#define RADIO_CH_B 1
#define RADIO_NO_IDX 0xffffffffu
#define RADIO_GTAB_N 249

typedef struct RadioEnv {
    void *user;
    int (*snd_state)(void *u);                              /* _DAT_8c54fe80; the runner only works while it is 3 */
    uint32_t (*rand15)(void *u);                            /* FUN_8c02fc08: s=s*0x41c64e6d+0x3039; (s>>16)&0x7fff */
    void (*clock_ms)(void *u, int *minute, int *second);    /* RTC minute and second (8c4b1b2c, 8c4b1b30) */
    int (*status)(void *u, int ch);                         /* FUN_8c136492: 0/5 idle, 1..4 busy */
    void (*pos)(void *u, int ch, int32_t *samples, int32_t *rate);  /* FUN_8c136496 (samples includes the handle offset) */
    void (*start)(void *u, int ch, int part, int id);       /* FUN_8c136bcc ADXT_StartAfs(partition, id) */
    void (*stop)(void *u, int ch);                          /* FUN_8c136460 */
    void (*setvol)(void *u, int ch, int32_t vol);           /* FUN_8c13662a with a k_radio_voltab entry */
    void (*pause)(void *u, int ch, int on);                 /* FUN_8c1368d8 */
    void (*set_snd_state)(void *u, int v);                  /* writes _DAT_8c54fe80 (CD mode: 3 play, 6 stop) */
} RadioEnv;

typedef struct { uint16_t voice; uint8_t mode, cue; } RadioTri;
typedef struct { uint32_t music; RadioTri tri[3]; uint16_t t10, t12; } RadioSong;     /* 0x14 bytes in retail */
typedef struct { uint32_t idx, flag; } RadioItem;
typedef struct { RadioItem item[11]; uint16_t n, cur; } RadioEl;
typedef struct {
    uint32_t voice[14];             /* rec+0x08.. global indices into the voice partition */
    RadioSong song[3];              /* rec+0x4c */
    RadioEl el[4];                  /* script elements (London only) */
    uint32_t n_el, cur_el;          /* rec+0x44, rec+0x48 */
} RadioRec;

typedef struct Radio {
    uint32_t cdgap;                 /* 8c5aa01c */
    uint8_t master, fadecur, fadedir, gapinit;   /* 020..023 */
    int32_t pos24, pos28;
    uint8_t on, mode, active, st, tmpl, tcur;    /* 02c..031 */
    uint16_t cue;                   /* 032: index of the voice triple used for the current song, 0..2 */
    uint32_t cur;                   /* 06c: current global music index */
    uint32_t city, stn, song;       /* 070 (0 sanfran,1 london,2 tokyo record group), 074, 078 */
    uint8_t nsongs, fadeA, fadeB, f547, f548;    /* 544..548 */
    uint8_t perm[2][3], sel[5], cursor[5], tgl559, tgl55a, duck;   /* 549.. , 55b */
    RadioRec rec[3][3];
    uint32_t base[4];
} Radio;

int radio_gtab_secs(uint32_t idx);
int radio_gtab_part(uint32_t idx);
int radio_gtab_id(uint32_t idx);
int32_t radio_vol(unsigned level);
const char *radio_station_name(int city, int stn);

void radio_init(Radio *r, const RadioEnv *e);            /* FUN_8c0ce164 */
void radio_build(Radio *r, const RadioEnv *e);           /* FUN_8c0cc694 (record tables, script cursors) */
void radio_update(Radio *r, const RadioEnv *e);          /* FUN_8c0ce2b0 */
void radio_tick(Radio *r, const RadioEnv *e);            /* FUN_8c0cbc84: update if radio on, master fade */
void radio_set_master(Radio *r, const RadioEnv *e, unsigned v);   /* FUN_8c0cc086 */
void radio_set_city(Radio *r, unsigned c);               /* FUN_8c0cc242 */
void radio_set_station(Radio *r, unsigned s);            /* FUN_8c0cc2f8 */
void radio_next_station(Radio *r);                       /* FUN_8c0cc318 */
void radio_prev_station(Radio *r);                       /* FUN_8c0cc33a */
void radio_set_on(Radio *r, int on);                     /* FUN_8c0cc36a / FUN_8c0cc360 */
void radio_set_flags(Radio *r, int a, int b);            /* FUN_8c0cc232 */
void radio_pause(Radio *r, const RadioEnv *e, int paused);   /* FUN_8c0cc006 / FUN_8c0cc03e */

/* CD player mode (radio off): the 30-track playlist. */
void radio_cd_play(Radio *r, const RadioEnv *e, unsigned track);   /* FUN_8c0cbf58 */
void radio_cd_stop(const Radio *r, const RadioEnv *e);             /* FUN_8c0cbfcc */
int radio_cd_poll(Radio *r, const RadioEnv *e, int skip_flag);     /* FUN_8c0cbd4e: 1 = advance to the next track */
#endif

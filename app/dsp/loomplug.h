/* SPDX-License-Identifier: MPL-2.0 */
/* LOOM-8's interface for added plugins (.lplug files), engines and effects: everything a plugin and the firmware share.
 * A plugin is built on its own (tools/plugin_pack.py) and runs on any firmware with the same LP_ABI. It
 * calls nothing in the firmware (the maths is inline: fastmath.h) and has no RAM of its own: no writable
 * global or static variables. What it keeps between calls goes in the voice's state and scratch (an engine) or its
 * memory (an effect).
 * Change anything below that a built plugin depends on and LP_ABI must go up. docs: PLUGINS.md */
#ifndef LOOMPLUG_H
#define LOOMPLUG_H
#include <stdint.h>
#include "fastmath.h"

#define LP_ABI 1u
/* in the flash a plugin starts at any LP_ALIGN boundary of the plugins' area with this header (lp_hdr_t), then its
 * code and constants; plugins share sectors. It runs in place, so it is linked for that very place: a .lplug holds
 * one image and the places in it that hold an address of its own (relocs.bin: each a 4-byte word, low byte first, at
 * that offset of the image), which the installer moves to where it puts the plugin */
#define LP_MAGIC 0x32584C4Cu
#define LP_SECTOR 0x1000u             /* the flash's erase */
#define LP_ALIGN 64u
#define LP_HDR 48u
typedef struct {
    uint32_t magic, abi;
    uint32_t id;                      /* the plugin's id (LP_ID_OK: tools/plugin_pack.py, lp_desc_t.id or its name's) */
    uint32_t at;                      /* the flash offset it is linked for (a multiple of LP_ALIGN) */
    uint32_t len, crc;                /* of what follows the header */
    uint32_t desc;                    /* the address of its lp_desc_t */
    uint32_t presets;                 /* where its presets start, from the header's first byte (in len); 0: none */
    uint32_t state;                   /* 0xFFFFFFFF as written; removed and restored by clearing its bits one at a
                                       * time, no erase (plugins.c lp_live): an even count of cleared bits is there */
    char name[12];
} lp_hdr_t;
_Static_assert(sizeof(lp_hdr_t) == LP_HDR, "the header");
/* a plugin's presets (tools/plugin_pack.py writes them from the folder's presets.py, after the code): a byte, how
 * many (1..LP_PRESETS), then each one: its role (a byte, synth.h RL_*), its name (1..11 characters and a 0), a byte,
 * how many runs, and each run a parameter's number (2 bytes, low first: synth.h TP_*, saved in projects by number so
 * they never move), how many values (a byte, 1 or more) and the values, for that parameter and the next ones. Only a
 * track's sound counts (the parameters a factory preset sets); what is not given is the engine's new sound's
 * (sound_default) */
#define LP_PRESETS 8                  /* a plugin's presets at most */
#define LP_SR 44100.0f
#define LP_SUB 16                     /* run() is asked for at most this many samples */
#define LP_STATE_BYTES 272u           /* a voice's state (float aligned) when lp_desc_t.state is 0 */
#define LP_STATE_MAX 3072u            /* the most it may ask for */
#define LP_ID_FIRST 15                /* the engine numbers the added plugins are given, LP_ENGINES places (the FM-1
                                       * gives each its place at the start: the one it would like, if free, else the
                                       * first free). A track keeps its plugin's id in its sound (synth.h tp_lpid), so a
                                       * project or preset finds it at whatever place it has */
#define LP_ENGINES 16                 /* the added engines installed at once: what the flash, the voices' RAM (shared
                                       * out by what is installed) and the CPU (an engine runs only while it plays)
                                       * allow, up to this many places (RAM for each: PLUGINS.md Space) */
#define LP_ID_BITS 28                 /* an id: 28 bits (the sound keeps it in four of its 7-bit bytes) */
#define LP_ID_NONE 64u                /* what a sound holds there with no id (knit's): 0 or this */
#define LP_ID_OK(id) ((id) < (1u << LP_ID_BITS) && (id) != 0u && (id) != LP_ID_NONE)
#define LP_NAME_LEN 12                /* with the closing 0 */
#define LP_INLINE static inline __attribute__((always_inline))

/* a voice, as run() sees it */
typedef struct {
    float freq;                       /* Hz, after glide, bend and vibrato */
    float vel;                        /* 0..1 */
    float knob[4];                    /* the engine page's knobs, 0..1, after LFOs and locks */
    float xknob[4];                   /* the second page's, 0..127 */
    float yknob[4];                   /* the third page's, 0..127 */
    float opt[4];                     /* the SEL list's options, 0..127 (a switch: 0 or 1) */
    float *state;                     /* lp_desc_t.state bytes, zeroed when a voice takes the engine up */
    float *scratch;                   /* 16 floats, zeroed likewise; scratch[0] is set at each note on: 2 when no
                                       * other key of the track is held (the first of a chord or a phrase: an organ's
                                       * single-triggered percussion), else 1 */
    uint32_t *rng;                    /* the voice's random state (lp_rand) */
    int note;                         /* MIDI note */
} lp_voice_t;

/* drawing on the engine's screen, under its name: 240 wide, lp_picture_t.height high, from (0, 0) */
enum { LP_NOW, LP_DIM };              /* colours: the bright one, the dim one */
typedef struct {
    void (*line)(float x0, float y0, float x1, float y1, int color, float width);
    void (*dot)(float x, float y, float radius, int color);
    void (*rect)(int x, int y, int w, int h, int radius, int color);
    void (*curve)(float x, float y, int color, int start);   /* start: a new curve from here */
} lp_gfx_t;
typedef struct {
    uint8_t knob[4], xknob[4];        /* 0..127 */
    float level;                      /* how loud the track is, 0..1 */
    uint32_t frame;                   /* counts up for movement */
    int height;
    uint8_t yknob[4], opt[4];         /* the third page's, the options (as lp_voice_t's) */
    uint8_t page;                     /* the page shown: 0 the engine page (knob), 1 the second (xknob), 2 the third
                                       * (yknob): light what its knobs turn */
} lp_picture_t;

/* how a knob shows its value. Plain, percent and bipolar (64 is 0) hold 0..127. A switch holds 0 (off) or 1 (on), its
 * default too. Names holds the index of one of its names, 0 .. n-1 (at most LP_NAMES_MAX), shown by name: they follow
 * the knob's own name in its string, each ended by a 0, and an empty one ends the list: "wave\0saw\0square\0" (the
 * compiler adds the last 0). Semitones holds 64 - 24 .. 64 + 24, shown as "-24 st" .. "+24 st" (64: 0).
 * run() reads a names knob's index, or a semitones knob's interval, with lp_index() or lp_semitones(): knob[] holds
 * value / 127 for every kind, xknob[], yknob[] and opt[] the value itself */
enum { LP_PLAIN, LP_PERCENT, LP_BIPOLAR, LP_SWITCH, LP_NAMES, LP_SEMITONES };
#define LP_NAMES_MAX 32
#define LP_SEMI_RANGE 24
typedef struct {
    const char *name;                 /* short: what fits under a knob (about 8 letters), then a names knob's names;
                                       * 0: no knob */
    uint8_t def, kind;
} lp_knob_t;
LP_INLINE int lp_index(float knob) { return (int)(knob * 127.0f + 0.5f); }   /* a names knob's index, from knob[] */
LP_INLINE int lp_semitones(float knob) { return (int)(knob * 127.0f + 0.5f) - 64; }   /* a semitones knob's, from knob[] */
/* name i of a names knob's string (as lp_knob_t.name holds it), 0 past the last; and how many there are */
LP_INLINE const char *lp_name_at(const char *s, int i)
{
    if (!s)
        return 0;
    while (*s)                        /* (to the knob's own name's end) */
        s++;
    for (int k = 0; k < LP_NAMES_MAX && *++s; k++) {   /* (each name from its first letter; an empty one ends them) */
        if (k == i)
            return s;
        while (*s)
            s++;
    }
    return 0;
}
LP_INLINE int lp_names_count(const char *s)
{
    int n = 0;
    while (lp_name_at(s, n))
        n++;
    return n;
}

#define LP_ABOUT_LEN 32               /* a plugin's description (.about), with the closing 0 */
/* what a plugin is. abi, engine, id and name must stay first (tools/plugin_pack.py reads them) */
typedef struct lp_desc {
    uint32_t abi;                     /* LP_ABI */
    uint32_t engine;                  /* the engine number it would like (15..30), 0: any. Two plugins may ask for one:
                                       * the second goes to another */
    uint32_t id;                      /* 0: its name's (tools/plugin_pack.py, a CRC of it). Projects and presets find
                                       * the plugin by it: keep it (and so its name, when 0) once people use it. Give
                                       * one to rename the plugin (the old name's: plugin_pack.py --id prints it) */
    char name[LP_NAME_LEN];
    const char *page;                 /* the second page's name; 0: no second page */
    lp_knob_t knob[4], xknob[4];
    uint8_t stereo;                   /* run() writes r too */
    uint8_t glide;                    /* bit i: knob i moves smoothly (about 10 ms) rather than in steps */
    uint8_t cost;                     /* a voice's share of the CPU when cost_of is 0: a plain one is 4 */
    /* write n <= LP_SUB samples, about -1..1, to l (and r if stereo); the firmware adds the envelopes,
     * filter and effects. Return 0 when the voice has died away. Runs in the audio path: keep it quick,
     * no buffer over 128 bytes on the stack */
    int (*run)(const lp_voice_t *v, float *l, float *r, int n);
    int (*cost_of)(const float *scratch);   /* optional: cost as it is now */
    void (*picture)(const lp_gfx_t *g, const lp_picture_t *p);   /* optional */
    /* a voice's state, in bytes (up to LP_STATE_MAX); 0: LP_STATE_BYTES. Its voices play from slots of that size (the
     * firmware gives each plugin its own when there is RAM for them, else it shares another engine's) */
    uint16_t state;
    const char *page3;                /* a third page (after the second), its name; 0: none */
    lp_knob_t yknob[4];               /* its knobs */
    lp_knob_t opt[4];                 /* options in the SEL list of the sound's pages, under "more knobs": a switch
                                       * (LP_SWITCH) or an amount; no name, none */
    char about[LP_ABOUT_LEN];         /* what it is, for the plugins page ("a grand piano, modelled"); "": none */
} lp_desc_t;
#if UINTPTR_MAX == 0xFFFFFFFFu
#include <stddef.h>
_Static_assert(offsetof(lp_desc_t, engine) == 4, "lp_desc_t.engine where app/plugins.c reads it");
_Static_assert(offsetof(lp_desc_t, state) == 108 && offsetof(lp_desc_t, about) == 180,
               "lp_desc_t.state and .about where tools/plugin_pack.py reads them");
#endif

LP_INLINE uint32_t lp_rand(uint32_t *s)
{
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

/* ---- an effect plugin: an lp_fx_desc_t where an engine's lp_desc_t would be (its second word LP_FX) ----
 * It runs in any effect slot: a track's two (after its sound, before its fader), a send's (FX 1, FX 2: its return)
 * and the master's. It takes the slot's sound in l and r (a send's is mono: the same in both) and leaves its effect
 * there, wet alone: the firmware mixes
 * it with the dry by the slot's mix (a send's return is wet). A slot keeps the plugin's id in its four extras, so an
 * effect plugin has its three knobs and no extras */
#define LP_FX 0x5846u                 /* lp_desc_t.engine's word in an effect's description ("FX") */
#define LP_EFFECTS 16                 /* the added effects installed at once (places, as LP_ENGINES) */
#define LP_FX_SUB 32                  /* its run() is asked for at most this many frames */
#define LP_FX_MEM_MAX 65536u          /* the most memory it may ask for, bytes */
enum { LP_DIRT = 1, LP_COLOR, LP_MOVEMENT, LP_SPACE };   /* the effects list's groups, where it is shown */
#define LP_FX_ABOUT_LEN LP_ABOUT_LEN  /* an effect's description, with the closing 0 */
typedef struct {
    float knob[3];                    /* its knobs, 0..1 (after the track's LFO) */
    float bpm;                        /* the tempo */
    void *mem;                        /* lp_fx_desc_t.mem bytes (float aligned), zeroed when a slot takes it up: all it
                                       * keeps (lines, filters, phases) */
} lp_fx_t;
typedef struct lp_fx_desc {
    uint32_t abi;                     /* LP_ABI */
    uint32_t kind;                    /* LP_FX */
    uint32_t id;                      /* as an engine's (lp_desc_t.id) */
    char name[LP_NAME_LEN];
    lp_knob_t knob[3];                /* its knobs: name, default, how it shows (LP_PLAIN, LP_PERCENT, LP_BIPOLAR,
                                       * LP_NAMES) */
    uint8_t group;                    /* LP_DIRT .. LP_SPACE */
    uint8_t mix;                      /* its mix's default on a track's or the master's slot, 0..127 */
    uint8_t tail;                     /* 1: it rings on after its input stops (a delay, a reverb): a track's slot runs
                                       * while run() returns 1 */
    uint32_t mem;                     /* its memory, bytes (up to LP_FX_MEM_MAX), from the effects' pool: with too
                                       * little free the slot is silent */
    /* n <= LP_FX_SUB frames of l and r (about -1..1), in place: its wet sound. Return 1 while it still sounds without
     * input (its tail), else 0. Runs in the audio path: keep it quick, no buffer over 128 bytes on the stack */
    int (*run)(const lp_fx_t *f, float *l, float *r, int n);
    char about[LP_FX_ABOUT_LEN];      /* what it does, shown under its name ("a simple, light reverb"); "": "an added
                                       * effect" */
} lp_fx_desc_t;
#if UINTPTR_MAX == 0xFFFFFFFFu
_Static_assert(offsetof(lp_fx_desc_t, kind) == offsetof(lp_desc_t, engine), "an effect's kind where an engine's is");
_Static_assert(offsetof(lp_fx_desc_t, mem) == 52 && offsetof(lp_fx_desc_t, run) == 56 &&
               offsetof(lp_fx_desc_t, about) == 60,
               "lp_fx_desc_t where tools/plugin_pack.py reads it");
#endif

/* a plugin's source defines its lp_desc_t (or lp_fx_desc_t) as LP_SYMBOL (a host test that builds one in renames it) */
#ifndef LP_SYMBOL
#define LP_SYMBOL lp_plugin
#endif
#endif

#ifndef PLATFORM_DOS_SB_H
#define PLATFORM_DOS_SB_H

#include <go32.h>
#include <stdint.h>
#include <time.h>

#include <kek_audio.h>

/* Sound Blaster output for the DOS platform layer: an auto-init DMA ring
   that the main loop tops up once a frame, from kek_audio_mix(). Not part of
   kek (and not in the demo's DOS layer, which has no audio): a copy of it
   goes with the rest of platform/dos/.

   The card decides the format, not the settings: an SB16 (DSP 4.x) plays
   16-bit signed stereo through its 16-bit DMA channel, an SB Pro or SB 2.0
   (DSP 2.01 to 3.x) 8-bit unsigned mono through its 8-bit one. Only the
   sample rate (11025 or 22050) comes from KEK_AudioSettings. The caller
   forces the card's bits and channels onto the mixer with dos_sb_format()
   after every settings change, because kek_set_audio_settings() configures
   the mixer with the engine's own.

   The interrupt handler does the DSP acknowledge and the PIC end-of-
   interrupt and nothing else; all mixing is in dos_sb_pump(). The play
   position is read back from the 8237's current-count register rather than
   counted in interrupts, so the block size does not limit how close to the
   play cursor the ring may be filled.

   Every failure (no card, a DSP older than 2.01, no memory, a bad BLASTER
   string) leaves the game silent and running: dos_sb_init() and
   dos_sb_start() return 0 and the other calls do nothing. */

/* The BLASTER environment variable's fields: "A220 I5 D1 H5 T6". */
typedef struct DosBlaster {
    unsigned base; /* A: I/O base, hex */
    int irq;       /* I: decimal */
    int dma8;      /* D: 8-bit DMA channel */
    int dma16;     /* H: 16-bit DMA channel */
    int type;      /* T: card type; informational, the DSP version decides */
} DosBlaster;

/* Reads text over the fields already in *out (the caller sets the defaults):
   letters in either case, hex for A, decimal for the rest, unknown tokens
   and malformed numbers ignored. Returns how many fields it set. */
int dos_sb_parse_blaster(const char* text, DosBlaster* out);

typedef struct DosSb {
    DosBlaster cfg;
    int dsp_major;
    int dsp_minor;
    int present;       /* a DSP answered and the configuration can drive it */
    int sb16;          /* 16-bit stereo through H; otherwise 8-bit mono through D */
    int running;
    uint16_t rate;
    int dma_channel;
    int dma16;         /* the channel is one of the second controller's */
    int dos_selector;  /* the conventional-memory block, 2x the ring */
    unsigned long ring_phys;
    unsigned ring_size;  /* bytes, a power of two */
    unsigned frame_bytes;
    unsigned write_pos;  /* bytes into the ring */
    unsigned guard;      /* bytes kept between the play cursor and anything written */
    unsigned peak_ms;    /* the longest recent frame, decayed */
    uclock_t last_pump;
    int irq_hooked;
    int irq_vector;
    unsigned char irq_old_mask;
    unsigned char irq_old_cascade_mask;
} DosSb;

/* Chooses the configuration (cfg_blaster if it is not empty, else the BLASTER
   environment variable, else A220 I5 D1 H5), resets the DSP and reads its
   version. Starts no audio. Returns 1 if there is a card to play on. */
int dos_sb_init(DosSb* sb, const char* cfg_blaster);

/* The format the card plays, to force onto the mixer's settings. */
void dos_sb_format(const DosSb* sb, uint8_t* bits, uint8_t* channels);

/* Starts auto-init playback at 11025 or 22050 Hz: allocates the ring, hooks
   the IRQ, programs the DMA channel and the DSP. A running card is stopped
   first. Returns 0, leaving the card idle, on any failure. */
int dos_sb_start(DosSb* sb, uint16_t sample_rate);

/* Stops the DSP and the DMA channel, restores the IRQ vector and the PIC
   mask, frees the ring, and leaves the speaker off. Safe to call any time,
   any number of times, from an atexit handler. */
void dos_sb_stop(DosSb* sb);

/* Once a frame: fills the ring from just past what has been written up to a
   lead ahead of the play cursor, at least two frames at target_fps and more
   if frames have been running longer than that. */
void dos_sb_pump(DosSb* sb, KEK_Audio* audio, unsigned target_fps);

#endif // PLATFORM_DOS_SB_H

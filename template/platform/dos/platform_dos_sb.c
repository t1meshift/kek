/* Sound Blaster auto-init DMA output for the DOS platform layer. Not part of
   kek: see platform_dos_sb.h. Protected-mode IRQ handler installed the way
   platform_dos_keyboard.c does it. */
#include "platform_dos_sb.h"

#include <dpmi.h>
#include <pc.h>
#include <stdlib.h>
#include <string.h>
#include <sys/nearptr.h>

#define DOS_SB_DEFAULT_BASE 0x220u
#define DOS_SB_DEFAULT_IRQ 5
#define DOS_SB_DEFAULT_DMA8 1
#define DOS_SB_DEFAULT_DMA16 5

/* The ring holds about a quarter second; how much of it is kept full is the
   lead, at most half of it (see dos_sb_pump). */
#define DOS_SB_RING_MS 250u
#define DOS_SB_GUARD_MS 6u

/* What the interrupt handler touches, and nothing else: a page fault while
   servicing a hardware interrupt is a hang, not an error, so dos_sb_start()
   locks exactly these. */
static volatile unsigned short dos_sb_ack_port_ = 0;
static volatile unsigned char dos_sb_irq_slave_ = 0;

static _go32_dpmi_seginfo dos_sb_old_handler_;
static _go32_dpmi_seginfo dos_sb_new_handler_;

/* DSP and PIC ack only. The mixing happens in the main loop: C99 mixer code
   in an interrupt would need all of its tables and the engine locked and
   would run for as long as a frame's worth of samples. The DSP keeps playing
   without the acknowledge, but its interrupt line then stays raised and the
   PIC would never deliver another. */
static void dos_sb_handler_(void) {
    (void)inportb(dos_sb_ack_port_);
    if (dos_sb_irq_slave_) {
        outportb(0xA0, 0x20);
    }
    outportb(0x20, 0x20);
}

/* ---- BLASTER ---------------------------------------------------------- */

static int dos_sb_hex_digit_(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

/* Reads a number at *p in the given base; 0 if there is no digit. */
static int dos_sb_number_(const char** p, int base, unsigned* out) {
    unsigned v = 0;
    int digits = 0;
    int d;

    while ((d = dos_sb_hex_digit_(**p)) >= 0 && d < base) {
        if (v > 0xFFFFu) {
            return 0;
        }
        v = v * (unsigned)base + (unsigned)d;
        ++digits;
        ++*p;
    }
    *out = v;
    return digits > 0;
}

int dos_sb_parse_blaster(const char* text, DosBlaster* out) {
    int set = 0;
    const char* p = text;

    if (!text || !out) {
        return 0;
    }
    while (*p) {
        char letter;
        unsigned v;

        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (!*p) {
            break;
        }
        letter = *p++;
        if (letter >= 'a' && letter <= 'z') {
            letter = (char)(letter - 'a' + 'A');
        }
        /* An unknown letter, or a known one without a number, skips its token. */
        if (letter == 'A' && dos_sb_number_(&p, 16, &v)) {
            out->base = v;
            ++set;
        } else if (letter == 'I' && dos_sb_number_(&p, 10, &v)) {
            out->irq = (int)v;
            ++set;
        } else if (letter == 'D' && dos_sb_number_(&p, 10, &v)) {
            out->dma8 = (int)v;
            ++set;
        } else if (letter == 'H' && dos_sb_number_(&p, 10, &v)) {
            out->dma16 = (int)v;
            ++set;
        } else if (letter == 'T' && dos_sb_number_(&p, 10, &v)) {
            out->type = (int)v;
            ++set;
        }
        while (*p && *p != ' ' && *p != '\t') {
            ++p;
        }
    }
    return set;
}

/* ---- DSP -------------------------------------------------------------- */

static int dos_sb_dsp_write_(const DosSb* sb, unsigned char v) {
    unsigned i;

    for (i = 0; i < 65536u; ++i) {
        if (!(inportb((unsigned short)(sb->cfg.base + 0xC)) & 0x80u)) {
            outportb((unsigned short)(sb->cfg.base + 0xC), v);
            return 1;
        }
    }
    return 0;
}

static int dos_sb_dsp_read_(const DosSb* sb) {
    unsigned i;

    for (i = 0; i < 65536u; ++i) {
        if (inportb((unsigned short)(sb->cfg.base + 0xE)) & 0x80u) {
            return inportb((unsigned short)(sb->cfg.base + 0xA));
        }
    }
    return -1;
}

/* Reset also stops any running transfer, which is why stop uses it. The wait
   is counted in port reads (about a microsecond each on an ISA bus): the
   card wants 3 us of reset and answers within 100 us. */
static int dos_sb_dsp_reset_(const DosSb* sb) {
    unsigned i;

    outportb((unsigned short)(sb->cfg.base + 0x6), 1);
    for (i = 0; i < 16u; ++i) {
        (void)inportb((unsigned short)(sb->cfg.base + 0x6));
    }
    outportb((unsigned short)(sb->cfg.base + 0x6), 0);
    for (i = 0; i < 20000u; ++i) {
        if (inportb((unsigned short)(sb->cfg.base + 0xE)) & 0x80u) {
            return inportb((unsigned short)(sb->cfg.base + 0xA)) == 0xAA;
        }
    }
    return 0;
}

static int dos_sb_valid_irq_(int irq) {
    return irq == 2 || irq == 3 || irq == 5 || irq == 7 || irq == 9 || irq == 10 || irq == 11
        || irq == 12 || irq == 15;
}

int dos_sb_init(DosSb* sb, const char* cfg_blaster) {
    const char* text = "";
    const char* env;

    memset(sb, 0, sizeof(*sb));
    sb->cfg.base = DOS_SB_DEFAULT_BASE;
    sb->cfg.irq = DOS_SB_DEFAULT_IRQ;
    sb->cfg.dma8 = DOS_SB_DEFAULT_DMA8;
    sb->cfg.dma16 = DOS_SB_DEFAULT_DMA16;
    sb->dos_selector = -1;

    env = getenv("BLASTER");
    if (cfg_blaster && cfg_blaster[0] != '\0') {
        text = cfg_blaster;
    } else if (env) {
        text = env;
    }
    (void)dos_sb_parse_blaster(text, &sb->cfg);

    if (sb->cfg.base < 0x200u || sb->cfg.base > 0x2F0u || (sb->cfg.base & 0xFu) != 0) {
        return 0;
    }
    if (!dos_sb_valid_irq_(sb->cfg.irq)) {
        return 0;
    }
    if (!dos_sb_dsp_reset_(sb)) {
        return 0;
    }
    if (!dos_sb_dsp_write_(sb, 0xE1)) {
        return 0;
    }
    sb->dsp_major = dos_sb_dsp_read_(sb);
    sb->dsp_minor = dos_sb_dsp_read_(sb);
    if (sb->dsp_major < 0 || sb->dsp_minor < 0) {
        return 0;
    }
    /* The version decides the card (T is only what the user believes). DSP
       2.00 has no auto-init at a usable rate; anything under it, none. */
    if (sb->dsp_major >= 4) {
        if (sb->cfg.dma16 < 5 || sb->cfg.dma16 > 7) {
            return 0; /* no 16-bit channel to play on: stay silent, not 8-bit */
        }
        sb->sb16 = 1;
    } else if (sb->dsp_major > 2 || (sb->dsp_major == 2 && sb->dsp_minor >= 1)) {
        if (sb->cfg.dma8 != 0 && sb->cfg.dma8 != 1 && sb->cfg.dma8 != 3) {
            return 0; /* channel 2 is the floppy's */
        }
    } else {
        return 0;
    }
    sb->present = 1;
    return 1;
}

void dos_sb_format(const DosSb* sb, uint8_t* bits, uint8_t* channels) {
    if (sb->sb16) {
        *bits = 16u;
        *channels = 2u;
    } else {
        *bits = 8u;
        *channels = 1u;
    }
}

/* ---- DMA (8237) ------------------------------------------------------- */

typedef struct DosDmaPorts {
    unsigned short addr, count, page, mask, mode, flipflop;
} DosDmaPorts;

static DosDmaPorts dos_sb_dma_ports_(int channel) {
    static const unsigned short PAGE8[4] = { 0x87, 0x83, 0x81, 0x82 };
    static const unsigned short PAGE16[4] = { 0, 0x8B, 0x89, 0x8A };
    DosDmaPorts p;

    if (channel < 4) {
        p.addr = (unsigned short)(channel * 2);
        p.count = (unsigned short)(channel * 2 + 1);
        p.page = PAGE8[channel];
        p.mask = 0x0A;
        p.mode = 0x0B;
        p.flipflop = 0x0C;
    } else {
        int n = channel - 4;
        p.addr = (unsigned short)(0xC0 + 4 * n);
        p.count = (unsigned short)(0xC2 + 4 * n);
        p.page = PAGE16[n];
        p.mask = 0xD4;
        p.mode = 0xD6;
        p.flipflop = 0xD8;
    }
    return p;
}

static void dos_sb_dma_mask_(int channel) {
    DosDmaPorts p = dos_sb_dma_ports_(channel);

    outportb(p.mask, (unsigned char)(4 | (channel & 3)));
}

/* Single mode, auto-init, memory to device: the controller reloads address
   and count at terminal count and the ring repeats until it is masked. The
   16-bit controller counts words and takes a word address inside a 128K
   page, the 8-bit one bytes inside 64K; the page register is the same
   physical address >> 16 either way. */
static void dos_sb_dma_program_(int channel, unsigned long phys, unsigned ring_bytes) {
    DosDmaPorts p = dos_sb_dma_ports_(channel);
    int wide = channel >= 4;
    unsigned long addr = wide ? ((phys >> 1) & 0xFFFFul) : (phys & 0xFFFFul);
    unsigned long count = (wide ? ring_bytes / 2u : ring_bytes) - 1u;

    outportb(p.mask, (unsigned char)(4 | (channel & 3)));
    outportb(p.flipflop, 0);
    outportb(p.mode, (unsigned char)(0x58 | (channel & 3)));
    outportb(p.addr, (unsigned char)(addr & 0xFF));
    outportb(p.addr, (unsigned char)(addr >> 8));
    outportb(p.page, (unsigned char)((phys >> 16) & 0xFF));
    outportb(p.count, (unsigned char)(count & 0xFF));
    outportb(p.count, (unsigned char)(count >> 8));
    outportb(p.mask, (unsigned char)(channel & 3));
}

static unsigned dos_sb_dma_read_count_(const DosDmaPorts* p) {
    unsigned lo, hi;

    outportb(p->flipflop, 0);
    lo = inportb(p->count);
    hi = inportb(p->count);
    return lo | (hi << 8);
}

/* Bytes of the ring the controller has fetched. The count register is read
   in two halves and can carry between them; two reads that agree within a
   few counts are taken as stable. */
static unsigned dos_sb_play_pos_(const DosSb* sb) {
    DosDmaPorts p = dos_sb_dma_ports_(sb->dma_channel);
    unsigned a = dos_sb_dma_read_count_(&p);
    unsigned b = a;
    unsigned units = sb->dma16 ? sb->ring_size / 2u : sb->ring_size;
    int i;

    for (i = 0; i < 8; ++i) {
        unsigned d;
        b = dos_sb_dma_read_count_(&p);
        d = (a - b) & 0xFFFFu;
        if (d <= 64u || d >= 0xFFC0u) {
            break;
        }
        a = b;
    }
    /* The count runs from units-1 down to 0 and then wraps to 0xFFFF for
       the instant before the reload: that is position 0. */
    if (b >= units) {
        return 0;
    }
    return (units - 1u - b) * (sb->dma16 ? 2u : 1u);
}

/* ---- IRQ -------------------------------------------------------------- */

static int dos_sb_irq_vector_(int irq) {
    return irq < 8 ? 8 + irq : 0x70 + (irq - 8);
}

static int dos_sb_hook_irq_(DosSb* sb) {
    union { void (*fn)(void); void* obj; } handler_addr;
    int irq = sb->cfg.irq == 2 ? 9 : sb->cfg.irq; /* IRQ2 is the cascade; AT cards wire it to 9 */
    int slave = irq >= 8;
    unsigned short mask_port = slave ? 0xA1 : 0x21;
    unsigned char bit = (unsigned char)(1u << (irq & 7));

    dos_sb_ack_port_ = (unsigned short)(sb->cfg.base + (sb->sb16 ? 0xF : 0xE));
    dos_sb_irq_slave_ = (unsigned char)slave;
    _go32_dpmi_lock_data((void*)&dos_sb_ack_port_, sizeof(dos_sb_ack_port_));
    _go32_dpmi_lock_data((void*)&dos_sb_irq_slave_, sizeof(dos_sb_irq_slave_));
    handler_addr.fn = dos_sb_handler_;
    _go32_dpmi_lock_code(handler_addr.obj, 4096);

    sb->irq_vector = dos_sb_irq_vector_(irq);
    dos_sb_new_handler_.pm_offset = (int)dos_sb_handler_;
    dos_sb_new_handler_.pm_selector = _go32_my_cs();
    if (_go32_dpmi_allocate_iret_wrapper(&dos_sb_new_handler_) != 0) {
        return 0;
    }
    if (_go32_dpmi_get_protected_mode_interrupt_vector(sb->irq_vector, &dos_sb_old_handler_) != 0
        || _go32_dpmi_set_protected_mode_interrupt_vector(sb->irq_vector, &dos_sb_new_handler_) != 0) {
        _go32_dpmi_free_iret_wrapper(&dos_sb_new_handler_);
        return 0;
    }
    sb->irq_hooked = 1;
    sb->irq_old_mask = (unsigned char)(inportb(mask_port) & bit);
    outportb(mask_port, (unsigned char)(inportb(mask_port) & ~bit));
    if (slave) {
        sb->irq_old_cascade_mask = (unsigned char)(inportb(0x21) & 0x04);
        outportb(0x21, (unsigned char)(inportb(0x21) & ~0x04));
    }
    return 1;
}

static void dos_sb_unhook_irq_(DosSb* sb) {
    int irq = sb->cfg.irq == 2 ? 9 : sb->cfg.irq;
    unsigned short mask_port = irq >= 8 ? 0xA1 : 0x21;
    unsigned char bit = (unsigned char)(1u << (irq & 7));

    if (!sb->irq_hooked) {
        return;
    }
    /* Mask the line first, so nothing arrives while the vector is between
       owners, then put the mask back as it was. */
    outportb(mask_port, (unsigned char)(inportb(mask_port) | bit));
    _go32_dpmi_set_protected_mode_interrupt_vector(sb->irq_vector, &dos_sb_old_handler_);
    _go32_dpmi_free_iret_wrapper(&dos_sb_new_handler_);
    if (!sb->irq_old_mask) {
        outportb(mask_port, (unsigned char)(inportb(mask_port) & ~bit));
    }
    if (irq >= 8 && sb->irq_old_cascade_mask) {
        outportb(0x21, (unsigned char)(inportb(0x21) | 0x04));
    }
    sb->irq_hooked = 0;
}

/* ---- start, stop ------------------------------------------------------ */

static unsigned dos_sb_pow2_at_least_(unsigned v) {
    unsigned p = 1024u;

    while (p < v) {
        p <<= 1;
    }
    return p;
}

static uint8_t* dos_sb_ring_(const DosSb* sb) {
    /* Re-derived on every use: DJGPP documents the near-pointer base as
       something that can change, and the main loop is long-lived. */
    return (uint8_t*)(sb->ring_phys + (unsigned long)__djgpp_conventional_base);
}

static int dos_sb_alloc_ring_(DosSb* sb) {
    unsigned long boundary = sb->dma16 ? 0x20000ul : 0x10000ul;
    unsigned long base, start;
    int seg;
    unsigned paragraphs = (sb->ring_size * 2u + 15u) / 16u;

    if (paragraphs > 0xFFFFu) {
        return 0;
    }
    seg = __dpmi_allocate_dos_memory((int)paragraphs, &sb->dos_selector);
    if (seg < 0) {
        sb->dos_selector = -1;
        return 0;
    }
    /* Twice the ring, so that one of the two places it could go is clear of
       the page boundary the controller's address cannot carry across. */
    base = (unsigned long)seg << 4;
    start = base;
    if ((base % boundary) + sb->ring_size > boundary) {
        start = (base / boundary + 1ul) * boundary;
    }
    sb->ring_phys = start;
    return 1;
}

void dos_sb_stop(DosSb* sb) {
    /* Not present means dos_sb_init() never found a card, or never ran: the
       atexit handler can fire before it (an early return in main), with a
       zeroed DosSb whose selector 0 is not ours to free. */
    if (!sb || !sb->present || (!sb->running && !sb->irq_hooked && sb->dos_selector < 0)) {
        return;
    }
    /* Order matters on a path that may be a crash: the DMA channel first, so
       the controller stops reading memory that is about to go away; then the
       DSP, which reset halts whatever it was doing; then the interrupt. */
    if (sb->running) {
        dos_sb_dma_mask_(sb->dma_channel);
    }
    if (sb->present) {
        if (sb->running) {
            (void)dos_sb_dsp_write_(sb, sb->sb16 ? 0xD5 : 0xD0); /* halt */
            (void)dos_sb_dsp_write_(sb, sb->sb16 ? 0xD9 : 0xDA); /* leave auto-init */
        }
        if (dos_sb_dsp_reset_(sb) && !sb->sb16) {
            (void)dos_sb_dsp_write_(sb, 0xD3); /* speaker off */
        }
        (void)inportb((unsigned short)(sb->cfg.base + 0xE)); /* clear a raised line */
        (void)inportb((unsigned short)(sb->cfg.base + 0xF));
    }
    dos_sb_unhook_irq_(sb);
    if (sb->dos_selector >= 0) {
        __dpmi_free_dos_memory(sb->dos_selector);
        sb->dos_selector = -1;
    }
    sb->running = 0;
    sb->dma_channel = 0;
}

int dos_sb_start(DosSb* sb, uint16_t sample_rate) {
    unsigned frame_bytes;
    unsigned block;
    unsigned bytes_at_rate;
    uint8_t* ring;

    dos_sb_stop(sb);
    if (!sb->present || (sample_rate != 11025u && sample_rate != 22050u)) {
        return 0;
    }
    sb->rate = sample_rate;
    sb->dma16 = sb->sb16;
    sb->dma_channel = sb->sb16 ? sb->cfg.dma16 : sb->cfg.dma8;
    frame_bytes = sb->sb16 ? 4u : 1u;
    sb->frame_bytes = frame_bytes;
    bytes_at_rate = (unsigned)sample_rate * frame_bytes;
    sb->ring_size = dos_sb_pow2_at_least_(bytes_at_rate / 1000u * DOS_SB_RING_MS);
    sb->guard = ((unsigned)sample_rate * DOS_SB_GUARD_MS / 1000u) * frame_bytes;
    sb->write_pos = sb->guard;
    sb->peak_ms = 0;
    sb->last_pump = 0;

    if (!dos_sb_alloc_ring_(sb)) {
        return 0;
    }
    ring = dos_sb_ring_(sb);
    /* Silence is 0x80 for unsigned 8-bit and 0 for signed 16-bit. The ring
       is looped by the controller, so whatever is in it plays. */
    if (sb->sb16) {
        memset(ring, 0, sb->ring_size);
    } else {
        memset(ring, 0x80, sb->ring_size);
    }
    if (!dos_sb_dsp_reset_(sb) || !dos_sb_hook_irq_(sb)) {
        dos_sb_stop(sb);
        return 0;
    }

    block = sb->ring_size / 2u; /* an interrupt every half ring; only the ack matters */
    dos_sb_dma_program_(sb->dma_channel, sb->ring_phys, sb->ring_size);
    sb->running = 1; /* from here stop() must undo the DMA and the DSP */

    if (sb->sb16) {
        unsigned samples = block / 2u - 1u; /* 16-bit samples, both channels counted */
        int ok = dos_sb_dsp_write_(sb, 0x41)
            && dos_sb_dsp_write_(sb, (unsigned char)(sample_rate >> 8))
            && dos_sb_dsp_write_(sb, (unsigned char)(sample_rate & 0xFF))
            && dos_sb_dsp_write_(sb, 0xB6) /* 16-bit, D/A, auto-init, FIFO */
            && dos_sb_dsp_write_(sb, 0x30) /* signed stereo */
            && dos_sb_dsp_write_(sb, (unsigned char)(samples & 0xFF))
            && dos_sb_dsp_write_(sb, (unsigned char)(samples >> 8));
        if (!ok) {
            dos_sb_stop(sb);
            return 0;
        }
    } else {
        /* Time constant 256 - 1e6 / rate: 165 (10989 Hz) and 211 (22222 Hz),
           the nearest the DSP has to 11025 and 22050. */
        unsigned tc = 256u - (1000000u + sample_rate / 2u) / sample_rate;
        unsigned len = block - 1u;
        int ok = dos_sb_dsp_write_(sb, 0xD1) /* speaker on */
            && dos_sb_dsp_write_(sb, 0x40)
            && dos_sb_dsp_write_(sb, (unsigned char)tc)
            && dos_sb_dsp_write_(sb, 0x48) /* block size, for auto-init */
            && dos_sb_dsp_write_(sb, (unsigned char)(len & 0xFF))
            && dos_sb_dsp_write_(sb, (unsigned char)(len >> 8))
            && dos_sb_dsp_write_(sb, 0x1C); /* 8-bit auto-init, to 23 kHz on DSP 2.01+ */
        if (!ok) {
            dos_sb_stop(sb);
            return 0;
        }
    }
    return 1;
}

/* ---- the frame's fill ------------------------------------------------- */

void dos_sb_pump(DosSb* sb, KEK_Audio* audio, unsigned target_fps) {
    uclock_t now;
    unsigned interval_ms = 0;
    unsigned play, ahead, lead, lead_ms, lead_frames, need, first;
    unsigned mask;

    if (!sb || !audio || !sb->running) {
        return;
    }
    mask = sb->ring_size - 1u;
    now = uclock();
    if (sb->last_pump) {
        unsigned long long d = (unsigned long long)(now - sb->last_pump) * 1000ull / UCLOCKS_PER_SEC;
        interval_ms = d > 1000ull ? 1000u : (unsigned)d;
    }
    sb->last_pump = now ? now : 1;
    /* The longest recent frame, decaying: a lead sized for the target rate
       alone repeats the ring on a machine that renders at a third of it. */
    sb->peak_ms = interval_ms >= sb->peak_ms ? interval_ms : (sb->peak_ms * 7u + interval_ms) / 8u;

    play = dos_sb_play_pos_(sb) & ~(sb->frame_bytes - 1u);
    ahead = (sb->write_pos - play) & mask;
    if (ahead > sb->ring_size / 2u) {
        /* The play cursor passed the write position (a frame longer than
           the lead): what lies between them is stale data from the last
           lap, so skip over it instead of filling in behind the cursor. */
        sb->write_pos = (play + sb->guard) & mask;
        ahead = sb->guard;
    }

    lead_ms = target_fps ? 2000u / target_fps : 66u;
    if (sb->peak_ms * 3u / 2u > lead_ms) {
        lead_ms = sb->peak_ms * 3u / 2u;
    }
    lead_frames = (unsigned)sb->rate * lead_ms / 1000u;
    lead = lead_frames * sb->frame_bytes + sb->guard;
    if (lead > sb->ring_size / 2u) {
        lead = sb->ring_size / 2u;
    }
    if (lead <= ahead) {
        return;
    }
    need = (lead - ahead) & ~(sb->frame_bytes - 1u);
    if (need == 0) {
        return;
    }
    /* Mixed straight into the ring, in two pieces where it wraps. */
    first = sb->ring_size - sb->write_pos;
    if (first > need) {
        first = need;
    }
    kek_audio_mix(audio, dos_sb_ring_(sb) + sb->write_pos, first / sb->frame_bytes);
    if (need > first) {
        kek_audio_mix(audio, dos_sb_ring_(sb), (need - first) / sb->frame_bytes);
    }
    sb->write_pos = (sb->write_pos + need) & mask;
}

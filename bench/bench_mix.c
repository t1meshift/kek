/* What kek_audio_mix costs, per output format the platforms ask for.

   Plain C99 over the library, timed like kek_bench_raster: clock() on a
   desktop, uclock() under DJGPP, where DOS's clock() ticks every 55 ms. The
   mixer is fed what a platform feeds it: chunks of rate / 30 frames, one a
   30 fps frame, as the Sound Blaster driver tops up its ring once a frame.
   Four scenarios per format: an idle mixer, four SFX voices kept busy (each
   restarted when it ends), the song alone, and the song with the four
   voices. Each is run for the given seconds of audio, several rounds, and
   the fastest round is reported as milliseconds of a 30 fps frame and the
   share of that frame. The cost is per second of audio, so the share is
   the share of the CPU whatever the game's frame rate.

   Each line also prints a checksum of everything mixed in its last round,
   so a change meant to make the mixer faster and nothing else can be seen
   to leave the output alone. The mixer is integer past the gains, and the
   checksums came out the same from a desktop build and a DJGPP one on a
   486, so a speed-up can be checked on the desktop and timed on the target.

       kek_bench_mix [seconds] --assets DIR

   DIR holds the template's music.kmu and sounds.ksb (template/assets);
   seconds of audio per scenario and round, default 6. Measured on the
   targets in 86Box (22e8d49): music + 4 PCM8 voices at 22050 Hz stereo is
   8.2 ms of a frame on a 486DX2-66, 5.5 on a 486DX4-100. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "kek.h"
#include "kek_asset_memory.h"
#include "kek_audio.h"
#include "kek_file_music.h"
#include "kek_file_sound.h"
#include "kek_music.h"

#define BENCH_ROUNDS 3
#define BENCH_FPS 30u
#define BENCH_VOICES 4

#ifdef __DJGPP__
/* _CRT0_FLAG_LOCK_MEMORY, as in kek_bench_raster: see the line beside it in
   template/platform/dos/main_dos.c. */
int _crt0_startup_flags = 0x1000;

/* <time.h> declares these only outside strict C99, which is how this builds. */
typedef long long uclock_t;
uclock_t uclock(void);
#define BENCH_SECONDS() ((double)uclock() / 1193180.)
#else
#define BENCH_SECONDS() ((double)clock() / (double)CLOCKS_PER_SEC)
#endif

typedef struct BenchFormat {
    uint16_t rate;
    uint8_t channels;
    uint8_t bits;
    const char* name;
} BenchFormat;

/* What the Sound Blaster driver can ask for: an SB16 plays 16-bit stereo,
   an SB Pro or SB 2.0 8-bit mono, at either rate. */
static const BenchFormat BENCH_FORMATS[4] = {
    {22050u, 2u, 16u, "22050 stereo 16 (SB16)"},
    {22050u, 1u, 8u, "22050 mono 8 (SB Pro)"},
    {11025u, 2u, 16u, "11025 stereo 16 (SB16)"},
    {11025u, 1u, 8u, "11025 mono 8 (SB Pro)"},
};

static const char* const BENCH_SFX[BENCH_VOICES] = {"step", "hit", "swing", "pickup"};

static unsigned char memory[KEK_MEMORY_SIZE(320, 200) + (size_t)1024 * 1024];
static KEK_engine e;
static KEK_Audio audio;
static KEK_Song song;
static KEK_SoundBank bank;
/* Two files of the template's: the song is about 103 KB, the bank 15. */
static unsigned char music_file[512 * 1024];
static unsigned char sounds_file[128 * 1024];
static KEK_MemoryAsset assets[2];
static KEK_MemoryAssetProvider provider;
/* One chunk: rate / BENCH_FPS frames of 16-bit stereo at most. */
static uint8_t out[(22050u / BENCH_FPS) * 4u];

/* dir/name into buffer, or 0 if it cannot be read or does not fit. */
static size_t read_file(const char* dir, const char* name, unsigned char* buffer, size_t capacity) {
    char path[512];
    FILE* file;
    size_t size;

    if ((size_t)snprintf(path, sizeof(path), "%s/%s", dir, name) >= sizeof(path)) {
        return 0;
    }
    file = fopen(path, "rb");
    if (!file) {
        return 0;
    }
    size = fread(buffer, 1, capacity, file);
    if (size == capacity || ferror(file)) {
        size = 0;
    }
    (void)fclose(file);
    return size;
}

/* One scenario, one round: seconds of audio in frame-sized chunks. The
   voices are restarted outside the timed call, as a game starts its sounds
   in update, not in the mix. Returns seconds spent in kek_audio_mix. */
static double run(const BenchFormat* f, int music, int voices, unsigned seconds, uint32_t* hash) {
    KEK_AudioSettings s = kek_get_audio_settings(&e);
    KEK_VoiceHandle handles[BENCH_VOICES] = {0, 0, 0, 0};
    uint32_t chunk = f->rate / BENCH_FPS;
    uint32_t chunks = seconds * BENCH_FPS;
    size_t bytes = (size_t)chunk * f->channels * (f->bits / 8u);
    double spent = 0.0;

    s.sample_rate = f->rate;
    s.channels = f->channels;
    s.bits = f->bits;
    s.enabled = 1u;
    s.max_voices = KEK_AUDIO_VOICES_MAX;
    s.sfx_volume = 80u;
    s.music_volume = 70u;
    kek_set_audio_settings(&e, &s);
    kek_audio_stop_all(&audio);
    kek_music_stop(&audio);
    if (music) {
        (void)kek_music_play(&audio, &song, 0u, 1);
    }
    *hash = 2166136261u;
    for (uint32_t c = 0u; c < chunks; ++c) {
        double t0;

        for (int v = 0; v < voices; ++v) {
            if (!kek_audio_is_playing(&audio, handles[v])) {
                handles[v] = kek_audio_play_bank(&audio, &bank, BENCH_SFX[v], 1.f, (v & 1) ? 0.5f : -0.5f, 1.f);
            }
        }
        t0 = BENCH_SECONDS();
        kek_audio_mix(&audio, out, chunk);
        spent += BENCH_SECONDS() - t0;
        for (size_t i = 0u; i < bytes; ++i) {
            *hash = (*hash ^ out[i]) * 16777619u;
        }
    }
    return spent;
}

int main(int argc, char** argv) {
    const char* dir = 0;
    unsigned seconds = 6u;

    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--assets") == 0 && i + 1 < argc) {
            dir = argv[++i];
        } else if (argv[i][0] >= '1' && argv[i][0] <= '9') {
            char* end = 0;
            unsigned long n = strtoul(argv[i], &end, 10);
            if (*end != '\0' || n > 600u) {
                dir = 0;
                break;
            }
            seconds = (unsigned)n;
        } else {
            dir = 0;
            break;
        }
    }
    if (!dir) {
        (void)fprintf(stderr, "usage: %s [seconds] --assets DIR (music.kmu and sounds.ksb)\n", argv[0]);
        return 2;
    }
    if (!kek_init(&e, &(KEK_desc){.width = 320, .height = 200}, memory, sizeof(memory))) {
        (void)fprintf(stderr, "kek_init failed\n");
        return 1;
    }
    assets[0].path = "music.kmu";
    assets[0].bytes = music_file;
    assets[0].size = read_file(dir, "music.kmu", music_file, sizeof(music_file));
    assets[1].path = "sounds.ksb";
    assets[1].bytes = sounds_file;
    assets[1].size = read_file(dir, "sounds.ksb", sounds_file, sizeof(sounds_file));
    kek_asset_memory_init(&provider, assets, 2);
    e.assets = &provider.base;
    kek_audio_init(&audio, NULL);
    kek_audio_attach(&e, &audio);
    if (kek_file_music_load(&e, "music.kmu", &song) != KEK_FILEMUSIC_OK
        || kek_file_sound_load(&e, "sounds.ksb", &bank) != KEK_FILESOUND_OK) {
        (void)fprintf(stderr, "cannot load %s/music.kmu and %s/sounds.ksb\n", dir, dir);
        return 1;
    }

    (void)printf("ms of a 30 fps frame (share of the frame), %u s of audio, best of %d; checksum of the output\n",
                 seconds, BENCH_ROUNDS);
    (void)printf("%-24s %14s %14s %14s %14s\n", "format", "idle", "4 sfx", "music", "music+4 sfx");
    for (int f = 0; f < 4; ++f) {
        static const int scenario[4][2] = {{0, 0}, {0, BENCH_VOICES}, {1, 0}, {1, BENCH_VOICES}};
        uint32_t hashes[4];

        (void)printf("%-24s", BENCH_FORMATS[f].name);
        for (int k = 0; k < 4; ++k) {
            double best = 1e30;
            for (int r = 0; r < BENCH_ROUNDS; ++r) {
                double t = run(&BENCH_FORMATS[f], scenario[k][0], scenario[k][1], seconds, &hashes[k]);
                best = t < best ? t : best;
            }
            {
                double ms = best * 1000.0 / ((double)seconds * BENCH_FPS);
                (void)printf(" %6.2f (%3.0f%%)", ms, ms * BENCH_FPS / 10.0);
            }
        }
        (void)printf("\n%-24s %14.8x %14.8x %14.8x %14.8x\n", "", (unsigned)hashes[0], (unsigned)hashes[1],
                     (unsigned)hashes[2], (unsigned)hashes[3]);
    }
    return 0;
}

#include <math.h>

#include "../tools/gb_board/gb_cry.h"
#include "nx_gameboy.h"
#include "nx_gb_song.h"
#include "nx_gb_songs.h"
#include "nx_platform.h"
#include "nx_settings.h"

/* As loud as the engine's own songs, in percent (as nx_gb_cries.c's). */
#define LEVEL 100
#define BLEND_SECONDS .3f

/* Where the ROM has each: its bank and its number there (pret/pokepinball's
 * constants/song_constants.asm). */
static const struct
{
    uint8_t bank, number;
} kSongs[] = {
    [MUS_GB_FIELD_RED - MUS_GB_FIELD_RED] = {0x0F, 1},
    [MUS_GB_FIELD_BLUE - MUS_GB_FIELD_RED] = {0x10, 1},
    [MUS_GB_CATCH_RED - MUS_GB_FIELD_RED] = {0x0F, 2},
    [MUS_GB_CATCH_BLUE - MUS_GB_FIELD_RED] = {0x10, 2},
    [MUS_GB_MAP_MOVE - MUS_GB_FIELD_RED] = {0x0F, 3},
    [MUS_GB_MEWTWO - MUS_GB_FIELD_RED] = {0x12, 1},
    [MUS_GB_GASTLY - MUS_GB_FIELD_RED] = {0x0F, 5},
    [MUS_GB_HAUNTER - MUS_GB_FIELD_RED] = {0x0F, 6},
    [MUS_GB_GENGAR - MUS_GB_FIELD_RED] = {0x0F, 7},
    [MUS_GB_DIGLETT - MUS_GB_FIELD_RED] = {0x11, 1},
    [MUS_GB_DUGTRIO - MUS_GB_FIELD_RED] = {0x11, 2},
    [MUS_GB_MEOWTH - MUS_GB_FIELD_RED] = {0x12, 4},
    [MUS_GB_SEEL - MUS_GB_FIELD_RED] = {0x11, 3},
    [MUS_GB_TABLE_SELECT - MUS_GB_FIELD_RED] = {0x12, 3},
};

static struct
{
    int song;          /* the one in the machine, 0: none */
    uint32_t starts;   /* the engine's, when it began */
    float in;          /* how far it has come in, 0..1 */
    float gain;        /* the last frame's, to glide from */
    int volume;        /* the player's while it last played */
    bool faded;        /* ended by a fade: silent till a start */
    int failed;        /* one that could not be played: the engine's is heard */
} S;

static const uint8_t *sTestRom;

/* (The player may take the ROM away or bring another: that one is asked for each
 * time. Only a test's, PINBALL_GB_ROM, is kept: it is the table's alone.) */
void NxGbSong_Load(const uint8_t *rom)
{
    sTestRom = NxGameBoy_Rom() == NULL ? rom : NULL;
}

static const uint8_t *Rom(void)
{
    return NxGameBoy_Rom() != NULL ? NxGameBoy_Rom() : sTestRom;
}

bool NxGbSong_Has(int song)
{
    int i = song - MUS_GB_FIELD_RED;

    return i >= 0 && i < (int)(sizeof(kSongs) / sizeof(kSongs[0])) && kSongs[i].bank != 0 && song != S.failed
        && Rom() != NULL;
}

static void Add(int16_t *stereo, int frames, float gain)
{
    int16_t song[512 * 2];
    float g = S.gain, step = (gain - g) / (float)frames;

    S.gain = gain;
    while (frames > 0)
    {
        int n = frames < 512 ? frames : 512;

        if (!GbSong_Read(song, n))
            return;
        for (int i = 0; i < n; i++)
        {
            g += step;
            for (int side = 0; side < 2; side++)
            {
                int v = stereo[i * 2 + side] + (int)lrintf(song[i * 2 + side] * g);

                stereo[i * 2 + side] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
            }
        }
        stereo += n * 2, frames -= n;
    }
}

void NxGbSong_Mix(int16_t *stereo, int frames, int rate, const NxMusicBgm *bgm, bool heard)
{
    bool same = bgm->blends && bgm->starts == S.starts;
    float to;

    if (!heard && (!same || S.in <= 0))
    {
        if (!same)
            S.song = 0; /* (else it waits where it is) */
        return;
    }
    if (bgm->paused)
        return;
    if (heard && (S.song != bgm->table || S.starts != bgm->starts))
    {
        S.song = bgm->table, S.starts = bgm->starts;
        S.gain = 0, S.volume = 64, S.faded = false;
        S.in = same ? 0 : 1; /* (the engine's song was heard until now) */
        if (!GbSong_Start(Rom(), kSongs[S.song - MUS_GB_FIELD_RED].bank,
                          kSongs[S.song - MUS_GB_FIELD_RED].number, (unsigned)rate))
        {
            NxLog_Write(NX_LOG_ERROR, "the Game Boy's song %X could not be played", S.song);
            S.failed = S.song, S.song = 0;
            return;
        }
        NxLog_Write(NX_LOG_AUDIO, "the Game Boy's song %X, from its ROM", S.song);
    }
    /* (As the recordings: nx_music.c.) */
    if (bgm->playing)
        S.volume = bgm->volume;
    else if (S.volume < 64)
        S.faded = true;
    if (S.faded)
        return;
    to = S.in + (heard ? 1 : -1) * (float)frames / ((float)rate * BLEND_SECONDS);
    S.in = to > 1 ? 1 : to < 0 ? 0 : to;
    Add(stereo, frames, LEVEL / 100.0f * (float)bgm->volume / 64.0f * (float)gNxSettings.volume / 100.0f * S.in);
}

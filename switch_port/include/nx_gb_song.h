#ifndef NX_GB_SONG_H
#define NX_GB_SONG_H
/*
 * The Game Boy tables' original music, for the "Classic soundtrack" option: the
 * old game's songs, played from the player's own ROM (tools/gb_board/gb_cry.h)
 * as they are heard. They follow the music player as the recordings do
 * (nx_music.c, which asks for them). Nothing of them is in the program.
 */
#include <stdbool.h>
#include <stdint.h>

#include "nx_music.h"

/* The ROM that a table is made from, as it loads (nx_gb_cries.c). */
void NxGbSong_Load(const uint8_t *rom);
/* song: nx_gb_songs.h's. False without the ROM. */
bool NxGbSong_Has(int song);
/* Once a frame, heard or not: adds bgm->table's song to frames of the game's
 * stereo sound. */
void NxGbSong_Mix(int16_t *stereo, int frames, int rate, const NxMusicBgm *bgm, bool heard);

#endif

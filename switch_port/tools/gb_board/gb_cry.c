#include "gb_cry.h"

#include <mgba/core/blip_buf.h>
#include <mgba/core/core.h>
#include <mgba/core/log.h>
#include <mgba/gb/core.h>
#include <mgba/internal/gb/gb.h>
#include <mgba/internal/gb/io.h>
#include <mgba/internal/sm83/sm83.h>
#include <mgba-util/vfs.h>
#include <string.h>

/* The ROM's addresses, by pret/pokepinball's names (its pokepinball.sym). */
enum
{
    ROM_Sentinel = 0x0100, /* the entry point: never run again */
    SOUND_BANK = 0x0F,     /* one of the five with the engine and every cry, all at the same addresses */
    LAST_SONG_BANK = 0x13, /* (each of the five has songs of its own) */
    BANKS_COPIED = 0x20,
    ROM_InitSound = 0x4000, /* Func_3c000 */
    ROM_PlaySong = 0x4090,  /* PlaySong_BankF; de: the number in its bank */
    ROM_PlaySound = 0x40C0, /* PlaySoundEffect_BankF; de: the number (every bank has the same ones) */
    ROM_PlayCry = 0x40F0,   /* PlayCry_BankF; e: the number */
    ROM_UpdateSound = 0x4180, /* Func_3c180: once a frame */
    wEngineReady = 0xDD00,  /* wdd00: off, UpdateSound does nothing */
    wChannel4 = 0xDDC9,     /* the first of the four that a cry has */
    CHANNEL_SIZE = 0x32,
    CHANNEL_FLAGS = 2,      /* bit 0: it is playing */
    MBC5RomBank = 0x2000,
    STACK = 0xDFFE,
    IDLE_LOOP = 0xC000,

    SONG_VOLUME = 0x80, /* of the chip (100h: all) */
    LAST_SOUND = 0x4D,
    LONGEST = 600,      /* frames: none lasts as much */
    SETTLE = 4,         /* frames */
    TAIL = 8,           /* frames after its last note: until the chip is quiet */
    STEPS = 100000,
};

typedef struct
{
    struct mCore *core;
    const uint8_t *rom;
    unsigned rate;
    bool ready;   /* its sound engine is on and quiet, or playing */
    bool playing;
    int frames;   /* since it began */
    int tail;     /* frames left once its notes are over */
} Machine;

/* Two, for a song goes on under the cries and the sounds. */
static Machine sSounds, sSongs;

static void Quiet(struct mLogger *logger, int category, enum mLogLevel level, const char *format, va_list args)
{
    (void)logger, (void)category, (void)level, (void)format, (void)args;
}

static struct mLogger sLogger = {.log = Quiet};

static void Close(Machine *m)
{
    if (m->core != NULL)
    {
        mCoreConfigDeinit(&m->core->config);
        m->core->deinit(m->core);
    }
    memset(m, 0, sizeof(*m));
}

static bool Open(Machine *m, const uint8_t *rom, unsigned rate)
{
    struct mCore *core;
    struct VFile *file;

    if (m->core != NULL && m->rom == rom && m->rate == rate)
        return true;
    Close(m);
    mLogSetDefaultLogger(&sLogger);
    core = GBCoreCreate();
    if (core == NULL)
        return false;
    if (!core->init(core))
        return false;
    mCoreInitConfig(core, NULL);
    mCoreConfigSetValue(&core->config, "gb.model", "CGB");
    /* (No picture: without a buffer for it, the core draws none. The banks with
     * the sound are copied: the caller's ROM may go before this does.) */
    file = VFileMemChunk(rom, BANKS_COPIED * 0x4000);
    if (file == NULL || !core->loadROM(core, file))
    {
        if (file != NULL && core->board != NULL && ((struct GB *)core->board)->romVf != file) /* (else the core closes it) */
            file->close(file);
        mCoreConfigDeinit(&core->config);
        core->deinit(core);
        return false;
    }
    m->core = core, m->rom = rom, m->rate = rate;
    return true;
}

/* Runs one of the ROM's routines to its end. */
static bool Call(Machine *m, uint16_t address)
{
    struct SM83Core *cpu = m->core->cpu;

    cpu->sp = STACK - 2;
    m->core->busWrite8(m->core, STACK - 2, ROM_Sentinel & 0xFF);
    m->core->busWrite8(m->core, STACK - 1, ROM_Sentinel >> 8);
    cpu->halted = false;
    cpu->pc = address;
    cpu->memory.setActiveRegion(cpu, address);
    for (int i = 0; i < STEPS && cpu->pc != ROM_Sentinel; i++)
        m->core->step(m->core);
    if (cpu->pc != ROM_Sentinel)
        return false;
    /* Until the next one, it goes round there: Prepare. */
    cpu->pc = IDLE_LOOP;
    cpu->memory.setActiveRegion(cpu, IDLE_LOOP);
    return true;
}

/* The machine from its start, that bank's sound engine on. */
static bool Prepare(Machine *m, int bank)
{
    struct mCore *core = m->core;
    struct SM83Core *cpu = core->cpu;

    m->ready = false;
    core->reset(core);
    cpu->irqPending = false;
    core->busWrite8(core, 0xFFFF, 0);              /* no interrupts: the game's are not to run */
    core->busWrite8(core, 0xFF00 + GB_REG_LCDC, 0); /* nor its picture */
    /* jr IDLE_LOOP. A song, which sounds all the time, sleeps instead (halt: nothing
     * wakes it), and a frame takes half as long. */
    core->busWrite8(core, IDLE_LOOP, m == &sSongs ? 0x76 : 0x18), core->busWrite8(core, IDLE_LOOP + 1, 0xFE);
    /* Its loudest notes go over what 16 bits hold: at half, all of them fit. */
    if (m == &sSongs)
        ((struct GB *)core->board)->audio.masterVolume = SONG_VOLUME;
    core->busWrite8(core, MBC5RomBank, bank);
    if (!Call(m, ROM_InitSound))
        return false;
    /* The chip pops as it is turned on and its volume set (InitSound leaves it at
     * 0, and the first note's update at 77h): that is not heard. */
    core->busWrite8(core, 0xFF00 + GB_REG_NR50, 0x77);
    for (int i = 0; i < SETTLE; i++)
        core->runFrame(core);
    for (int i = 0; i < 2; i++)
    {
        blip_clear(core->getAudioChannel(core, i));
        blip_set_rates(core->getAudioChannel(core, i), core->frequency(core), m->rate);
    }
    m->ready = true;
    return true;
}

static bool Start(Machine *m, uint16_t routine, int number)
{
    struct SM83Core *cpu = m->core->cpu;

    cpu->de = number;
    if (!Call(m, routine))
    {
        m->ready = false;
        return false;
    }
    m->playing = true, m->frames = 0, m->tail = TAIL;
    return true;
}

bool GbCry_Start(const uint8_t *rom, int number, unsigned rate)
{
    GbCry_Stop();
    return rom != NULL && number >= 1 && number <= 151 && GbCry_Open(rom, rate) && Prepare(&sSounds, SOUND_BANK)
        && Start(&sSounds, ROM_PlayCry, number);
}

bool GbCry_StartSound(const uint8_t *rom, int number, unsigned rate)
{
    GbCry_Stop();
    /* (They come with every blow: the machine goes on from the one before, as the
     * old game does. From its start each would take some hundred times as long.) */
    return rom != NULL && number >= 1 && number <= LAST_SOUND && GbCry_Open(rom, rate) && (sSounds.ready || Prepare(&sSounds, SOUND_BANK))
        && Start(&sSounds, ROM_PlaySound, number);
}

static bool Sounding(Machine *m)
{
    for (int i = 0; i < 4; i++)
        if (m->core->busRead8(m->core, wChannel4 + i * CHANNEL_SIZE + CHANNEL_FLAGS) & 1)
            return true;
    return false;
}

static bool Read(Machine *m, int16_t *out, int frames, bool ends)
{
    struct blip_t *left, *right;
    int got = 0;

    memset(out, 0, sizeof(*out) * 2 * (size_t)frames);
    if (!m->playing)
        return false;
    left = m->core->getAudioChannel(m->core, 0), right = m->core->getAudioChannel(m->core, 1);
    while (got < frames)
    {
        int n = blip_samples_avail(left);

        if (n > frames - got)
            n = frames - got;
        blip_read_samples(left, out + got * 2, n, 1);
        blip_read_samples(right, out + got * 2 + 1, n, 1);
        got += n;
        if (got == frames)
            break;
        if ((ends && (m->tail == 0 || m->frames++ == LONGEST)) || !Call(m, ROM_UpdateSound))
        {
            m->playing = false;
            break;
        }
        m->core->runFrame(m->core);
        if (ends && !Sounding(m))
            m->tail--;
    }
    return true;
}

bool GbCry_Open(const uint8_t *rom, unsigned rate)
{
    return Open(&sSounds, rom, rate);
}

bool GbCry_Read(int16_t *out, int frames)
{
    return Read(&sSounds, out, frames, true);
}

bool GbCry_Playing(void)
{
    return sSounds.playing;
}

void GbCry_Stop(void)
{
    sSounds.playing = false;
}

void GbCry_Close(void)
{
    Close(&sSounds);
}

bool GbSong_Start(const uint8_t *rom, int bank, int number, unsigned rate)
{
    GbSong_Stop();
    return rom != NULL && bank >= SOUND_BANK && bank <= LAST_SONG_BANK && number >= 1 && Open(&sSongs, rom, rate)
        && Prepare(&sSongs, bank) && Start(&sSongs, ROM_PlaySong, number);
}

bool GbSong_Read(int16_t *out, int frames)
{
    return Read(&sSongs, out, frames, false);
}

void GbSong_Stop(void)
{
    sSongs.playing = false;
}

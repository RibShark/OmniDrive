/*
 * SACD support: the high-density layer of an SACD is presented as a single-layer DVD-ROM.
 *
 * The layer is DVD-like: the same sector framing and EDC, with PSN 0x030000 at LBA 0. The stock
 * firmware identifies it as DVD-ROM (mediaType 0x40) but then rejects it, because it finds no usable
 * layer descriptor (PFI) in the control data zone. Three things are fixed up for such a disc:
 *
 *  1. ReadDVDTOC checks the start and the end PSN of the data area, which both read as 0.
 *     ReadDVDFieldHook answers these two reads.
 *  2. The PFI in disc structure memory is empty. SacdFixPFI writes that of a single-layer DVD-ROM.
 *  3. DVDMount leaves lastSector and layer0End at 0 and layer 1 selected, so that every read times
 *     out. DVDMountHook sets them.
 *
 * The real end of the disc is not known here, so the maximum of a single-layer DVD is reported. None
 * of this applies to a disc with a valid PFI. The content of the disc is returned as it is: SACD
 * encryption is not handled.
 *
 * A hybrid SACD also has a CD layer. DecideDiscTypeHook selects one of the two, see below.
 */
#include "defs.h"

#define DVD_START_PSN    0x00030000u
#define DVD_SL_END_PSN   0x0026053Fu // last PSN of a single-layer DVD

#define PFI_OFFSET       0x5000u     // READ DISC STRUCTURE format 0 in disc structure memory
#define PFI_SACD_HEADER  0x01020100u // DVD-ROM part version 1, 120 mm, 10.08 Mbit/s, one embossed layer

// Not for recordable discs: a blank DVD-R/+R has no end of the data area either
static int DiscIsDVDROM(void) {
    return (mediaType & 0xF0) == 0x40;
}

static void WriteDiscStructMemDWORD(DWORD offset, DWORD value) {
    WriteDiscStructMemByte(offset, value >> 24);
    WriteDiscStructMemByte(offset + 1, (value >> 16) & 0xFF);
    WriteDiscStructMemByte(offset + 2, (value >> 8) & 0xFF);
    WriteDiscStructMemByte(offset + 3, value & 0xFF);
}

/* Data area and layer descriptor */

// Active only during ReadDVDTOC; values that the drive did read are passed through
DWORD ReadDVDFieldHook(DWORD sector, DWORD offset, DWORD mode) {
    DWORD value = ReadDVDField(sector, offset, mode);
    DWORD caller = (DWORD)__builtin_return_address(0) & ~1u;

    if (value != 0)
        return value;
    if (caller == DVDStartReadReturnAddr)
        return DVD_START_PSN;
    if (caller == DVDEndReadReturnAddr)
        return DVD_SL_END_PSN;
    return value;
}

// ReadDVDTOC is compressed code running from RAM and calls ReadDVDField through a pointer
void SacdHookFieldRead(void) {
    if (DiscIsDVDROM() && *ReadDVDFieldPtr == ReadDVDFieldPtrValue)
        *ReadDVDFieldPtr = (DWORD)ReadDVDFieldHook;
}

void SacdUnhookFieldRead(void) {
    if (*ReadDVDFieldPtr == (DWORD)ReadDVDFieldHook)
        *ReadDVDFieldPtr = ReadDVDFieldPtrValue;
}

static void ConfirmWeakHybrid(void);

// After ReadDVDTOC: a disc that passed without a valid PFI is an SACD
void SacdFixPFI(DWORD tocResult) {
    if (!tocResult || !DiscIsDVDROM())
        return;

    DWORD start = ReadDiscStructMemDWORD(PFI_OFFSET + 4);
    if (start == 0x00030000 || start == 0x00031000)
        return;

    seekLayer = 0;
    ConfirmWeakHybrid();

    for (DWORD i = 0; i < 0x800; i += 4)
        WriteDiscStructMemDWORD(PFI_OFFSET + i, 0);
    WriteDiscStructMemDWORD(PFI_OFFSET, PFI_SACD_HEADER);
    WriteDiscStructMemDWORD(PFI_OFFSET + 4, DVD_START_PSN);
    WriteDiscStructMemDWORD(PFI_OFFSET + 8, DVD_SL_END_PSN);
}

DWORD DVDMountHook(DWORD a, DWORD b, DWORD c, DWORD d) {
    DWORD ret = DVDMount(a, b, c, d);

    if (!ret || !DiscIsDVDROM() || (lastSector != 0 && layer0End != 0))
        return ret;

    DWORD end = ReadDiscStructMemDWORD(PFI_OFFSET + 8);
    if (ReadDiscStructMemDWORD(PFI_OFFSET) != PFI_SACD_HEADER || end <= DVD_START_PSN || end > DVD_SL_END_PSN)
        end = DVD_SL_END_PSN;

    if (lastSector == 0)
        lastSector = end;
    if (layer0End == 0)
        layer0End = end;
    seekLayer = 0;

    return ret;
}

/*
 * Hybrid SACD
 *
 * The drive measures a new disc with each laser, and DecideDiscType makes a DVD or a CD of the
 * measurements. The stock firmware takes a hybrid SACD for a CD. Here the two layers alternate: the
 * first load after power-on gives the SACD layer, the next one the CD layer, and so on.
 *
 * Values measured on one drive of each model (hexadecimal, indexes as in the enum below):
 *
 *   BU40N            [1]  [4]    [5]    [7]
 *   hybrid SACD      1    2B-2E  09-7C  3B-6C
 *   SACD, DVD        1    64-67  2A     C2
 *   dual-layer DVD   2    41-42  23     6F
 *   blank DVD-RW     1    5C            65
 *   blank DVD+RW     1    4B            51
 *   audio CD         0    06-09  7C     B7
 *
 *   BW-16D1HT        [1]  [4]    [5]    [8]    [15]
 *   hybrid SACD      0-2  15-1F  5B-71  16-1B  18-1A
 *   SACD, DVD        1    6E-7C  19-1D  73-92  18-1A
 *   audio CD, CD-R   0-1  0B-2F  59-7F  B9-C2  30
 *
 * On the BU40N the CD laser sometimes misses the CD layer of a hybrid ([2] is 0, "weak" below).
 */
enum {
    ID_DVD_LAYERS = 1,  // layers found by the DVD laser
    ID_CD_LAYER   = 2,  // the CD laser found a layer
    ID_DVD_LEVEL  = 4,  // signal level with the DVD laser
    ID_CD_LEVEL   = 5,  // signal level with the CD laser
    ID_UNK7       = 7,
    ID_UNK8       = 8,
    ID_UNK10      = 10, // BW-16D1HT: above 0x80 is a CD
    ID_UNK14      = 14, // nonzero skips a check for levels that are too low
    ID_DVD_FOCUS  = 15  // BW-16D1HT: focus position of the DVD laser
};

/*
 * The state is kept in disc structure memory, in the last 8 bytes of the block at 0x6800, which is
 * otherwise only used by EnableXGD. If it is lost (power-off, some other discs), the SACD layer comes
 * first again.
 *
 *   0-3  'SACD'
 *   4    layer for the next load
 *   5    identifications in this load
 *   6    layer for this load
 *   7    1: weak hybrid treated as a DVD, not yet confirmed
 */
#define HYBRID_STATE       0x6FF8u
#define HYBRID_STATE_MAGIC 0x53414344u // 'SACD'

#define LAYER_SACD 0
#define LAYER_CD   1

// Identifications in one load before the choice is given up, so that a disc still comes up
#define MAX_SACD_TRIES    3 // then the CD layer
#define MAX_WEAK_CD_TRIES 2 // then the stock decision

static DWORD GetHybridState(void) {
    if (ReadDiscStructMemDWORD(HYBRID_STATE) != HYBRID_STATE_MAGIC)
        return 0;
    return ReadDiscStructMemDWORD(HYBRID_STATE + 4);
}

static void SetHybridState(BYTE nextLayer, BYTE tries, BYTE layer, BYTE unconfirmed) {
    WriteDiscStructMemDWORD(HYBRID_STATE, HYBRID_STATE_MAGIC);
    WriteDiscStructMemDWORD(HYBRID_STATE + 4, (nextLayer << 24) | (tries << 16) | (layer << 8) | unconfirmed);
}

// LoadDisc spins the disc up and identifies it up to 4 times. All of them have to use the same layer.
DWORD LoadDiscHook(void) {
    DWORD state = GetHybridState();
    if (state)
        SetHybridState(state >> 24, 0, 0, 0);
    return LoadDisc();
}

static BYTE PickHybridLayer(int weak) {
    DWORD state = GetHybridState();
    BYTE nextLayer = state >> 24;
    BYTE tries = (state >> 16) & 0xFF;
    BYTE layer = tries ? (state >> 8) & 0xFF : nextLayer;
    BYTE newTries = tries < 0xFF ? tries + 1 : tries;

    if (weak && (layer == LAYER_SACD || tries >= MAX_WEAK_CD_TRIES)) {
        // It may be another disc: nextLayer only changes when the mount finds an SACD
        SetHybridState(nextLayer, newTries, LAYER_SACD, 1);
        return LAYER_SACD;
    }

    if (tries >= MAX_SACD_TRIES)
        layer = LAYER_CD;
    SetHybridState(layer == LAYER_CD ? LAYER_SACD : LAYER_CD, newTries, layer, 0);
    return layer;
}

static void ConfirmWeakHybrid(void) {
    DWORD state = GetHybridState();
    if ((state & 0xFF) == 1)
        SetHybridState(LAYER_CD, (state >> 16) & 0xFF, (state >> 8) & 0xFF, 0);
}

static void ClearWeakHybrid(void) {
    DWORD state = GetHybridState();
    if (state & 0xFF)
        SetHybridState(state >> 24, (state >> 16) & 0xFF, (state >> 8) & 0xFF, 0);
}

static int IsHybrid(const volatile BYTE *id) {
    if (id[ID_CD_LAYER] == 0 || id[ID_CD_LEVEL] <= id[ID_DVD_LEVEL])
        return 0;

    // The number of layers varies between loads here, but the focus is at the depth of a DVD
    if (DiscIdHasFocus)
        return id[ID_DVD_FOCUS] >= 0x0C && id[ID_DVD_FOCUS] <= 0x25 && id[ID_UNK8] < 0x60;

    return id[ID_DVD_LAYERS] == 1;
}

// BU40N: a hybrid whose CD layer was missed by the CD laser
static int IsWeakHybrid(const volatile BYTE *id) {
    return !DiscIdHasFocus && id[ID_DVD_LAYERS] == 1
        && id[ID_DVD_LEVEL] >= 0x20 && id[ID_DVD_LEVEL] < 0x38 && id[ID_UNK7] < 0x90;
}

// The stock decision with the CD layer hidden
static void DecideAsSacdLayer(volatile BYTE *id) {
    BYTE dvdLayers = id[ID_DVD_LAYERS], cdLayer = id[ID_CD_LAYER], cdLevel = id[ID_CD_LEVEL];
    BYTE unk10 = id[ID_UNK10], unk14 = id[ID_UNK14];

    id[ID_DVD_LAYERS] = 1;
    id[ID_CD_LAYER] = 0;
    id[ID_CD_LEVEL] = 0;
    if (DiscIdHasFocus)
        id[ID_UNK10] = 0;
    id[ID_UNK14] = 1;

    DecideDiscType();

    id[ID_DVD_LAYERS] = dvdLayers;
    id[ID_CD_LAYER] = cdLayer;
    id[ID_CD_LEVEL] = cdLevel;
    id[ID_UNK10] = unk10;
    id[ID_UNK14] = unk14;
}

// The stock decision for a weak hybrid, with the values of a load that found the CD layer
static void DecideAsCDLayer(volatile BYTE *id) {
    BYTE cdLayer = id[ID_CD_LAYER], cdLevel = id[ID_CD_LEVEL];
    BYTE unk8 = id[ID_UNK8], unk14 = id[ID_UNK14];

    id[ID_CD_LAYER] = 1;
    id[ID_CD_LEVEL] = 0x7C;
    id[ID_UNK8] = 0xC0;
    id[ID_UNK14] = 1;

    DecideDiscType();

    id[ID_CD_LAYER] = cdLayer;
    id[ID_CD_LEVEL] = cdLevel;
    id[ID_UNK8] = unk8;
    id[ID_UNK14] = unk14;
}

void DecideDiscTypeHook(void) {
    volatile BYTE *id = DiscIdPtr;

    if (IsHybrid(id)) {
        if (PickHybridLayer(0) == LAYER_SACD)
            DecideAsSacdLayer(id);
        else
            DecideDiscType(); // gives the CD layer
    }
    else if (IsWeakHybrid(id)) {
        if (PickHybridLayer(1) == LAYER_CD)
            DecideAsCDLayer(id);
        else
            DecideDiscType(); // gives the SACD layer
    }
    else {
        ClearWeakHybrid();
        DecideDiscType();
    }
}

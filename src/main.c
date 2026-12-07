#include "defs.h"
#include "mmio.h"

void WriteDiscStructMemByte(DWORD offset, BYTE value) {
    DWORD offset_ = memoryStart + discStructOffset + offset;
    *(BYTE*)offset_ = value;
}

/*
 * Select which sector fields the disc controller returns.
 *
 * Every stock firmware write to DISC_SECTOR_REGISTER (0x04050064; 16 sites in
 * the BW-16D1HT 3.02, e.g. the READ CD handler at 0x131CCC) replaces only the
 * low byte and keeps bits 8-31: reg = fields | (reg & 0xFFFFFF00). A plain
 * assignment clears bits 8-31, and the stock code never sets them again, so
 * the change would last until power-off. Keep the upper bits as the stock
 * code does.
 */
static void SetSectorFields(BYTE fields) {
    DISC_SECTOR_REGISTER = (DISC_SECTOR_REGISTER & 0xFFFFFF00) | fields;
}

BYTE IsReadCommand() {
    return (cdb[0] == 0x28 || cdb[0] == 0xA8 || cdb[0] == 0xB9 || cdb[0] == 0xBE || cdb[0] == 0xC0);
}

DWORD SetBDCharacteristicsHook() {
    if (*(DWORD*)(memoryStart + BDDIOffset) == 0) {
        // most likely Wii U disc, add DI PSN values
        // max PSN
      //*(BYTE*)(memoryStart + BDDIOffset + 0x14) = 0x00;
        *(BYTE*)(memoryStart + BDDIOffset + 0x15) = 0xCA;
        *(BYTE*)(memoryStart + BDDIOffset + 0x16) = 0x73;
        *(BYTE*)(memoryStart + BDDIOffset + 0x17) = 0xFF;
        // start PSN
      //*(BYTE*)(memoryStart + BDDIOffset + 0x18) = 0x00;
        *(BYTE*)(memoryStart + BDDIOffset + 0x19) = 0x10;
      //*(BYTE*)(memoryStart + BDDIOffset + 0x1a) = 0x00;
      //*(BYTE*)(memoryStart + BDDIOffset + 0x1b) = 0000;
        // end PSN
      //*(BYTE*)(memoryStart + BDDIOffset + 0x1c) = 0x00;
        *(BYTE*)(memoryStart + BDDIOffset + 0x1d) = 0xCA;
        *(BYTE*)(memoryStart + BDDIOffset + 0x1e) = 0x74;
      //*(BYTE*)(memoryStart + BDDIOffset + 0x1f) = 0x00;
    }

    return SetBDCharacteristics();
}

void SetErrorModeHook(DWORD discType, DWORD mask, DWORD mode) {
    // check for raw read bit
    if (cdb[1] & 0x80) 
    {
        if (discType == 2)
            // DVD
            mode &= ~0x01;
        else if (discType == 3) {
            // BD
            mode &= ~0x06;
        }
    }
    SetErrorMode(discType, mask, mode);
}

void ChangeDiscRWModeHook(DWORD mode) {
    ChangeDiscRWMode(mode);
    
    // check for raw read bit and descramble flag
    if ((cdb[1] & 0x80) && !(cdb[1] & 0x10)) {
        // disable descrambling
        SCRAMBLE_REGISTER_UNK1 &= ~0x08;
        SCRAMBLE_REGISTER_UNK2 &= ~0x04;
    }
    else {
        SCRAMBLE_REGISTER_UNK1 |= 0x08;
        SCRAMBLE_REGISTER_UNK2 |= 0x04;
    }
}

void EnableXGD() {
    // check DMI to see if first byte is 1 or 2
    BYTE dmiIndicator = ReadDiscStructMemDWORD(0x5800) >> 24;
    if (dmiIndicator != 1 && dmiIndicator != 2)
        return;

    seekLayer = 1;
    startAddress = 0xFD0210;

    DWORD retryCount = 0;
    while (!ReadDiscData(8, 0x10)) {
        retryCount++;
        startAddress += 0x40;
        if (retryCount > 4)
            return;
    }

    CopySectorToDiscStructMem(0x6800, 0xE);
    BYTE discIdentifier = ReadDiscStructMemDWORD(0x6800) >> 24;

    // check disc identifier to make sure sector is the security sector
    if (discIdentifier != 0xD1 && discIdentifier != 0xE1)
        return;

    layer0End = ReadDiscStructMemDWORD(0x680C);
    lastSector = ReadDiscStructMemDWORD(0x5008) | 0xFF000000;
    lastSector += 2 * (layer0End + 1);

    DWORD discSize = (lastSector + 1) - 0x30000;

    WriteDiscStructMemByte((TocOffset + 0xF), (discSize & 0xFF0000) >> 16);
    WriteDiscStructMemByte((TocOffset + 0x10), (discSize & 0xFF00) >> 8);
    WriteDiscStructMemByte((TocOffset + 0x11), discSize & 0xFF);
}

DWORD DVDMinusReadCheckHook() {
    /* ARMIPS BUG WORKAROUND */
    asm("nop");
    
    DWORD ret = DVDMinusReadCheck();

    // force read if using READ DISC RAW
    if (!ret && cdb[0] == 0xC0)
        ret = 1;

    return ret;
}

DWORD ReadDVDTOCHook(DWORD unk) {
    // patch compressed code in memory at runtime
    *DVDCharacteristicsPatchPtr = 0x19;
    *DVDTOCReadPatchPtr = 0x01;

    DWORD ret = ReadDVDTOC(unk);

    if ((DiscIsMultiLayer()) && !isDiscPTP)
        EnableXGD();

    // If Nintendo Disc, enable BCA
    if ((ReadDiscStructMemDWORD(0x5000) >> 24) == 0xFF)
        WriteDiscStructMemByte(0x5010, 0x80);

    return ret;
}

void BDReadCmdHook() {
    if (*(DWORD*)(memoryStart + BDDIOffset) == 0) {
        ReturnSense(0x05, 0x30, 0x02); // CANNOT READ MEDIUM - INCOMPATIBLE FORMAT
        return;
    }

    cdb[1] &= 8; // make sure only FUA bit can be set

    BDReadCmd();
}

void DVDReadCmdHook() {
    if ((ReadDiscStructMemDWORD(0x5000) >> 24) == 0xFF) {
        ReturnSense(0x05, 0x30, 0x02); // CANNOT READ MEDIUM - INCOMPATIBLE FORMAT
        return;
    }

    cdb[1] &= 8; // make sure only FUA bit can be set

    DVDReadCmd();
}

void ReadBDRaw() {
    cdb[0] = 0xA8; // spoof command to READ(12)
    cdb[1] |= 0x80; // set unused bit to indicate raw read

    // CD specific
    if (cdb[10]) {
        ReturnSense(0x05, 0x24, 0x00); // INVALID FIELD IN CDB
        return;
    }
    
    startAddress = (cdb[2] << 24) | (cdb[3] << 16) | (cdb[4] << 8) | (cdb[5]);
    transferLength = (cdb[6] << 24) | (cdb[7] << 16) | (cdb[8] << 8) | (cdb[9]);

    if (!(cdb[1] & 0x04)) {
        // if not using raw addressing
        startAddress += 0x100000;
    }
    else {
        // drive expects LBA+0x100000 rather than PSN, so correct for this
        if (DiscIsTripleLayer()) {
            if (startAddress >= (0xBFFFFFF - layer2End))
                startAddress = startAddress + (2 * layer2End) - 0xBFFFFFE;
            else if (startAddress >= (0x7FFFFFF - layer1End))
                startAddress = startAddress + (2 * layer1End) - 0x7FFFFFE;
            else if (startAddress >= (0x3FFFFFF - layer0End))
                startAddress = startAddress + (2 * layer0End) - 0x3FFFFFE;
        }
        else if (DiscIsMultiLayer()) {
            if (startAddress >= (0x1FFFFFF - layer0End))
                startAddress = startAddress + (2 * layer0End) - 0x1FFFFFE;
        }
    }

    SetSectorFields(0xF8); // return full sector

    ReadBDData(cdb[1] & 0x08);
}

void ReadDVDRaw() {
    cdb[0] = 0xA8; // spoof command to READ(12)
    cdb[1] |= 0x80; // set unused bit to indicate raw read

    // CD specific
    if (cdb[10]) {
        ReturnSense(0x05, 0x24, 0x00); // INVALID FIELD IN CDB
        return;
    }

    startAddress = (cdb[2] << 24) | (cdb[3] << 16) | (cdb[4] << 8) | (cdb[5]);
    transferLength = (cdb[6] << 24) | (cdb[7] << 16) | (cdb[8] << 8) | (cdb[9]);

    if(!(cdb[1] & 0x04)) {
        // if not using raw addressing
        if (DiscIsDVDRAM())
            startAddress += 0x31000;
        else
            startAddress += 0x30000;
    }

    if((cdb[1] & 0x04)) {
        // if using raw addressing
        if (!isDiscPTP && (DiscIsMultiLayer()) && (startAddress & 0x800000))
            startAddress = startAddress - ~layer0End + layer0End + 1;
    }

    DVDCheckLayer(2);

    SetSectorFields(0x98); // return full sector

    if (DiscIsDVDRAM())
        ReadDVDRAMData(cdb[1] & 0x08);
    else
        ReadDVDData(cdb[1] & 0x08);
}

void ReadCDRaw() {
    // CD does not support descrambling
    if (cdb[1] & 0x10) {
        ReturnSense(0x05, 0x24, 0x00); // INVALID FIELD IN CDB
        return;
    }

    startAddress = (cdb[2] << 24) | (cdb[3] << 16) | (cdb[4] << 8) | (cdb[5]);
    transferLength = (cdb[6] << 24) | (cdb[7] << 16) | (cdb[8] << 8) | (cdb[9]);
    
    if (!(cdb[1] & 0x04))
        // if not using raw addressing
        startAddress += 150;
    else
        startAddress = MSFtoLBA(startAddress);

    /*
     * Force Unit Access.
     *
     * The byte called forceUnitAccess (0x01FFBDCD on the BW-16D1HT 3.02) is
     * not a FUA flag in the stock firmware. The data-read setup (0x0C7BDC)
     * stores 1 there when the range check marked the request as track type 3,
     * otherwise 0. The buffer-hit checks (0x1456F8 and 0x14581A; the latter is
     * called from ReadCDDA) recompute that value for each new request and only
     * serve it from the read-ahead buffer when it matches the stored byte.
     *
     * 0xFF never matches, so this command misses the buffer and goes back to
     * the disc, which is the FUA behaviour wanted here. But the audio read
     * path never rewrites the byte, so the old code left it at 0xFF for every
     * later audio read: each READ CD (0xBE) or non-FUA READ DISC RAW then
     * missed the buffer and re-seeked, until a data read or a power cycle
     * reset it (issue #72).
     *
     * Write the byte on every call: 0xFF for FUA, 0 (the value an audio read
     * expects) otherwise.
     */
    forceUnitAccess = (cdb[1] & 0x08) ? 0xFF : 0x00;

    SetSectorFields(0x10); // user data, required for reading as raw

    BYTE subChannels = cdb[10] & 0b11;
    if (subChannels == 0x02)
        SetCDType(0, 1); // Audio with SubQ only
    else
        SetCDType(0, 0); // Audio

    if (subChannels) {
        DISC_SECTOR_REGISTER |= 0x01; // enable subs
    }
    
    if (cdb[10] & 0x04) {
        DISC_SECTOR_REGISTER |= 0x02; // enable C2
    };
    
    ReadCDDA();
} 

void CmdOmniDriveReadDiscRaw() {
    if (!mediaType)
        ReturnSense(0x02, 0x3A, 0x00); // MEDIUM NOT PRESENT

    readTimeCounter = 0;

    BYTE DiscType = cdb[1] & 0x03;
    if (DiscType == 0) {
        if (DiscIsCD())
            ReadCDRaw();
        else
            ReturnSense(0x05, 0x30, 0x02); // CANNOT READ MEDIUM - INCOMPATIBLE FORMAT
    }
        
    else if (DiscType == 1) {
        if (DiscIsDVD())
            ReadDVDRaw();
        else
            ReturnSense(0x05, 0x30, 0x02); // CANNOT READ MEDIUM - INCOMPATIBLE FORMAT
    }

    else if (DiscType == 2) {
        if (DiscIsBD())
            ReadBDRaw();
        else
            ReturnSense(0x05, 0x30, 0x02); // CANNOT READ MEDIUM - INCOMPATIBLE FORMAT
    }
    else {
        ReturnSense(0x05, 0x24, 0x00); // INVALID FIELD IN CDB 
    }
}

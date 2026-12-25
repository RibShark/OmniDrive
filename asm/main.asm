.include "mmio.asm"

.org FreeSpaceStart
.region (FreeSpaceEnd - FreeSpaceStart)
CommandTableCustom:
    ; READ DISC RAW (C0h)
    .d8 0xC0
    .d8 0x02
    .d16 0x00
    .d32 CmdOmniDriveReadDiscRaw+1
    ; End Table
    .d8 0x00
    .d8 0x03
    .d16 0x00
    .d32 0x00

.arm ; otherwise values are offset by 1
    ReadDVDFieldPtr:
        .d32 ReadDVDFieldPtrAddr
    ReadDVDFieldPtrValue:
        .d32 ReadDVDField+1
    DVDStartReadReturnAddr:
        .d32 DVDStartReadReturn
    DVDEndReadReturnAddr:
        .d32 DVDEndReadReturn
    DiscIdPtr:
        .d32 DiscIdAddr
    DiscIdHasFocus:
        .d32 DiscIdHasFocusValue
.thumb

.importobj "../build/libOmniDrive.a"
.endregion

.org ReadSpeedPatchAddr
    bl IsReadCommand
    cmp R0,#1
    bne ReadCommandFalseAddr
    b ReadCommandTrueAddr

.org InquiryDataPatch
    .ascii "OmniDrive"
    .d8 VersionMajor ; major
    .d8 VersionMinor ; minor
    .d8 VersionPatch ; patch

.org CommandTableEnd
    ; Set next table to custom
    .d8 0x00
    .d8 0x04
    .d16 0x00
    .d32 CommandTableCustom

.org 0x105C8
    .d8 0xBD, 0x1D, 0x2B, 0xCE, 0x3A, 0xDF, 0xE6, 0x36 ; magic values to enable downgrading from later FWs

.org 0x1EC056
    .d8 0xDE ; Downgrade Enable

.org CommandTableDVDRead1
    .d32 DVDReadCmdHook+1
.org CommandTableDVDRead2
    .d32 DVDReadCmdHook+1
.org CommandTableDVDRead3
    .d32 DVDReadCmdHook+1

.arm ; otherwise values are offset by 1
    TocOffset:
        .d32 TocOffsetValue
    DVDCharacteristicsPatchPtr:
        .d32 DVDCharacteristicsPatchAddr
    DVDTOCReadPatchPtr:
        .d32 DVDTOCReadPatchAddr
.thumb

.org CDDataSpeedPatchAddr
    nop

.org CommandTableBDRead1
    .d32 BDReadCmdHook+1
.org CommandTableBDRead2
    .d32 BDReadCmdHook+1

.org DVDLeadOutPatchAddr0
    .d8 0xe0 ; bls -> b
.org DVDLeadOutPatchAddr1
    nop
.org DVDLeadOutPatchAddr2
    nop
.org DVDLeadOutPatchAddr3
    nop
.org DVDLeadOutPatchAddr4
    nop
.org DVDLeadOutPatchAddr5
    nop
.org DVDLeadOutPatchAddr6
    nop

.org BDLeadOutPatchAddr
    .d8 0xE0 ; bne -> b

.org CDLeadOutPatchAddr0
    .d8 0x06 ; check if gte 6 rather than 5, 5 is lead-out
.org CDLeadOutPatchAddr1
    mov r0,#0x00
.org CDLeadOutPatchAddr2
    ;mov r0,#0x20
    nop
.org CDLeadOutPatchAddr3
    nop
.org CDLeadOutPatchAddr4
    nop
.org CDLeadOutPatchAddr5
    nop
.org CDLeadOutPatchAddr6
    nop

.org ScrambleHookAddr
    bl ChangeDiscRWModeHook

.org DVDMinusReadCheckHookAddr
    bl DVDMinusReadCheckHook

.org BDScramblePatchAddr
    nop
.org BDScrambleHookAddr
    bl ChangeDiscRWModeHook

; Forces drive to always change the read mode when disc is being read
.org DVDScramblePatchAddr1
    nop
.org DVDScramblePatchAddr2
    nop

.org DVDScrambleHookAddr
    bl ChangeDiscRWModeHook

.org ReadDVDTOCHookAddr
    bl ReadDVDTOCHook

; SACD support
.org DVDMountHookAddr
    bl DVDMountHook

.org LoadDiscHookAddr
    bl LoadDiscHook

.org DecideDiscTypeHookAddr
    bl DecideDiscTypeHook

.org DVDEDCHookAddr
    bl SetErrorModeHook

.org BDEDCHookAddr
    bl SetErrorModeHook

.org BDIdentifierPatchAddr1
    nop
.org BDIdentifierPatchAddr2
    .d8 0xE0 ; beq -> b
.org BDIdentifierPatchAddr3
    nop
.org BDIdentifierPatchAddr4
    nop

.org SetBDCharacteristicsHookAddr
    bl SetBDCharacteristicsHook

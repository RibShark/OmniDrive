.arm.little
.thumb

.include "version.asm"
.include "mmio.asm"

; Paths are supplied by the firmware build rule in CMakeLists.txt.
.if filesize(StockImage) != 0x200000
    .error "Expected a decoded 2 MiB JB7 1.01 firmware"
.endif
.if readascii(StockImage, 0x1A6954, 28) != "ASUS    BW-16D1HT       1.01" || readu32(StockImage, 0x1A7000) != 0x300
    .error "Unexpected JB7 INQUIRY identity or common command table"
.endif
.if readu32(StockImage, 0x1A7148) != 0x225 || readu32(StockImage, 0x1A714C) != 0x154EEF
    .error "Unexpected JB7 DVD READ CAPACITY table entry"
.endif
.open StockImage, PatchedImage, 0

; Data and native entry points for the HLDS build of MT1939.
.definedatalabel memoryStart,0x02000DF0
.definedatalabel discStructOffset,0x02000DF4
.definedatalabel MtSense,0x02000DF8
.definedatalabel lastSector,0x02000E18
.definedatalabel startAddress,0x02000E1C
.definedatalabel transferLength,0x02000E28
.definedatalabel cdb,0x02000EE0
.definedatalabel layer0End,0x02000F54
.definedatalabel layer1End,0x02000F58
.definedatalabel layer2End,0x02000F5C
.definedatalabel MtPacketReady,0x02000DE6
.definedatalabel Jb7ReadState,0x02000E9C
.definedatalabel Jb7BDReadState,0x02000FAC
.definedatalabel mediaType,0x01FF9DD4
.definedatalabel BDDIOffset,0x01FFA204
.definedatalabel readTimeCounter,0x01FFB03A
.definedatalabel forceUnitAccess,0x01FFB069
.definedatalabel seekLayer,0x01FFB079
.definedatalabel MtDVDLayers,0x01FFB07F
.definedatalabel MtDVDPTP,0x01FFB080
.definedatalabel isDiscPTP,0x01FFB080
.definedatalabel MtCopyStatus,0x04042000

.definethumblabel ChangeDiscRWMode,0x048628
.definethumblabel SetErrorMode,0x04934C
.definethumblabel ReadDiscStructMemDWORD,0x0A7B1E
.definethumblabel BDReadCmd,0x0B4A18
.definethumblabel SetBDCharacteristics,0x0B9C18
.definethumblabel MtNativeDVDPSN,0x0CBDAC
.definethumblabel MtNativeDVDCharacteristics,0x0CBE04
.definethumblabel ReadDVDTOC,0x0CC8AE
.definethumblabel MSFtoLBA,0x0DCD18
.definethumblabel DVDReadCmd,0x15489C
.definethumblabel MtNativeDVDReadCapacity,0x154EEE
.definethumblabel CopySectorToDiscStructMem,0x15799A
.definethumblabel MtNativeReadDiscData,0x1583DC
.definethumblabel DVDMinusReadCheck,0x15BA8A
.definethumblabel ReadCDDA,0x17495C
.definethumblabel MtNativeDVDCheckLayer,0x197318
.definethumblabel Jb7RestartBDRead,0x1975D8
.definethumblabel MtNativeReadBDData,0x197E04
.definethumblabel SetCDType,0x19B14C
.definethumblabel Jb7RestartDVDRead,0x19C2C0
.definethumblabel Jb7ReadDVDData,0x19C592
.definethumblabel Jb7ReadDVDRAMData,0x19EC48

; Erased flash below 0x1B4000, inside the authenticated executable region.
.org 0x1AAA20
.region 0x1B4000 - 0x1AAA20
    .importobj OmniDriveLibrary
    .importobj MT1939Library

    .align 4
    .arm
    TocOffset:
        .dw 0x8D80
    DVDCharacteristicsPatchPtr:
    DVDTOCReadPatchPtr:
        .dw 0 ; JB7 DVD routines execute from flash; the overlay hook is unused.

    Jb7CommandTable:
        .dw 0x000002C0, Mt1939DispatchHook + 1
        .dw 0x00000300, 0
    .thumb

    ; Table type 02 already checks readiness and clears sense. Reception
    ; handles the transfer registers; JB7 readers capture their own clocks.
    MtNativeReady:
        mov r0, #1
    MtNativeReadPrepare:
    MtNativeReadAccount:
        bx lr

    ; Carry the native layer result and READ state into the DVD/RAM reader
    ; just as the regular table handler does.
    Jb7DVDReadCheckLayer:
        push {r4, lr}
        ldr r1, =Jb7ReadState
        ldrb r2, [r1]
        cmp r2, #2
        beq @@check
        mov r2, #1
        strb r2, [r1]
    @@check:
        bl MtNativeDVDCheckLayer
        ldr r1, =cdb
        strb r0, [r1, #11]
        pop {r4, pc}

    ; The HLDS DVD/RAM readers take bit 0, while the shared adapter passes
    ; the original FUA bit (bit 3).
    MtNativeReadDVDData:
        lsr r0, r0, #3
        ldr r1, =Jb7ReadDVDData + 1
        bx r1
    MtNativeReadDVDRAMData:
        lsr r0, r0, #3
        ldr r1, =Jb7ReadDVDRAMData + 1
        bx r1

    ; JB7's PFI parser also takes a second argument. Preserve it while
    ; treating unknown book types (including Nintendo 0xF) as DVD-ROM.
    Jb7DVDCharacteristicsHook:
        lsr r2, r0, #28
        ldr r3, =0x460F ; native switch cases: 0–3, 9, 10 and 14
        lsr r3, r2
        lsr r3, r3, #1
        bcs @@knownBook
        lsl r0, r0, #4
        lsr r0, r0, #4
    @@knownBook:
        ldr r3, =MtNativeDVDCharacteristics + 1
        bx r3

    ; These native callbacks are already on the queued-packet path. Route
    ; READ(10/12) back through the table after the raw transfer cleans up.
    Jb7RestartDVDReadHook:
        push {r1-r3, lr}
        bl Jb7QueuedRawRead
        cmp r0, #0
        bne @@defer
        bl Jb7RestartDVDRead
        pop {r1-r3, pc}
    @@defer:
        mov r0, #0
        pop {r1-r3, pc}

    Jb7RestartBDReadHook:
        push {r4, lr}
        bl Jb7QueuedRawRead
        cmp r0, #0
        bne @@defer
        bl Jb7RestartBDRead
        pop {r4, pc}
    @@defer:
        ; The stock FUA restart rejection clears the same continuation bit.
        ldr r1, =Jb7BDReadState
        ldrb r0, [r1]
        lsr r0, r0, #1
        lsl r0, r0, #1
        strb r0, [r1]
        pop {r4, pc}

    Jb7QueuedRawRead:
        ldr r1, =DISC_SECTOR_REGISTER
        ldrb r1, [r1]
        cmp r1, #0x98
        beq @@checkOpcode
        cmp r1, #0xF8
        bne @@ordinary
    @@checkOpcode:
        ldr r1, =cdb
        ldrb r1, [r1]
        cmp r1, #0x28
        beq @@queued
        cmp r1, #0xA8
        bne @@ordinary
    @@queued:
        mov r0, #1
        bx lr
    @@ordinary:
        mov r0, #0
        bx lr
    .pool
.endregion

; Append the command to the common table (the media-specific tables already
; link here). The factory/bootstrap table is separate.
.org 0x1A7000
    .dw 0x00000400, Jb7CommandTable

; Include C0 in the native READ DMA setup. r0 is zero from the stock
; prefix and is still used by the original register write at 0x186BA.
.org 0x0186A4
.area 16
    cmp r1, #0x28
    beq 0x0186B4
    cmp r1, #0xA8
    beq 0x0186B4
    cmp r1, #0xBE
    beq 0x0186B4
    cmp r1, #0xC0
    bne 0x0186BE
.endarea

.org 0x1A6996 ; standard INQUIRY byte 74
    .ascii "OmniDrive"
    .d8 VersionMajor, VersionMinor, VersionPatch

; DVD-ROM (including Nintendo) and BD ordinary-read guards.
.org 0x1A7124
    .dw DVDReadCmdHook + 1
.org 0x1A712C
    .dw DVDReadCmdHook + 1
.org 0x1A7134
    .dw DVDReadCmdHook + 1
.org 0x1A714C ; DVD READ CAPACITY: probe XGD once after recognition
    .dw Mt1939DVDReadCapacityHook + 1
.org 0x1A7394
    .dw BDReadCmdHook + 1
.org 0x1A739C
    .dw BDReadCmdHook + 1

.org 0x0CC206
    bl Jb7DVDCharacteristicsHook
.org 0x0CC894
    mov r0, #1 ; retain the NR/RVT-R control-data fallback
.org 0x0A4CF6
    bl Mt1939ReadDVDTOCHook
.org 0x0A46A2
    bl Mt1939SetBDCharacteristicsHook

; DVD/RAM lead-out: retain the layer-selection and hardware setup below.
.org 0x19735E
    b 0x197436
.org 0x19739E
    nop
.org 0x1973B4
    nop
.org 0x1973C2
    nop
.org 0x1973D6
    nop
.org 0x1973E8
    nop
.org 0x1973F8
    nop
.org 0x197D08
    b 0x197DCE ; BD lead-out

.org 0x17205C
    cmp r2, #6 ; allow CD lead-out (track type 5)
.org 0x19AC38
    nop ; negative lead-in addresses have a sign byte
.org 0x19AC48
    nop
.org 0x19ACE2
    nop
.org 0x19ACFC
    nop
.org 0x19AC02
    b 0x19AC08

; Configure descrambling at native read-mode selection (BD/DVD/DVD-RAM).
.org 0x0A7728
    bl ChangeDiscRWModeHook
.org 0x197E74
    nop
.org 0x197E78
    bl ChangeDiscRWModeHook
.org 0x19C692
    bl ChangeDiscRWModeHook
.org 0x19EC5E
    bl ChangeDiscRWModeHook
.org 0x19C638
    bl Mt1939DVDMinusReadCheckHook
.org 0x19C41E
    bl Mt1939DVDMinusReadCheckHook

.org 0x198948
    bl SetErrorModeHook
.org 0x19C9B6
    bl SetErrorModeHook
.org 0x19EDA6
    bl SetErrorModeHook
.org 0x19CD0E
    bl Jb7RestartDVDReadHook
.org 0x1981B0
    bl Jb7RestartBDReadHook

; Permit empty/unknown DI to reach the BD-ROM case (Wii U).
.org 0x10ABFE
    nop
.org 0x10AC04
    b 0x10AC26
.org 0x10AC98
    nop

.close

; net.asm - the Wi-Fi example's 2600 program: three characters on a colour,
; both the firmware's. PAL unless NTSC=1 is defined. Uses no include file.
;
; It counts its frames at $82-$83 (low byte first) and keeps $A5 at $80. The
; firmware (firmware/main.c has the same addresses) writes, and each frame
; shows:
;
;   $FF00  the background's colour
;   $FF10  PF0 of each of the five rows, the last row first; then PF1, PF2
;
; Copyright (C) 2026 GOODDATA LABS SL
; SPDX-License-Identifier: GPL-3.0-or-later
        processor 6502

        IFNCONST NTSC
NTSC    = 0
        ENDIF
        IF NTSC
VBLANK_LINES = 37
MARGIN_LINES = 56               ; above and below the word: 192 in all
OVERSCAN_LINES = 30
        ELSE
VBLANK_LINES = 45
MARGIN_LINES = 74               ; 228
OVERSCAN_LINES = 36
        ENDIF
ROW_LINES = 16                  ; five rows

VSYNC   = $00
VBLANK  = $01
WSYNC   = $02
COLUPF  = $08
COLUBK  = $09
PF0     = $0D
PF1     = $0E
PF2     = $0F
STATUS  = $80
FRAMES  = $82

        ORG $F000
start   sei
        cld
        ldx #$FF
        txs
        inx
        txa
clear   sta $00,x               ; the TIA's registers and the RAM
        inx
        bne clear
        lda #$A5
        sta STATUS
        lda #$0E
        sta COLUPF

frame   lda #2
        sta WSYNC
        sta VBLANK
        sta VSYNC
        sta WSYNC
        sta WSYNC
        sta WSYNC
        lda #0
        sta VSYNC
        lda colour
        sta COLUBK
        ldx #VBLANK_LINES
top     sta WSYNC
        dex
        bne top
        stx VBLANK

        ldx #MARGIN_LINES
above   sta WSYNC
        dex
        bne above
        ldy #4                  ; the word's rows, the last one first
row     ldx #ROW_LINES
line    sta WSYNC
        lda pf0,y
        sta PF0
        lda pf1,y
        sta PF1
        lda pf2,y
        sta PF2
        dex
        bne line
        dey
        bpl row
        ldx #MARGIN_LINES
        lda #0
        sta WSYNC
        sta PF0
        sta PF1
        sta PF2
        dex
below   sta WSYNC
        dex
        bne below

        sta WSYNC
        lda #2
        sta VBLANK
        ldx #OVERSCAN_LINES-2   ; one line before it, one at frame
bottom  sta WSYNC
        dex
        bne bottom
        inc FRAMES
        bne again
        inc FRAMES+1
again   jmp frame

        ORG $FF00
colour  .byte $00

        ORG $FF10
pf0     ds 5
pf1     ds 5
pf2     ds 5

        ORG $FFFC
        .word start
        .word start

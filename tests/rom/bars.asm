; bars.asm - a still picture for checking a run: every line of the screen has
; its own colour, with a playfield pattern that changes every 16 lines.
; PAL unless NTSC=1 is defined. Uses no include file.
;
; It counts its frames at $82-$83 (low byte first) and keeps $A5 at $80.
;
; Copyright (C) 2026 GOODDATA LABS SL
; SPDX-License-Identifier: GPL-3.0-or-later
        processor 6502

        IFNCONST NTSC
NTSC    = 0
        ENDIF
        IF NTSC
VBLANK_LINES = 37
SCREEN_LINES = 192
OVERSCAN_LINES = 30
        ELSE
VBLANK_LINES = 45
SCREEN_LINES = 228
OVERSCAN_LINES = 36
        ENDIF

VSYNC   = $00
VBLANK  = $01
WSYNC   = $02
COLUPF  = $08
COLUBK  = $09
CTRLPF  = $0A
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
        lda #1
        sta CTRLPF              ; the right half mirrors the left

frame   lda #2
        sta WSYNC
        sta VBLANK
        sta VSYNC
        sta WSYNC
        sta WSYNC
        sta WSYNC
        lda #0
        sta VSYNC
        ldx #VBLANK_LINES
top     sta WSYNC
        dex
        bne top
        stx VBLANK

        ldy #SCREEN_LINES
line    sta WSYNC
        sty COLUBK
        tya
        eor #$88
        sta COLUPF
        tya
        lsr
        lsr
        lsr
        lsr
        tax
        lda pattern,x
        sta PF0
        sta PF1
        sta PF2
        dey
        bne line

        sta WSYNC
        lda #2
        sta VBLANK
        ldx #OVERSCAN_LINES-2   ; one line before it, one at frame
bottom  sta WSYNC
        dex
        bne bottom
        inc FRAMES
        bne frame
        inc FRAMES+1
        jmp frame

pattern .byte $00,$18,$3C,$7E,$FF,$E7,$C3,$81,$00,$AA,$55,$F0,$0F,$CC,$33

        ORG $FFFC
        .word start
        .word start

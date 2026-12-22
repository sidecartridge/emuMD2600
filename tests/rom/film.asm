; film.asm - sound and picture that change together, for checking a
; recording: every 16 frames a tone and a bright screen, then 16 dark ones
; with no sound. The frames are counted at $81. Uses no include file.
;
; Copyright (C) 2026 GOODDATA LABS SL
; SPDX-License-Identifier: GPL-3.0-or-later
        processor 6502
VSYNC   = $00
VBLANK  = $01
WSYNC   = $02
COLUBK  = $09
AUDC0   = $15
AUDF0   = $17
AUDV0   = $19
STATUS  = $80
COUNT   = $81

        ORG $F000
start   sei
        cld
        ldx #$FF
        txs
        lda #0
        sta VBLANK
        sta COUNT
        sta AUDV0
        lda #4                  ; a square wave
        sta AUDC0
        lda #15
        sta AUDF0
        lda #$A5
        sta STATUS

frame   lda #2
        sta WSYNC
        sta VSYNC
        sta WSYNC
        sta WSYNC
        inc COUNT
        lda COUNT
        and #16
        beq dark
        lda #$0E
dark    sta COLUBK
        sta AUDV0
        sta WSYNC
        lda #0
        sta VSYNC
        ldx #0                  ; LINES in all, 4 of them above
lines   sta WSYNC
        dex
        bne lines
        ldx #LINES-260
rest    sta WSYNC
        dex
        bne rest
        jmp frame

        ORG $FFFC
        .word start
        .word start

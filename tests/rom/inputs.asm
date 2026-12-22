; inputs.asm - what the 6507 reads of the joysticks and the switches in each
; frame, for checking a run's script. The RAM has the frames counted at $81
; and, from $90, a ring of the last 16 frames: SWCHA, SWCHB, INPT4, INPT5.
; Uses no include file.
;
; Copyright (C) 2026 GOODDATA LABS SL
; SPDX-License-Identifier: GPL-3.0-or-later
        processor 6502
VSYNC   = $00
VBLANK  = $01
WSYNC   = $02
INPT4   = $0C
INPT5   = $0D
SWCHA   = $0280
SWCHB   = $0282
STATUS  = $80
COUNT   = $81
RING    = $90

        ORG $F000
start   sei
        cld
        ldx #$FF
        txs
        lda #0
        sta $0281               ; the joysticks' port reads
        sta COUNT
        lda #$A5
        sta STATUS

frame   lda #2
        sta WSYNC
        sta VSYNC
        sta WSYNC
        sta WSYNC
        sta WSYNC
        lda #0
        sta VSYNC

        lda COUNT
        and #15
        asl
        asl
        tax
        lda SWCHA
        sta RING,x
        lda SWCHB
        sta RING+1,x
        lda INPT4
        and #$80                ; the rest is the bus's
        sta RING+2,x
        lda INPT5
        and #$80
        sta RING+3,x
        inc COUNT

        ldx #0                  ; 312 lines in all, 3 of them above
lines   sta WSYNC
        dex
        bne lines
        ldx #52
rest    sta WSYNC
        dex
        bne rest
        jmp frame

        ORG $FFFC
        .word start
        .word start

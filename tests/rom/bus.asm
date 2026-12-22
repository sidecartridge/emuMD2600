; bus.asm - one of each kind of bus cycle, for checking what the cartridge
; port shows. tests/plugin/probe.c serves it, and answers three addresses in
; its own way: it pulls low the write to $90 (bus stuffing), it drives
; nothing at $F800, drives $3C at $F900, and only the low half at $FA00.
; What the 6507 got is left in the RAM from $82. Uses no include file.
;
; Copyright (C) 2026 GOODDATA LABS SL
; SPDX-License-Identifier: GPL-3.0-or-later
        processor 6502
VSYNC   = $00
VBLANK  = $01
WSYNC   = $02
STATUS  = $80
COUNT   = $81
STUFFED = $90

        ORG $F000
start   sei
        cld
        ldx #$FF
        txs
        lda #$12
        sta COUNT
        inc COUNT               ; read, write back, write: $82 gets the $13
        lda COUNT
        sta $82
        ldx #$10
        lda table-8,x           ; crosses a page: a dummy read before it
        sta $83
        lda #$FF
        sta STUFFED             ; the board pulls it down to $0F
        lda STUFFED
        sta $84
        lda $F800               ; nobody drives: the last byte, the $F8
        sta $85
        lda $F900
        sta $86
        lda $1900               ; the same address: the port has 13 lines
        sta $87
        lda $FA00               ; $F- left by the address, -5 by the board
        sta $88
        lda #$5A
        pha                     ; the stack is on page 1
        lda #0
        pla
        sta $89
        sta $F700               ; a write where the board might drive
        sta WSYNC               ; the 6507 stops until the line ends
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
        ldx #0
wait    sta WSYNC
        dex
        bne wait
        sta WSYNC
        sta WSYNC
        jmp frame

        ORG $F3FC
table   .byte $11,$22,$33,$44,$55,$66,$77,$88
        .byte $99               ; $F404

        ORG $FFFC
        .word start
        .word start

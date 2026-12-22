; cart.asm - a 2600 program that checks its cartridge each frame: the banks it
; switches to, and the answer to a byte it sends. The firmware (cart.c) puts
; the same 4 KB in each bank, and then writes what differs. PAL unless NTSC=1
; is defined. Uses no include file.
;
;   $FFF4-$FFFB  a read switches to bank 0-7
;   $FFE0, $F800 the bank's number, and its complement
;   $FFE1        the board's answer to the last byte: the byte EOR $5A
;   $FFE3        what a read of $FFF4-$FFFB gives
;   $FFE2        how many banks there are: 0, do not switch
;   $FD00-$FDFF  a read sends the board the low byte of the address
;   $FA00-$FAFF  the same for the inputs, three a frame after the byte above:
;                SWCHA; INPT5's bit 7 and INPT4's in bit 6; SWCHB
;
; $80 has $A5, or $5A once something was wrong: $81 says what (1 a bank, 2 an
; answer). $82-$83 count the frames, low byte first.
;
; Copyright (C) 2026 GOODDATA LABS SL
; SPDX-License-Identifier: GPL-3.0-or-later
        processor 6502

        IFNCONST NTSC
NTSC    = 0
        ENDIF
        IF NTSC
PICTURE_LINES = 224             ; 262 in all
        ELSE
PICTURE_LINES = 274             ; 312
        ENDIF

VSYNC   = $00
VBLANK  = $01
WSYNC   = $02
COLUBK  = $09
INPT4   = $0C
INPT5   = $0D
SWCHA   = $280
SWCHB   = $282
INTIM   = $284
TIM64T  = $296

STATUS  = $80
STICKY  = $81
FRAMES  = $82
SEND    = $84
EXPECT  = $85
TMP     = $86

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

frame   lda #2
        sta WSYNC
        sta VBLANK
        sta VSYNC
        sta WSYNC
        sta WSYNC
        sta WSYNC
        lda #0
        sta VSYNC
        lda #40                 ; 2,560 cycles: more than the checks take
        sta TIM64T

        lda $FFE2
        beq sending
        ldx #7                  ; the banks in the order 3 6 1 4 7 2 5 0
bank    stx TMP
        txa
        asl
        asl
        clc
        adc TMP
        and #7
        tay
        lda $FFF4,y
        cmp $FFE3
        bne wrong
        cpy $FFE0
        bne wrong
        tya
        eor #$FF
        cmp $F800
        beq right
wrong   lda #1
        ora STICKY
        sta STICKY
right   dex
        bpl bank

sending lda FRAMES              ; nothing was sent before the first
        ora FRAMES+1
        beq send
        lda $FFE1
        cmp EXPECT
        beq send
        lda #2
        ora STICKY
        sta STICKY
send    inc SEND
        ldx SEND
        txa
        eor #$5A
        sta EXPECT
        lda $FD00,x

        ldx SWCHA
        lda $FA00,x
        lda INPT4
        and #$80
        lsr
        sta TMP
        lda INPT5
        and #$80
        ora TMP
        tax
        lda $FA00,x
        ldx SWCHB
        lda $FA00,x

        ldy #$A5
        ldx #$54                ; green
        lda STICKY
        beq good
        ldy #$5A
        ldx #$64                ; red
good    sty STATUS
        stx COLUBK
        inc FRAMES
        bne wait
        inc FRAMES+1
wait    lda INTIM
        bne wait
        sta WSYNC
        sta VBLANK
        ldx #PICTURE_LINES/2
lines   sta WSYNC
        sta WSYNC
        dex
        bne lines
        jmp frame

        ORG $FFFC
        .word start
        .word start

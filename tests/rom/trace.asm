; trace.asm - each kind of access that the 6507 makes, for checking a trace:
; tests/trace_test.py has the list of them, cycle by cycle, up to `frame`.
; The BIT of $FFF8 changes the bank when two copies of this are one F8 ROM.
; Uses no include file.
;
; Copyright (C) 2026 GOODDATA LABS SL
; SPDX-License-Identifier: GPL-3.0-or-later
        processor 6502
VSYNC   = $00
WSYNC   = $02

        ORG $F000
start   ldx #$FF
        txs
        ldx #$10
        stx $81
        inc $81                 ; reads, writes it back, writes
        lda table-8,x           ; crosses a page: a dummy read before the carry
        lda table,x             ; does not
        sta.w $0080,x           ; a dummy read always
        sta $19
        sta.w $0119             ; a mirror of it
        sta $FCF8,x             ; and crossing a page too, before the carry
        jsr sub
        bit $FFF8
        bne over                ; taken
        nop
over    jmp branch
back    jmp (vector)
next    sta WSYNC               ; the 6507 stops at its next read
        nop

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

sub     rts
vector  .word next

        ORG $F100
table   .byte 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16

        ORG $F1FD
branch  bne far                 ; taken, to another page: two dummy reads
        nop
        nop
far     jmp back

        ORG $FFFC
        .word start
        .word start

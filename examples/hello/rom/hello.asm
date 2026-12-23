; hello.asm - the example's 2600 program: HELLO on a colour the firmware gives.
; PAL unless NTSC=1 is defined. Uses no include file. With BOOSTER=1 the word is
; BOOST, for examples/booster.
;
; It counts its frames at $82-$83 (low byte first) and keeps $A5 at $80. Its
; talk with the firmware (firmware/main.c has the same addresses):
;
;   $FE10  read once a frame
;   $FF00  the background's colour, read each frame
;   $FF01  not 0: leave the cartridge, as the board is about to restart
;   $FE20  read once, from RAM: the 6507 has left
;   $FF02  how long it then stays in RAM, in steps of 1,283 cycles
;
; A board that restarts serves nothing for some 8 ms. The 6507 has no reset
; line, so it waits in its RAM and then starts again by the reset vector.
;
; Copyright (C) 2026 GOODDATA LABS SL
; SPDX-License-Identifier: GPL-3.0-or-later
        processor 6502

        IFNCONST NTSC
NTSC    = 0
        ENDIF
        IFNCONST BOOSTER
BOOSTER = 0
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
AWAY    = $90                   ; the routine that waits
FRAME_MARK = $FE10
LEFT_MARK  = $FE20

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
        bit FRAME_MARK
        lda leave
        beq stay
        jmp go
stay    lda colour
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

go      lda #2
        sta VBLANK
        ldx #away_end-away-1
copy    lda away,x
        sta AWAY,x
        dex
        bpl copy
        ldy wait
        jmp AWAY
away    bit LEFT_MARK           ; its last read of the cartridge
        ldx #0
inner   dex
        bne inner
        dey
        bne inner
        jmp ($FFFC)
away_end

; The word, 20 dots wide, once in each half of the screen. Rows from the
; last to the first.
        IF BOOSTER
pf0     .byte $30,$50,$30,$50,$30
pf1     .byte $EE,$AA,$AA,$AA,$EE
pf2     .byte $27,$24,$27,$21,$77
        ELSE
pf0     .byte $50,$50,$70,$50,$50
pf1     .byte $EE,$88,$C8,$88,$E8
pf2     .byte $77,$51,$51,$51,$71
        ENDIF

        ORG $FF00
colour  .byte $00
leave   .byte $00
wait    .byte 20

        ORG $FFFC
        .word start
        .word start

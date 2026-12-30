/* Both GNU Arm and the Windows host preview link the same read-only data. */
.section .rodata
.balign 4
.global tarot_deck
tarot_deck:
.incbin "Code/Tarot/deck.dat"
.balign 4
.global tarot_titles
tarot_titles:
.incbin "Code/Tarot/titles.flc4"
tarot_titles_end:
.balign 4
.global tarot_titles_size
tarot_titles_size:
.long tarot_titles_end-tarot_titles

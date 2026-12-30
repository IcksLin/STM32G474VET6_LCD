#include "show.h"

const MenuItem menu[ITEMS]={
    { MOVIE, "Graphics MV", 0x5ffd },
    { TAROT, "IMU Tarot",   0xe53f },
    { BENCH, "FontLab Test",0xfde9 }
};

Action Key_Update(ShowKey *k,unsigned down,uint32_t ms,Action tap,int single)
{
    if (k->raw!=down) {
        k->raw=down;
        k->changed=ms;
    }
    if (k->stable!=k->raw && ms-k->changed>=20) {
        k->stable=k->raw;
        if (k->stable) {
            k->start=ms;
            k->held=0;
            if (!single) return tap;
        } else if (single && !k->held) return tap;
    }
    if (single && k->stable && k->raw && !k->held && ms-k->start>=600) {
        k->held=1;
        return HOLD;
    }
    return IDLE;
}

/* A hold is consumed once, even if the page changes before release. */
Action Navigate(Navigation *n, Action a)
{
    if (a==HOLD) a=n->mode==HOME ? ENTER : BACK;
    if (n->mode!=HOME) {
        if (a!=BACK) return a;
        n->mode=HOME;
    } else if (a==ENTER) n->mode=menu[n->cursor].id;
    else if (a==NEXT) n->cursor=(n->cursor+1)%ITEMS;
    else if (a==PREV) n->cursor=(n->cursor+ITEMS-1)%ITEMS;
    return IDLE;
}

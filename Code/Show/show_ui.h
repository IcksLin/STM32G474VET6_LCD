#ifndef SHOW_UI_H
#define SHOW_UI_H
#include "show.h"
#include "show_mem.h"

typedef struct {
    unsigned chapter, ms, fps10;
    const uint16_t *src;
} Shot;

void mv_mesh(uint16_t *,void *,int,unsigned);
void mv_flux(uint16_t *,void *,int,unsigned);
void mv_field(uint16_t *,void *,int,unsigned);
void Film_Render(unsigned index,unsigned ms,uint16_t *dst,void *work);
void Film_Strip(const Shot *shot,int y,uint16_t *dst);
int Menu_Panel(unsigned selected,unsigned ms,int y,uint16_t *dst);
#endif

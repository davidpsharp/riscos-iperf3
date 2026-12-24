/* RISC OS port, copyright David Sharp 2026. */
#ifndef VIEW_H
#define VIEW_H
#include "canvas.h"
#include "model.h"
enum { THEME_DARK, THEME_LIGHT };
void view_draw(canvas *c, const test *t, int w, int h, int theme, const char *own, int own_port);
void view_grip(canvas *c, int w, int theme);     /* the corner to resize by: on screen only */
#endif

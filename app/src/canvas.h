/* A small drawing layer with two outputs: an anti-aliased picture for the screen, and a
   Draw file. Coordinates are OS units with the origin at the bottom left; colours &RRGGBB.
   RISC OS port, copyright David Sharp 2026. */
#ifndef CANVAS_H
#define CANVAS_H

enum { FACE_REGULAR, FACE_BOLD, FACE_LIGHT, FACES };
enum { ALIGN_LEFT, ALIGN_CENTRE, ALIGN_RIGHT };
typedef struct { float x, y; } pt;
typedef struct canvas canvas;

canvas *canvas_screen(int w, int h);           /* NULL: no memory */
canvas *canvas_drawfile(int w, int h);
void canvas_free(canvas *c);
void canvas_begin(canvas *c);                  /* before drawing, */
void canvas_end(canvas *c);                    /* and after */
void canvas_plot(canvas *c, int x, int y);     /* screen: its bottom left at x, y */
const void *canvas_file(canvas *c, int *size); /* drawfile: the finished file */

/* alpha is 0-1. The Draw file can't blend, so it mixes with `under`, what is beneath. */
void cv_box(canvas *c, float x0, float y0, float x1, float y1, float radius, unsigned col, float alpha, unsigned under);
void cv_line(canvas *c, const pt *p, int n, float width, unsigned col, float alpha, unsigned under);
void cv_dot(canvas *c, float x, float y, float r, unsigned col, float alpha, unsigned under);
/* The area below a line (its x rising) down to `base`, fading from a_top at `top` to nothing at base */
void cv_area(canvas *c, const pt *p, int n, float base, float top, unsigned col, float a_top, unsigned under);
float cv_text(canvas *c, float x, float y, int face, float size, int align, unsigned col, unsigned under, const char *s);
float cv_width(canvas *c, int face, float size, const char *s);
#endif

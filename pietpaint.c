/*
 * pietpaint.c -- a small codel editor for Piet++.
 *
 * A pencil, a fill bucket, an eyedropper and two palettes: the 64-colour
 * Piet++ space, where every channel is one of 0x00, 0x55, 0xAA, 0xFF, and the
 * classic 20-colour Piet palette. Saves and loads plain PPM (P3), one pixel
 * per codel, which is what an interpreter wants to read.
 *
 * The status bar names the command produced by the transition from the
 * previously selected colour to the current one -- in whichever dialect the
 * palette is set to -- so you can compose a program by picking colours rather
 * than by doing arithmetic in your head.
 *
 * Build (MinGW):   gcc -O2 -mwindows -o pietpaint.exe pietpaint.c -lcomdlg32
 * Build (MSVC):    cl /O2 pietpaint.c user32.lib gdi32.lib comdlg32.lib
 *
 * Public domain / CC0. Not affiliated with Microsoft Paint in any way.
 */

#include <windows.h>
#include <commdlg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#define MAX_W 512
#define MAX_H 512
#define DEF_W  32
#define DEF_H  24

#define PAL_COLS   16          /* palette is 4 rows of 16: green major, then red, then blue */
#define PAL_ROWS    4
#define SWATCH     18
#define PAL_H      (PAL_ROWS * SWATCH + 8)
#define STATUS_H   22

#define ID_NEW    101
#define ID_OPEN   102
#define ID_SAVE   103
#define ID_QUIT   104
#define ID_PENCIL 201
#define ID_FILL   202
#define ID_PICK   203
#define ID_GRID   204
#define ID_ZOOMIN 205
#define ID_ZOOMOUT 206
#define ID_PAL_PP 401
#define ID_PAL_PIET 402
#define ID_RUN    501
#define ID_INPUT  502
#define ID_NOINPUT 503
#define ID_ABOUT  301

/* ---------------------------------------------------------------- palette */

/* A codel is just its colour. Both palettes are subsets of RGB, so the canvas
   stores COLORREFs and each palette knows how to read a colour back. */

static const int LEVEL[4] = { 0x00, 0x55, 0xAA, 0xFF };

#define PAL_PIETPP 0
#define PAL_PIET   1

#define C_BLACK RGB(0x00, 0x00, 0x00)
#define C_WHITE RGB(0xFF, 0xFF, 0xFF)

/* Piet++: command from the per-channel deltas, [dG & 1][dB & 3][dR & 3]. */
static const char *PP_COMMANDS[2][4][4] = {
    { { "Noop",      "Push-Int", "Push-Stack",   "Pop"     },
      { "Dup",       "Roll",     "Roll-Context", "Push-up" },
      { "Push-down", "Pull-up",  "Up",           "Down"    },
      { "Add",       "Subtract", "Multiply",     "Divide"  } },
    { { "Mod",       "Negate",   "Not",          "Greater" },
      { "Equal",     "Lesser",   "Size",         "In Int"  },
      { "In Char",   "Out Int",  "Out Char",     "Depth"   },
      { "Read",      "Write",    "Pointer",      "Toggle"  } }
};

/* Piet: command from hue and lightness change, [lightness][hue]. */
static const char *PIET_COMMANDS[3][6] = {
    { "Noop", "Add",      "Divide", "Greater", "Duplicate",  "In(char)"   },
    { "Push", "Subtract", "Mod",    "Pointer", "Roll",       "Out(number)"},
    { "Pop",  "Multiply", "Not",    "Switch",  "In(number)", "Out(char)"  }
};

/* Command identities. The name tables above are what the status bar shows;
   these are what the interpreter executes, laid out in the same shape so the
   two can be read side by side. */
enum {
    C_NOOP, C_PUSH, C_POP, C_ADD, C_SUB, C_MUL, C_DIV, C_MOD, C_NOT,
    C_GREATER, C_POINTER, C_SWITCH, C_DUP, C_ROLL, C_IN_INT, C_IN_CHAR,
    C_OUT_INT, C_OUT_CHAR, C_PUSH_STACK, C_ROLL_CTX, C_PUSH_UP, C_PUSH_DOWN,
    C_PULL_UP, C_UP, C_DOWN, C_NEGATE, C_EQUAL, C_LESSER, C_SIZE, C_DEPTH,
    C_READ, C_WRITE, C_NCOMMANDS
};

static const int PP_IDS[2][4][4] = {
    { { C_NOOP,      C_PUSH,    C_PUSH_STACK, C_POP     },
      { C_DUP,       C_ROLL,    C_ROLL_CTX,   C_PUSH_UP },
      { C_PUSH_DOWN, C_PULL_UP, C_UP,         C_DOWN    },
      { C_ADD,       C_SUB,     C_MUL,        C_DIV     } },
    { { C_MOD,       C_NEGATE,  C_NOT,        C_GREATER },
      { C_EQUAL,     C_LESSER,  C_SIZE,       C_IN_INT  },
      { C_IN_CHAR,   C_OUT_INT, C_OUT_CHAR,   C_DEPTH   },
      { C_READ,      C_WRITE,   C_POINTER,    C_SWITCH  } }
};

static const int PIET_IDS[3][6] = {
    { C_NOOP, C_ADD, C_DIV, C_GREATER, C_DUP,    C_IN_CHAR },
    { C_PUSH, C_SUB, C_MOD, C_POINTER, C_ROLL,   C_OUT_INT },
    { C_POP,  C_MUL, C_NOT, C_SWITCH,  C_IN_INT, C_OUT_CHAR }
};

/* Eighteen hues by lightness: light, normal, dark, in hue order
   red, yellow, green, cyan, blue, magenta. */
static const COLORREF PIET_PALETTE[3][6] = {
    { RGB(0xFF,0xC0,0xC0), RGB(0xFF,0xFF,0xC0), RGB(0xC0,0xFF,0xC0),
      RGB(0xC0,0xFF,0xFF), RGB(0xC0,0xC0,0xFF), RGB(0xFF,0xC0,0xFF) },
    { RGB(0xFF,0x00,0x00), RGB(0xFF,0xFF,0x00), RGB(0x00,0xFF,0x00),
      RGB(0x00,0xFF,0xFF), RGB(0x00,0x00,0xFF), RGB(0xFF,0x00,0xFF) },
    { RGB(0xC0,0x00,0x00), RGB(0xC0,0xC0,0x00), RGB(0x00,0xC0,0x00),
      RGB(0x00,0xC0,0xC0), RGB(0x00,0x00,0xC0), RGB(0xC0,0x00,0xC0) }
};

static int palette_mode = PAL_PIETPP;

static int pp_level(int v)
{
    int i;
    for (i = 0; i < 4; i++) if (LEVEL[i] == v) return i;
    return -1;
}

/* Piet++ colour -> channel levels. Returns 0 if the colour is off-palette. */
static int pp_levels(COLORREF c, int *r, int *g, int *b)
{
    *r = pp_level(GetRValue(c));
    *g = pp_level(GetGValue(c));
    *b = pp_level(GetBValue(c));
    return *r >= 0 && *g >= 0 && *b >= 0;
}

/* Piet colour -> hue and lightness. Returns 0 if the colour is off-palette. */
static int piet_hl(COLORREF c, int *hue, int *light)
{
    int l, h;
    for (l = 0; l < 3; l++)
        for (h = 0; h < 6; h++)
            if (PIET_PALETTE[l][h] == c) { *hue = h; *light = l; return 1; }
    return 0;
}

/* Returns a command id, or -1 if the transition doesn't name one. */
static int command_id(COLORREF from, COLORREF to)
{
    if (from == C_BLACK || to == C_BLACK || from == C_WHITE || to == C_WHITE)
        return -1;

    if (palette_mode == PAL_PIETPP) {
        int fr, fg, fb, tr, tg, tb;
        if (!pp_levels(from, &fr, &fg, &fb) || !pp_levels(to, &tr, &tg, &tb))
            return -1;
        return PP_IDS[(tg - fg) & 1][(tb - fb) & 3][(tr - fr) & 3];
    } else {
        int fh, fl, th, tl;
        if (!piet_hl(from, &fh, &fl) || !piet_hl(to, &th, &tl))
            return -1;
        return PIET_IDS[((tl - fl) % 3 + 3) % 3][((th - fh) % 6 + 6) % 6];
    }
}

static const char *command_for(COLORREF from, COLORREF to)
{
    if (from == C_BLACK || to == C_BLACK) return "(black: wall)";
    if (from == C_WHITE || to == C_WHITE) return "(white: free zone)";

    if (palette_mode == PAL_PIETPP) {
        int fr, fg, fb, tr, tg, tb;
        if (!pp_levels(from, &fr, &fg, &fb) || !pp_levels(to, &tr, &tg, &tb))
            return "(off palette)";
        /* the high green bit is ignored */
        return PP_COMMANDS[(tg - fg) & 1][(tb - fb) & 3][(tr - fr) & 3];
    } else {
        int fh, fl, th, tl;
        if (!piet_hl(from, &fh, &fl) || !piet_hl(to, &th, &tl))
            return "(off palette)";
        return PIET_COMMANDS[((tl - fl) % 3 + 3) % 3][((th - fh) % 6 + 6) % 6];
    }
}

/* Palette geometry. Piet++ is four rows of sixteen (a row per green level,
   red changing every four swatches, blue cycling). Piet is three rows of six
   plus a fourth row holding white and black. */
static int pal_rows(void) { return 4; }
static int pal_cols(void) { return palette_mode == PAL_PIETPP ? 16 : 6; }

static int palette_at(int row, int col, COLORREF *out)
{
    if (row < 0 || col < 0 || row >= pal_rows() || col >= pal_cols()) return 0;
    if (palette_mode == PAL_PIETPP) {
        *out = RGB(LEVEL[col / 4], LEVEL[row], LEVEL[col % 4]);
        return 1;
    }
    if (row < 3) { *out = PIET_PALETTE[row][col]; return 1; }
    if (col == 0) { *out = C_WHITE; return 1; }
    if (col == 1) { *out = C_BLACK; return 1; }
    return 0;
}

/* ------------------------------------------------------------------ state */

static COLORREF canvas[MAX_H][MAX_W];
static int cw = DEF_W, ch = DEF_H;
static int zoom = 16;
static int show_grid = 1;
static int tool = ID_PENCIL;
static COLORREF cur = RGB(0x55, 0x00, 0x00);
static COLORREF prev = RGB(0x00, 0x55, 0x55);
static int hover_x = -1, hover_y = -1;
static int dirty = 0;
static char filename[MAX_PATH] = "";
static HWND hwnd_main;
static char *run_input = NULL;

static void set_colour(COLORREF c)
{
    if (c != cur) { prev = cur; cur = c; }
}

static void canvas_clear(void)
{
    int x, y;
    for (y = 0; y < MAX_H; y++)
        for (x = 0; x < MAX_W; x++)
            canvas[y][x] = C_WHITE;
}

/* -------------------------------------------------------------- flood fill */

static void fill(int x, int y, COLORREF to)
{
    COLORREF from;
    int *stack, sp = 0, cap = cw * ch;

    if (x < 0 || y < 0 || x >= cw || y >= ch) return;
    from = canvas[y][x];
    if (from == to) return;

    stack = (int *)malloc(sizeof(int) * cap);
    if (!stack) return;
    stack[sp++] = y * cw + x;

    while (sp > 0) {
        int p = stack[--sp], px = p % cw, py = p / cw;
        if (px < 0 || py < 0 || px >= cw || py >= ch) continue;
        if (canvas[py][px] != from) continue;
        canvas[py][px] = to;
        if (sp + 4 > cap) {
            cap *= 2;
            stack = (int *)realloc(stack, sizeof(int) * cap);
            if (!stack) return;
        }
        stack[sp++] = p + 1;
        stack[sp++] = p - 1;
        stack[sp++] = p + cw;
        stack[sp++] = p - cw;
    }
    free(stack);
}

/* -------------------------------------------------------------------- ppm */

static int save_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    int x, y;

    if (!f) return 0;
    fprintf(f, "P3\n# %s program, one pixel per codel\n%d %d\n255\n",
            palette_mode == PAL_PIETPP ? "Piet++" : "Piet", cw, ch);
    for (y = 0; y < ch; y++) {
        for (x = 0; x < cw; x++) {
            COLORREF c = canvas[y][x];
            fprintf(f, "%3d %3d %3d%s",
                    GetRValue(c), GetGValue(c), GetBValue(c),
                    x + 1 == cw ? "" : "  ");
        }
        fputc('\n', f);
    }
    fclose(f);
    return 1;
}

/* Reads one decimal token from a PPM, skipping whitespace and # comments. */
static int ppm_token(FILE *f, int *out)
{
    int c;
    for (;;) {
        c = fgetc(f);
        if (c == EOF) return 0;
        if (c == '#') { while (c != '\n' && c != EOF) c = fgetc(f); continue; }
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
        break;
    }
    *out = 0;
    while (c >= '0' && c <= '9') { *out = *out * 10 + (c - '0'); c = fgetc(f); }
    return 1;
}

static int nearest_level(int v)
{
    int i, best = 0, bd = 1000;
    for (i = 0; i < 4; i++) {
        int d = v - LEVEL[i];
        if (d < 0) d = -d;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

/* Is this colour exactly on the given palette? */
static int exact_on(COLORREF c, int mode)
{
    int a, b, d;
    if (c == C_BLACK || c == C_WHITE) return 1;
    if (mode == PAL_PIETPP) return pp_levels(c, &a, &b, &d);
    return piet_hl(c, &a, &b);
}

/* Nearest colour on the active palette, by squared RGB distance. */
static COLORREF snap(int r, int g, int b)
{
    if (palette_mode == PAL_PIETPP)
        return RGB(LEVEL[nearest_level(r)], LEVEL[nearest_level(g)], LEVEL[nearest_level(b)]);
    else {
        COLORREF best = C_WHITE;
        long bd = -1;
        int l, h, i;
        COLORREF cand;
        for (i = 0; i < 20; i++) {
            if (i < 18) { l = i / 6; h = i % 6; cand = PIET_PALETTE[l][h]; }
            else cand = (i == 18) ? C_WHITE : C_BLACK;
            {
                long dr = r - GetRValue(cand), dg = g - GetGValue(cand), db = b - GetBValue(cand);
                long d = dr * dr + dg * dg + db * db;
                if (bd < 0 || d < bd) { bd = d; best = cand; }
            }
        }
        return best;
    }
}

static int load_ppm(const char *path, int *snapped, int *switched)
{
    FILE *f = fopen(path, "rb");
    int w, h, maxv, x, y, c1, c2, c3;
    int n_pp = 0, n_piet = 0, want;

    *snapped = 0;
    *switched = 0;
    if (!f) return 0;
    if (fgetc(f) != 'P' || fgetc(f) != '3') { fclose(f); return 0; }
    if (!ppm_token(f, &w) || !ppm_token(f, &h) || !ppm_token(f, &maxv)) { fclose(f); return 0; }
    if (w < 1 || h < 1 || w > MAX_W || h > MAX_H) { fclose(f); return 0; }

    /* First pass: store the colours as they are and see which palette they
       belong to, so opening a Piet file doesn't get rounded onto the Piet++
       palette (which would quietly destroy the program). */
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            int r, g, b;
            COLORREF c;
            if (!ppm_token(f, &c1) || !ppm_token(f, &c2) || !ppm_token(f, &c3)) {
                fclose(f); return 0;
            }
            r = c1 * 255 / (maxv ? maxv : 255);
            g = c2 * 255 / (maxv ? maxv : 255);
            b = c3 * 255 / (maxv ? maxv : 255);
            c = RGB(r, g, b);
            canvas[y][x] = c;
            if (exact_on(c, PAL_PIETPP)) n_pp++;
            if (exact_on(c, PAL_PIET)) n_piet++;
        }
    }
    fclose(f);
    cw = w; ch = h;

    /* Prefer the palette that explains more of the image; a tie keeps the
       current one, since black and white fit both. */
    want = (n_piet > n_pp) ? PAL_PIET : (n_pp > n_piet ? PAL_PIETPP : palette_mode);
    if (want != palette_mode) {
        palette_mode = want;
        *switched = 1;
        if (palette_mode == PAL_PIET) { cur = RGB(0xFF, 0x00, 0x00); prev = RGB(0xFF, 0xFF, 0x00); }
        else { cur = RGB(0x55, 0x00, 0x00); prev = RGB(0x00, 0x55, 0x55); }
    }

    /* Second pass: anything still off the chosen palette gets snapped. */
    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            COLORREF got = snap(GetRValue(canvas[y][x]), GetGValue(canvas[y][x]),
                                GetBValue(canvas[y][x]));
            if (got != canvas[y][x]) *snapped = 1;
            canvas[y][x] = got;
        }
    }
    return 1;
}

/* ----------------------------------------------------------- interpreter */

/* Values on a stack are either numbers or nested stacks (Piet++ only). */
typedef struct Stack Stack;
typedef struct {
    int is_stack;
    long num;
    Stack *sub;
} Value;

struct Stack {
    Value *v;
    int n, cap;
    Stack *parent;
};

static Stack *stack_new(Stack *parent)
{
    Stack *s = (Stack *)calloc(1, sizeof(Stack));
    if (s) s->parent = parent;
    return s;
}

static void stack_free(Stack *s)
{
    int i;
    if (!s) return;
    for (i = 0; i < s->n; i++)
        if (s->v[i].is_stack) stack_free(s->v[i].sub);
    free(s->v);
    free(s);
}

static int stack_push(Stack *s, Value v)
{
    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 16;
        Value *nv = (Value *)realloc(s->v, sizeof(Value) * cap);
        if (!nv) return 0;
        s->v = nv;
        s->cap = cap;
    }
    s->v[s->n++] = v;
    return 1;
}

static Value make_num(long n)
{
    Value v;
    v.is_stack = 0;
    v.num = n;
    v.sub = NULL;
    return v;
}

/* Interpreter state, kept in one struct so a run leaves nothing behind. */
typedef struct {
    Stack *root;
    Stack *sp;
    int dp, cc;
    int x, y;
    char *out;
    int out_n, out_cap;
    const char *in;
    int in_pos;
    long steps;
    int halted;
} Run;

static void emit(Run *r, const char *fmt, ...)
{
    char tmp[64];
    int len;
    va_list ap;
    va_start(ap, fmt);
    len = vsprintf(tmp, fmt, ap);
    va_end(ap);
    if (r->out_n + len + 1 > r->out_cap) {
        int cap = r->out_cap ? r->out_cap * 2 : 4096;
        char *no;
        while (r->out_n + len + 1 > cap) cap *= 2;
        no = (char *)realloc(r->out, cap);
        if (!no) return;
        r->out = no;
        r->out_cap = cap;
    }
    memcpy(r->out + r->out_n, tmp, len);
    r->out_n += len;
    r->out[r->out_n] = 0;
}

/* --- colour classification for the running dialect ---------------------- */

static int cell_black(int x, int y)
{
    if (x < 0 || y < 0 || x >= cw || y >= ch) return 1;
    return canvas[y][x] == C_BLACK;
}

static int cell_white(int x, int y)
{
    int a, b, c;
    if (x < 0 || y < 0 || x >= cw || y >= ch) return 0;
    if (canvas[y][x] == C_BLACK) return 0;      /* black is a wall, not a free zone */
    if (canvas[y][x] == C_WHITE) return 1;
    /* anything off the palette counts as white, as the Piet spec allows */
    if (palette_mode == PAL_PIETPP) return !pp_levels(canvas[y][x], &a, &b, &c);
    return !piet_hl(canvas[y][x], &a, &b);
}

/* --- block geometry ----------------------------------------------------- */

static int blk_mark[MAX_H][MAX_W];
static int blk_stamp = 0;

/* Flood fills the block containing (x,y), returning its size and the extreme
   codel for the current DP/CC. */
static int block_scan(int x, int y, int dp, int cc, int *ex, int *ey)
{
    static int qx[MAX_W * MAX_H], qy[MAX_W * MAX_H];
    int head = 0, tail = 0, size = 0;
    COLORREF col = canvas[y][x];
    int dx = 0, dy = 0, sx = 0, sy = 0, side;
    long bestd = 0, bests = 0;

    switch (dp) {
    case 0: dx = 1; break;
    case 1: dy = 1; break;
    case 2: dx = -1; break;
    default: dy = -1; break;
    }
    side = (dp + (cc == 0 ? 3 : 1)) % 4;
    switch (side) {
    case 0: sx = 1; break;
    case 1: sy = 1; break;
    case 2: sx = -1; break;
    default: sy = -1; break;
    }

    *ex = x; *ey = y;
    blk_stamp++;
    qx[tail] = x; qy[tail] = y; tail++;
    blk_mark[y][x] = blk_stamp;

    while (head < tail) {
        int px = qx[head], py = qy[head], i;
        long d, sd;
        head++;
        size++;
        d = (long)px * dx + (long)py * dy;
        sd = (long)px * sx + (long)py * sy;
        if (size == 1 || d > bestd || (d == bestd && sd > bests)) {
            if (size == 1 || d > bestd) { bestd = d; bests = sd; *ex = px; *ey = py; }
            else { bests = sd; *ex = px; *ey = py; }
        }
        for (i = 0; i < 4; i++) {
            int nx = px + (i == 0) - (i == 2);
            int ny = py + (i == 1) - (i == 3);
            if (nx < 0 || ny < 0 || nx >= cw || ny >= ch) continue;
            if (blk_mark[ny][nx] == blk_stamp) continue;
            if (canvas[ny][nx] != col) continue;
            blk_mark[ny][nx] = blk_stamp;
            qx[tail] = nx; qy[tail] = ny; tail++;
        }
    }
    return size;
}

/* --- commands ----------------------------------------------------------- */

static long pop_num(Run *r, int *ok)
{
    Stack *s = r->sp;
    *ok = 0;
    if (s->n == 0 || s->v[s->n - 1].is_stack) return 0;
    *ok = 1;
    return s->v[--s->n].num;
}

static void exec_cmd(Run *r, int cmd, int size)
{
    Stack *s = r->sp;
    int ok1, ok2;
    long a, b;

    switch (cmd) {
    case C_NOOP: case C_ROLL_CTX: case C_READ: case C_WRITE:
        break;
    case C_PUSH:
        stack_push(s, make_num(size));
        break;
    case C_POP:
        if (s->n) { if (s->v[s->n - 1].is_stack) stack_free(s->v[s->n - 1].sub); s->n--; }
        break;
    case C_ADD: case C_SUB: case C_MUL: case C_DIV: case C_MOD:
    case C_GREATER: case C_EQUAL: case C_LESSER:
        b = pop_num(r, &ok1);
        a = pop_num(r, &ok2);
        if (!ok1 || !ok2) {
            if (ok1) stack_push(s, make_num(b));
            break;
        }
        switch (cmd) {
        case C_ADD: stack_push(s, make_num(a + b)); break;
        case C_SUB: stack_push(s, make_num(a - b)); break;
        case C_MUL: stack_push(s, make_num(a * b)); break;
        case C_DIV:
            if (b == 0) { stack_push(s, make_num(a)); stack_push(s, make_num(b)); }
            else stack_push(s, make_num(a / b));
            break;
        case C_MOD:
            if (b == 0) { stack_push(s, make_num(a)); stack_push(s, make_num(b)); }
            else { long m = a % b; if (m && ((m < 0) != (b < 0))) m += b;
                   stack_push(s, make_num(m)); }
            break;
        case C_GREATER: stack_push(s, make_num(a > b ? 1 : 0)); break;
        case C_EQUAL:   stack_push(s, make_num(a == b ? 1 : 0)); break;
        default:        stack_push(s, make_num(a < b ? 1 : 0)); break;
        }
        break;
    case C_NOT:
        a = pop_num(r, &ok1);
        if (ok1) stack_push(s, make_num(a == 0 ? 1 : 0));
        break;
    case C_NEGATE:
        a = pop_num(r, &ok1);
        if (ok1) stack_push(s, make_num(-a));
        break;
    case C_POINTER:
        a = pop_num(r, &ok1);
        if (ok1) r->dp = (int)(((r->dp + a) % 4 + 4) % 4);
        break;
    case C_SWITCH:
        a = pop_num(r, &ok1);
        if (ok1) r->cc = (int)((r->cc + (a < 0 ? -a : a)) % 2);
        break;
    case C_DUP:
        if (s->n && !s->v[s->n - 1].is_stack)
            stack_push(s, make_num(s->v[s->n - 1].num));
        break;
    case C_ROLL: {
        long rolls, depth, i;
        rolls = pop_num(r, &ok1);
        depth = pop_num(r, &ok2);
        if (!ok1 || !ok2 || depth < 0 || depth > s->n) break;
        for (i = 0; i < (rolls < 0 ? -rolls : rolls); i++) {
            if (rolls > 0) {
                Value top = s->v[s->n - 1];
                memmove(&s->v[s->n - depth + 1], &s->v[s->n - depth],
                        sizeof(Value) * (depth - 1));
                s->v[s->n - depth] = top;
            } else {
                Value bot = s->v[s->n - depth];
                memmove(&s->v[s->n - depth], &s->v[s->n - depth + 1],
                        sizeof(Value) * (depth - 1));
                s->v[s->n - 1] = bot;
            }
        }
        break;
    }
    case C_PUSH_STACK: {
        Value v;
        v.is_stack = 1;
        v.num = 0;
        v.sub = stack_new(s);
        if (v.sub) stack_push(s, v);
        break;
    }
    case C_PUSH_UP:
        if (s->n && s->parent) { stack_push(s->parent, s->v[--s->n]); }
        break;
    case C_PUSH_DOWN:
        if (s->n >= 2 && s->v[s->n - 2].is_stack) {
            Value v = s->v[--s->n];
            stack_push(s->v[s->n - 1].sub, v);
        }
        break;
    case C_PULL_UP:
        if (s->n && s->v[s->n - 1].is_stack && s->v[s->n - 1].sub->n) {
            Stack *sub = s->v[s->n - 1].sub;
            stack_push(s, sub->v[--sub->n]);
        }
        break;
    case C_UP:
        if (s->parent) r->sp = s->parent;
        break;
    case C_DOWN:
        if (s->n && s->v[s->n - 1].is_stack) r->sp = s->v[s->n - 1].sub;
        break;
    case C_SIZE:
        if (s->n)
            stack_push(s, make_num(s->v[s->n - 1].is_stack
                                   ? s->v[s->n - 1].sub->n : -1));
        break;
    case C_DEPTH: {
        long d = 0;
        Stack *cur = r->sp;
        while (cur->parent) { d++; cur = cur->parent; }
        stack_push(s, make_num(d));
        break;
    }
    case C_IN_INT: {
        long v = 0;
        int sign = 1, got = 0;
        while (r->in[r->in_pos] == ' ' || r->in[r->in_pos] == '\n' ||
               r->in[r->in_pos] == '\r' || r->in[r->in_pos] == '\t') r->in_pos++;
        if (r->in[r->in_pos] == '-') { sign = -1; r->in_pos++; }
        while (r->in[r->in_pos] >= '0' && r->in[r->in_pos] <= '9') {
            v = v * 10 + (r->in[r->in_pos++] - '0');
            got = 1;
        }
        if (got) stack_push(s, make_num(sign * v));
        break;
    }
    case C_IN_CHAR:
        if (r->in[r->in_pos]) stack_push(s, make_num((unsigned char)r->in[r->in_pos++]));
        break;
    case C_OUT_INT: case C_OUT_CHAR:
        if (s->n) {
            Value v = s->v[--s->n];
            if (v.is_stack) {
                int i;
                for (i = 0; i < v.sub->n; i++)
                    if (!v.sub->v[i].is_stack) {
                        if (cmd == C_OUT_INT) emit(r, "%ld", v.sub->v[i].num);
                        else emit(r, "%c", (int)(v.sub->v[i].num & 0xFF));
                    }
                stack_free(v.sub);
            } else if (cmd == C_OUT_INT) {
                emit(r, "%ld", v.num);
            } else {
                emit(r, "%c", (int)(v.num & 0xFF));
            }
        }
        break;
    default:
        break;
    }
}

/* --- the loop ----------------------------------------------------------- */

/* Slides through white. Returns 1 and sets *nx,*ny, or 0 if the white region
   is closed -- which is how a program halts. A state is (codel, DP, CC); seeing
   one twice means the interpreter is going in circles. */
static int slide_stamp[MAX_H][MAX_W];
static unsigned char slide_bits[MAX_H][MAX_W];
static int slide_id = 0;

static int slide(Run *r, int x, int y, int *nx, int *ny)
{
    slide_id++;
    for (;;) {
        int dx = 0, dy = 0, tx, ty, bit;

        if (slide_stamp[y][x] != slide_id) {
            slide_stamp[y][x] = slide_id;
            slide_bits[y][x] = 0;
        }
        bit = 1 << (r->dp * 2 + r->cc);
        if (slide_bits[y][x] & bit) return 0;
        slide_bits[y][x] |= (unsigned char)bit;

        switch (r->dp) {
        case 0: dx = 1; break;
        case 1: dy = 1; break;
        case 2: dx = -1; break;
        default: dy = -1; break;
        }
        tx = x + dx; ty = y + dy;
        while (cell_white(tx, ty)) { x = tx; y = ty; tx += dx; ty += dy; }
        if (cell_black(tx, ty)) {
            r->cc ^= 1;
            r->dp = (r->dp + 1) % 4;
            continue;
        }
        *nx = tx; *ny = ty;
        return 1;
    }
}

#define RUN_STEP_LIMIT 20000000L

/* Runs the canvas. Caller frees *out. Returns 1 if it halted, 0 if it hit the
   step limit. */
static int interpret(const char *input, char **out, long *steps)
{
    Run r;
    int ok = 1;

    memset(&r, 0, sizeof(r));
    r.root = stack_new(NULL);
    r.sp = r.root;
    r.in = input ? input : "";

    while (!r.halted && r.steps < RUN_STEP_LIMIT) {
        int ex = 0, ey = 0, size, attempt, moved = 0;
        (void)size;
        COLORREF col = canvas[r.y][r.x];
        r.steps++;
        for (attempt = 0; attempt < 8; attempt++) {
            int dx = 0, dy = 0, nx, ny;
            size = block_scan(r.x, r.y, r.dp, r.cc, &ex, &ey);
            switch (r.dp) {
            case 0: dx = 1; break;
            case 1: dy = 1; break;
            case 2: dx = -1; break;
            default: dy = -1; break;
            }
            nx = ex + dx; ny = ey + dy;
            if (cell_black(nx, ny)) {
                if (attempt % 2 == 0) r.cc ^= 1;
                else r.dp = (r.dp + 1) % 4;
                continue;
            }
            if (cell_white(nx, ny)) {
                int lx, ly;
                if (!slide(&r, nx, ny, &lx, &ly)) { r.halted = 1; moved = 1; break; }
                r.x = lx; r.y = ly;
                moved = 1;
                break;
            }
            {
                int cmd = command_id(col, canvas[ny][nx]);
                if (cmd >= 0) exec_cmd(&r, cmd, size);
                r.x = nx; r.y = ny;
                moved = 1;
                break;
            }
        }
        if (!moved) r.halted = 1;
    }

    if (r.steps >= RUN_STEP_LIMIT) ok = 0;
    stack_free(r.root);
    *out = r.out ? r.out : NULL;
    *steps = r.steps;
    return ok;
}

/* ------------------------------------------------------------------- paint */

static void draw_status(HDC dc, RECT *rc)
{
    char buf[256];
    char where[32] = "";
    RECT bar = *rc;
    HBRUSH bg = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));

    bar.top = bar.bottom - STATUS_H;
    FillRect(dc, &bar, bg);
    DeleteObject(bg);

    if (hover_x >= 0)
        sprintf(where, "(%d,%d)  ", hover_x, hover_y);

    sprintf(buf, "%s%s   #%02X%02X%02X -> #%02X%02X%02X = %s   %dx%d",
            where,
            palette_mode == PAL_PIETPP ? "Piet++" : "Piet",
            GetRValue(prev), GetGValue(prev), GetBValue(prev),
            GetRValue(cur), GetGValue(cur), GetBValue(cur),
            command_for(prev, cur), cw, ch);

    SetBkMode(dc, TRANSPARENT);
    TextOutA(dc, bar.left + 6, bar.top + 4, buf, (int)strlen(buf));
}

static void draw_palette(HDC dc, RECT *rc)
{
    int row, col;
    RECT bar = *rc;
    HBRUSH bg = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));

    bar.top = bar.bottom - STATUS_H - PAL_H;
    bar.bottom = bar.bottom - STATUS_H;
    FillRect(dc, &bar, bg);
    DeleteObject(bg);

    for (row = 0; row < pal_rows(); row++) {
        for (col = 0; col < pal_cols(); col++) {
            COLORREF c;
            RECT r;
            HBRUSH b;
            if (!palette_at(row, col, &c)) continue;
            b = CreateSolidBrush(c);
            r.left   = bar.left + 4 + col * SWATCH;
            r.top    = bar.top + 4 + row * SWATCH;
            r.right  = r.left + SWATCH - 2;
            r.bottom = r.top + SWATCH - 2;
            FillRect(dc, &r, b);
            DeleteObject(b);
            if (c == cur) {
                HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 128, 0));
                HPEN old = (HPEN)SelectObject(dc, pen);
                HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
                Rectangle(dc, r.left - 2, r.top - 2, r.right + 2, r.bottom + 2);
                SelectObject(dc, ob);
                SelectObject(dc, old);
                DeleteObject(pen);
            }
        }
    }
}

static void on_paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(hwnd, &ps);
    RECT rc;
    int x, y;

    GetClientRect(hwnd, &rc);

    for (y = 0; y < ch; y++) {
        for (x = 0; x < cw; x++) {
            RECT r;
            HBRUSH b = CreateSolidBrush(canvas[y][x]);
            r.left = x * zoom; r.top = y * zoom;
            r.right = r.left + zoom; r.bottom = r.top + zoom;
            FillRect(dc, &r, b);
            DeleteObject(b);
        }
    }

    if (show_grid && zoom >= 6) {
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(128, 128, 128));
        HPEN old = (HPEN)SelectObject(dc, pen);
        for (x = 0; x <= cw; x++) {
            MoveToEx(dc, x * zoom, 0, NULL);
            LineTo(dc, x * zoom, ch * zoom);
        }
        for (y = 0; y <= ch; y++) {
            MoveToEx(dc, 0, y * zoom, NULL);
            LineTo(dc, cw * zoom, y * zoom);
        }
        SelectObject(dc, old);
        DeleteObject(pen);
    }

    draw_palette(dc, &rc);
    draw_status(dc, &rc);
    EndPaint(hwnd, &ps);
}

/* ------------------------------------------------------------------ input */

static int palette_hit(HWND hwnd, int mx, int my, COLORREF *out)
{
    RECT rc;
    int top, row, col;

    GetClientRect(hwnd, &rc);
    top = rc.bottom - STATUS_H - PAL_H;
    if (my < top + 4) return 0;
    row = (my - top - 4) / SWATCH;
    col = (mx - 4) / SWATCH;
    return palette_at(row, col, out);
}

static void apply_tool(HWND hwnd, int mx, int my, int right)
{
    int x = mx / zoom, y = my / zoom;

    if (x < 0 || y < 0 || x >= cw || y >= ch) return;

    if (right || tool == ID_PICK) {
        set_colour(canvas[y][x]);
    } else if (tool == ID_FILL) {
        fill(x, y, cur);
        dirty = 1;
    } else {
        canvas[y][x] = cur;
        dirty = 1;
    }
    InvalidateRect(hwnd, NULL, FALSE);
}

static void do_save(HWND hwnd)
{
    OPENFILENAMEA ofn;
    char path[MAX_PATH];

    strcpy(path, filename[0] ? filename : "program.ppm");
    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = "Portable pixmap (*.ppm)\0*.ppm\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = "ppm";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

    if (GetSaveFileNameA(&ofn)) {
        if (save_ppm(path)) {
            strcpy(filename, path);
            dirty = 0;
        } else {
            MessageBoxA(hwnd, "Could not write that file.", "Save", MB_ICONERROR);
        }
    }
}

static void do_open(HWND hwnd)
{
    OPENFILENAMEA ofn;
    char path[MAX_PATH] = "";
    int snapped = 0, switched = 0;

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = "Portable pixmap (*.ppm)\0*.ppm\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

    if (GetOpenFileNameA(&ofn)) {
        if (load_ppm(path, &snapped, &switched)) {
            strcpy(filename, path);
            dirty = 0;
            if (switched) {
                CheckMenuRadioItem(GetMenu(hwnd), ID_PAL_PP, ID_PAL_PIET,
                                   palette_mode == PAL_PIETPP ? ID_PAL_PP : ID_PAL_PIET,
                                   MF_BYCOMMAND);
                MessageBoxA(hwnd,
                            palette_mode == PAL_PIET
                              ? "This is a classic Piet program; the palette has been "
                                "switched to Piet."
                              : "This is a Piet++ program; the palette has been switched "
                                "to Piet++.",
                            "Open", MB_ICONINFORMATION);
            }
            if (snapped)
                MessageBoxA(hwnd,
                            "Some colours were not on the Piet++ palette and have been "
                            "snapped to the nearest level.", "Open", MB_ICONINFORMATION);
            InvalidateRect(hwnd, NULL, TRUE);
        } else {
            MessageBoxA(hwnd, "That is not a plain (P3) PPM this editor can read.",
                        "Open", MB_ICONERROR);
        }
    }
}

static void do_run(HWND hwnd)
{
    char *out = NULL;
    long steps = 0;
    int halted;
    char *msg;
    size_t n;

    HCURSOR old = SetCursor(LoadCursor(NULL, IDC_WAIT));
    halted = interpret(run_input, &out, &steps);
    SetCursor(old);

    n = (out ? strlen(out) : 0);
    if (n > 8000) { out[8000] = 0; n = 8000; }

    msg = (char *)malloc(n + 256);
    if (!msg) { free(out); return; }

    if (n == 0)
        sprintf(msg, "(no output)\n\n%s after %ld steps.",
                halted ? "Halted" : "Stopped at the step limit", steps);
    else
        sprintf(msg, "%s%s\n\n%s after %ld steps.",
                out, n == 8000 ? "\n...(truncated)" : "",
                halted ? "Halted" : "Stopped at the step limit", steps);

    MessageBoxA(hwnd, msg,
                palette_mode == PAL_PIETPP ? "Run (Piet++)" : "Run (Piet)",
                halted ? MB_ICONINFORMATION : MB_ICONWARNING);
    free(msg);
    free(out);
}

static void do_set_input(HWND hwnd)
{
    OPENFILENAMEA ofn;
    char path[MAX_PATH] = "";
    FILE *f;
    long len;

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = "Text files (*.txt)\0*.txt\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameA(&ofn)) return;

    f = fopen(path, "rb");
    if (!f) { MessageBoxA(hwnd, "Could not read that file.", "Input", MB_ICONERROR); return; }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0 || len > (1L << 20)) { fclose(f);
        MessageBoxA(hwnd, "That file is too large to use as input.", "Input", MB_ICONERROR);
        return; }
    free(run_input);
    run_input = (char *)malloc((size_t)len + 1);
    if (!run_input) { fclose(f); return; }
    len = (long)fread(run_input, 1, (size_t)len, f);
    run_input[len] = 0;
    fclose(f);
    {
        char note[MAX_PATH + 64];
        sprintf(note, "%ld bytes will be fed to the input commands.", len);
        MessageBoxA(hwnd, note, "Input", MB_ICONINFORMATION);
    }
}

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        int mx = LOWORD(lp), my = HIWORD(lp);
        COLORREF c;
        if (palette_hit(hwnd, mx, my, &c)) {
            set_colour(c);
            InvalidateRect(hwnd, NULL, FALSE);
        } else {
            apply_tool(hwnd, mx, my, msg == WM_RBUTTONDOWN);
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        int mx = LOWORD(lp), my = HIWORD(lp);
        int x = mx / zoom, y = my / zoom;
        hover_x = (x >= 0 && x < cw && y >= 0 && y < ch) ? x : -1;
        hover_y = y;
        if (wp & MK_LBUTTON) apply_tool(hwnd, mx, my, 0);
        else if (wp & MK_RBUTTON) apply_tool(hwnd, mx, my, 1);
        else InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_NEW:
            canvas_clear();
            cw = DEF_W; ch = DEF_H;
            filename[0] = 0; dirty = 0;
            InvalidateRect(hwnd, NULL, TRUE);
            break;
        case ID_OPEN:  do_open(hwnd); break;
        case ID_SAVE:  do_save(hwnd); break;
        case ID_QUIT:  DestroyWindow(hwnd); break;
        case ID_PENCIL: case ID_FILL: case ID_PICK:
            tool = LOWORD(wp);
            CheckMenuRadioItem(GetMenu(hwnd), ID_PENCIL, ID_PICK, tool, MF_BYCOMMAND);
            break;
        case ID_RUN:
            do_run(hwnd);
            break;
        case ID_INPUT:
            do_set_input(hwnd);
            break;
        case ID_NOINPUT:
            free(run_input);
            run_input = NULL;
            break;
        case ID_PAL_PP:
        case ID_PAL_PIET:
            palette_mode = (LOWORD(wp) == ID_PAL_PP) ? PAL_PIETPP : PAL_PIET;
            CheckMenuRadioItem(GetMenu(hwnd), ID_PAL_PP, ID_PAL_PIET,
                               LOWORD(wp), MF_BYCOMMAND);
            /* keep drawing with something that exists in the new palette */
            if (palette_mode == PAL_PIET) {
                cur = RGB(0xFF, 0x00, 0x00);
                prev = RGB(0xFF, 0xFF, 0x00);
            } else {
                cur = RGB(0x55, 0x00, 0x00);
                prev = RGB(0x00, 0x55, 0x55);
            }
            InvalidateRect(hwnd, NULL, TRUE);
            break;
        case ID_GRID:
            show_grid = !show_grid;
            CheckMenuItem(GetMenu(hwnd), ID_GRID, show_grid ? MF_CHECKED : MF_UNCHECKED);
            InvalidateRect(hwnd, NULL, TRUE);
            break;
        case ID_ZOOMIN:
            if (zoom < 64) zoom *= 2;
            InvalidateRect(hwnd, NULL, TRUE);
            break;
        case ID_ZOOMOUT:
            if (zoom > 2) zoom /= 2;
            InvalidateRect(hwnd, NULL, TRUE);
            break;
        case ID_ABOUT:
            MessageBoxA(hwnd,
                        "A codel editor for Piet and Piet++.\n\n"
                        "Left click paints, right click picks up a colour, and the status "
                        "bar names the command that the last colour change would perform "
                        "in the dialect the palette is set to.\n\n"
                        "Run (F5) interprets the canvas in that dialect and shows "
                        "what it printed.\n\n"
                        "Saves plain PPM (P3), one pixel per codel.",
                        "About", MB_ICONINFORMATION);
            break;
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        on_paint(hwnd);
        return 0;
    case WM_CLOSE:
        if (dirty && MessageBoxA(hwnd, "Discard unsaved changes?", "Piet Paint",
                                 MB_OKCANCEL | MB_ICONQUESTION) != IDOK)
            return 0;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static HMENU build_menu(void)
{
    HMENU bar = CreateMenu();
    HMENU file = CreatePopupMenu();
    HMENU tools = CreatePopupMenu();
    HMENU pal = CreatePopupMenu();
    HMENU run = CreatePopupMenu();
    HMENU help = CreatePopupMenu();

    AppendMenuA(file, MF_STRING, ID_NEW, "&New\tCtrl+N");
    AppendMenuA(file, MF_STRING, ID_OPEN, "&Open PPM...\tCtrl+O");
    AppendMenuA(file, MF_STRING, ID_SAVE, "&Save as PPM...\tCtrl+S");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING, ID_QUIT, "E&xit");

    AppendMenuA(tools, MF_STRING, ID_PENCIL, "&Pencil");
    AppendMenuA(tools, MF_STRING, ID_FILL, "&Fill");
    AppendMenuA(tools, MF_STRING, ID_PICK, "Pick &colour");
    AppendMenuA(tools, MF_SEPARATOR, 0, NULL);
    AppendMenuA(tools, MF_STRING | MF_CHECKED, ID_GRID, "Show &grid");
    AppendMenuA(tools, MF_STRING, ID_ZOOMIN, "Zoom &in\t+");
    AppendMenuA(tools, MF_STRING, ID_ZOOMOUT, "Zoom &out\t-");

    AppendMenuA(run, MF_STRING, ID_RUN, "&Run\tF5");
    AppendMenuA(run, MF_SEPARATOR, 0, NULL);
    AppendMenuA(run, MF_STRING, ID_INPUT, "Set &input from file...");
    AppendMenuA(run, MF_STRING, ID_NOINPUT, "&Clear input");

    AppendMenuA(pal, MF_STRING | MF_CHECKED, ID_PAL_PP, "Piet&++ (64 colours)");
    AppendMenuA(pal, MF_STRING, ID_PAL_PIET, "&Piet (20 colours)");

    AppendMenuA(help, MF_STRING, ID_ABOUT, "&About");

    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file, "&File");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)tools, "&Tools");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)pal, "&Palette");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)run, "&Run");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)help, "&Help");
    return bar;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev_inst, LPSTR cmdline, int show)
{
    WNDCLASSA wc;
    MSG msg;
    HACCEL accel;
    ACCEL keys[] = {
        { FVIRTKEY | FCONTROL, 'N', ID_NEW },
        { FVIRTKEY | FCONTROL, 'O', ID_OPEN },
        { FVIRTKEY | FCONTROL, 'S', ID_SAVE },
        { FVIRTKEY, VK_OEM_PLUS, ID_ZOOMIN },
        { FVIRTKEY, VK_OEM_MINUS, ID_ZOOMOUT },
        { FVIRTKEY, VK_F5, ID_RUN },
    };

    (void)prev_inst;

    canvas_clear();

    ZeroMemory(&wc, sizeof(wc));
    wc.lpfnWndProc = wndproc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_CROSS);
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "PietPaint";
    if (!RegisterClassA(&wc)) return 1;

    hwnd_main = CreateWindowA("PietPaint", "Piet Paint",
                              WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              DEF_W * 16 + 16, DEF_H * 16 + PAL_H + STATUS_H + 64,
                              NULL, build_menu(), inst, NULL);
    if (!hwnd_main) return 1;

    if (cmdline && cmdline[0]) {
        int snapped = 0, switched = 0;
        char path[MAX_PATH];
        char *p = cmdline;
        if (*p == '"') { p++; strncpy(path, p, MAX_PATH - 1); path[MAX_PATH - 1] = 0;
                         { char *q = strchr(path, '"'); if (q) *q = 0; } }
        else { strncpy(path, p, MAX_PATH - 1); path[MAX_PATH - 1] = 0; }
        if (load_ppm(path, &snapped, &switched)) {
            strcpy(filename, path);
            if (switched)
                CheckMenuRadioItem(GetMenu(hwnd_main), ID_PAL_PP, ID_PAL_PIET,
                                   palette_mode == PAL_PIETPP ? ID_PAL_PP : ID_PAL_PIET,
                                   MF_BYCOMMAND);
        }
    }

    ShowWindow(hwnd_main, show);
    UpdateWindow(hwnd_main);
    accel = CreateAcceleratorTable(keys, sizeof(keys) / sizeof(keys[0]));

    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (!TranslateAcceleratorA(hwnd_main, accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }
    }
    return (int)msg.wParam;
}

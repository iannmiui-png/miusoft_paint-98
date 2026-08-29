/*
 * pietpaint.c -- a small codel editor for Piet++.
 *
 * A pencil, a fill bucket, an eyedropper and the 64-colour Piet++ palette:
 * every channel is one of 0x00, 0x55, 0xAA, 0xFF. Saves and loads plain PPM
 * (P3), one pixel per codel, which is what a Piet++ interpreter wants to read.
 *
 * The status bar names the command produced by the transition from the
 * previously selected colour to the current one, so you can compose a program
 * by picking colours rather than by doing arithmetic in your head.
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
#define ID_ABOUT  301

/* ---------------------------------------------------------------- palette */

static const int LEVEL[4] = { 0x00, 0x55, 0xAA, 0xFF };

/* A codel is stored as three 0..3 channel levels packed r*16 + g*4 + b. */
typedef unsigned char Codel;

#define CR(c) (((c) >> 4) & 3)
#define CG(c) (((c) >> 2) & 3)
#define CB(c) ((c) & 3)
#define MKC(r, g, b) (Codel)(((r) << 4) | ((g) << 2) | (b))

#define BLACK MKC(0, 0, 0)
#define WHITE MKC(3, 3, 3)

static COLORREF codel_rgb(Codel c)
{
    return RGB(LEVEL[CR(c)], LEVEL[CG(c)], LEVEL[CB(c)]);
}

/* Command table, indexed [dG & 1][dB & 3][dR & 3]. */
static const char *COMMANDS[2][4][4] = {
    { { "Noop",      "Push-Int", "Push-Stack",   "Pop"     },
      { "Dup",       "Roll",     "Roll-Context", "Push-up" },
      { "Push-down", "Pull-up",  "Up",           "Down"    },
      { "Add",       "Subtract", "Multiply",     "Divide"  } },
    { { "Mod",       "Negate",   "Not",          "Greater" },
      { "Equal",     "Lesser",   "Size",         "In Int"  },
      { "In Char",   "Out Int",  "Out Char",     "Depth"   },
      { "Read",      "Write",    "Pointer",      "Toggle"  } }
};

static const char *command_for(Codel from, Codel to)
{
    int dr, dg, db;

    if (from == BLACK || to == BLACK) return "(black: wall)";
    if (from == WHITE || to == WHITE) return "(white: free zone)";

    dr = (CR(to) - CR(from)) & 3;
    dg = (CG(to) - CG(from)) & 1;   /* the high green bit is ignored */
    db = (CB(to) - CB(from)) & 3;
    return COMMANDS[dg][db][dr];
}

/* The palette laid out as four rows of sixteen: one row per green level, and
   within a row the red level changes every four swatches while blue cycles. */
static Codel palette_at(int row, int col)
{
    return MKC(col / 4, row, col % 4);
}

/* ------------------------------------------------------------------ state */

static Codel canvas[MAX_H][MAX_W];
static int cw = DEF_W, ch = DEF_H;
static int zoom = 16;
static int show_grid = 1;
static int tool = ID_PENCIL;
static Codel cur = MKC(1, 0, 0);
static Codel prev = MKC(0, 0, 0);
static int hover_x = -1, hover_y = -1;
static int dirty = 0;
static char filename[MAX_PATH] = "";
static HWND hwnd_main;

static void set_colour(Codel c)
{
    if (c != cur) { prev = cur; cur = c; }
}

static void canvas_clear(void)
{
    int x, y;
    for (y = 0; y < MAX_H; y++)
        for (x = 0; x < MAX_W; x++)
            canvas[y][x] = WHITE;
}

/* -------------------------------------------------------------- flood fill */

static void fill(int x, int y, Codel to)
{
    Codel from;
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
    fprintf(f, "P3\n# Piet++ program, one pixel per codel\n%d %d\n255\n", cw, ch);
    for (y = 0; y < ch; y++) {
        for (x = 0; x < cw; x++) {
            Codel c = canvas[y][x];
            fprintf(f, "%3d %3d %3d%s",
                    LEVEL[CR(c)], LEVEL[CG(c)], LEVEL[CB(c)],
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

static int load_ppm(const char *path, int *snapped)
{
    FILE *f = fopen(path, "rb");
    int w, h, maxv, x, y, c1, c2, c3;

    *snapped = 0;
    if (!f) return 0;
    if (fgetc(f) != 'P' || fgetc(f) != '3') { fclose(f); return 0; }
    if (!ppm_token(f, &w) || !ppm_token(f, &h) || !ppm_token(f, &maxv)) { fclose(f); return 0; }
    if (w < 1 || h < 1 || w > MAX_W || h > MAX_H) { fclose(f); return 0; }

    for (y = 0; y < h; y++) {
        for (x = 0; x < w; x++) {
            int r, g, b;
            if (!ppm_token(f, &c1) || !ppm_token(f, &c2) || !ppm_token(f, &c3)) {
                fclose(f); return 0;
            }
            r = nearest_level(c1 * 255 / (maxv ? maxv : 255));
            g = nearest_level(c2 * 255 / (maxv ? maxv : 255));
            b = nearest_level(c3 * 255 / (maxv ? maxv : 255));
            if (LEVEL[r] != c1 || LEVEL[g] != c2 || LEVEL[b] != c3) *snapped = 1;
            canvas[y][x] = MKC(r, g, b);
        }
    }
    fclose(f);
    cw = w; ch = h;
    return 1;
}

/* ------------------------------------------------------------------- paint */

static void draw_status(HDC dc, RECT *rc)
{
    char buf[256];
    Codel c = cur;
    RECT bar = *rc;
    HBRUSH bg = CreateSolidBrush(GetSysColor(COLOR_BTNFACE));

    bar.top = bar.bottom - STATUS_H;
    FillRect(dc, &bar, bg);
    DeleteObject(bg);

    if (hover_x >= 0)
        sprintf(buf, "(%d,%d)  #%02X%02X%02X -> #%02X%02X%02X = %s   %dx%d",
                hover_x, hover_y,
                LEVEL[CR(prev)], LEVEL[CG(prev)], LEVEL[CB(prev)],
                LEVEL[CR(c)], LEVEL[CG(c)], LEVEL[CB(c)],
                command_for(prev, c), cw, ch);
    else
        sprintf(buf, "#%02X%02X%02X -> #%02X%02X%02X = %s   %dx%d",
                LEVEL[CR(prev)], LEVEL[CG(prev)], LEVEL[CB(prev)],
                LEVEL[CR(c)], LEVEL[CG(c)], LEVEL[CB(c)],
                command_for(prev, c), cw, ch);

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

    for (row = 0; row < PAL_ROWS; row++) {
        for (col = 0; col < PAL_COLS; col++) {
            Codel c = palette_at(row, col);
            RECT r;
            HBRUSH b = CreateSolidBrush(codel_rgb(c));
            r.left   = bar.left + 4 + col * SWATCH;
            r.top    = bar.top + 4 + row * SWATCH;
            r.right  = r.left + SWATCH - 2;
            r.bottom = r.top + SWATCH - 2;
            FillRect(dc, &r, b);
            DeleteObject(b);
            if (c == cur) {
                HPEN pen = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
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
            HBRUSH b = CreateSolidBrush(codel_rgb(canvas[y][x]));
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

static int palette_hit(HWND hwnd, int mx, int my, Codel *out)
{
    RECT rc;
    int top, row, col;

    GetClientRect(hwnd, &rc);
    top = rc.bottom - STATUS_H - PAL_H;
    if (my < top + 4) return 0;
    row = (my - top - 4) / SWATCH;
    col = (mx - 4) / SWATCH;
    if (row < 0 || row >= PAL_ROWS || col < 0 || col >= PAL_COLS) return 0;
    *out = palette_at(row, col);
    return 1;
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
    int snapped = 0;

    ZeroMemory(&ofn, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = "Portable pixmap (*.ppm)\0*.ppm\0All files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;

    if (GetOpenFileNameA(&ofn)) {
        if (load_ppm(path, &snapped)) {
            strcpy(filename, path);
            dirty = 0;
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

static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN: {
        int mx = LOWORD(lp), my = HIWORD(lp);
        Codel c;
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
                        "A codel editor for Piet++.\n\n"
                        "Left click paints, right click picks up a colour, and the status "
                        "bar names the command that the last colour change would perform.\n\n"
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
        if (dirty && MessageBoxA(hwnd, "Discard unsaved changes?", "Piet++ Paint",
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

    AppendMenuA(help, MF_STRING, ID_ABOUT, "&About");

    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file, "&File");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)tools, "&Tools");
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

    hwnd_main = CreateWindowA("PietPaint", "Piet++ Paint",
                              WS_OVERLAPPEDWINDOW,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              DEF_W * 16 + 16, DEF_H * 16 + PAL_H + STATUS_H + 64,
                              NULL, build_menu(), inst, NULL);
    if (!hwnd_main) return 1;

    if (cmdline && cmdline[0]) {
        int snapped = 0;
        char path[MAX_PATH];
        char *p = cmdline;
        if (*p == '"') { p++; strncpy(path, p, MAX_PATH - 1); path[MAX_PATH - 1] = 0;
                         { char *q = strchr(path, '"'); if (q) *q = 0; } }
        else { strncpy(path, p, MAX_PATH - 1); path[MAX_PATH - 1] = 0; }
        if (load_ppm(path, &snapped)) strcpy(filename, path);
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

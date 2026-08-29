#!/usr/bin/env python3
"""piet.py -- an interpreter for Piet and Piet++.

Piet++ (https://esolangs.org/wiki/Piet%2B%2B) keeps Piet's navigation but swaps
the palette for a 4-level-per-channel colour space, picks commands from the
per-channel deltas, and gives the stack a nesting structure. This runs either
dialect; by default it looks at the image and decides which one it is.

    piet.py program.ppm
    piet.py --dialect piet hello.gif --codel-size 11
    piet.py --dialect pietpp program.png --trace
"""
import argparse
import sys

try:
    from PIL import Image
except ImportError:
    sys.exit("this needs Pillow: pip install pillow")

DIRS = {0: (1, 0), 1: (0, 1), 2: (-1, 0), 3: (0, -1)}   # right, down, left, up

# ---------------------------------------------------------------- palettes

LEVEL = {0x00: 0, 0x55: 1, 0xAA: 2, 0xFF: 3}

PIETPP_TABLE = {
    (0, 0, 0): 'noop',      (0, 1, 0): 'push_int',  (0, 2, 0): 'push_stack', (0, 3, 0): 'pop',
    (0, 0, 1): 'dup',       (0, 1, 1): 'roll',      (0, 2, 1): 'roll_ctx',   (0, 3, 1): 'push_up',
    (0, 0, 2): 'push_down', (0, 1, 2): 'pull_up',   (0, 2, 2): 'up',         (0, 3, 2): 'down',
    (0, 0, 3): 'add',       (0, 1, 3): 'sub',       (0, 2, 3): 'mul',        (0, 3, 3): 'div',
    (1, 0, 0): 'mod',       (1, 1, 0): 'negate',    (1, 2, 0): 'not',        (1, 3, 0): 'greater',
    (1, 0, 1): 'equal',     (1, 1, 1): 'lesser',    (1, 2, 1): 'size',       (1, 3, 1): 'in_int',
    (1, 0, 2): 'in_char',   (1, 1, 2): 'out_int',   (1, 2, 2): 'out_char',   (1, 3, 2): 'depth',
    (1, 0, 3): 'read',      (1, 1, 3): 'write',     (1, 2, 3): 'pointer',    (1, 3, 3): 'toggle',
}

# Classic Piet: six hues by three lightnesses, plus white and black.
HUES = ['red', 'yellow', 'green', 'cyan', 'blue', 'magenta']
PIET_COLOURS = {}
for _h, (_lo, _mid) in enumerate([((0xFF, 0xC0, 0xC0), (0xFF, 0x00, 0x00)),
                                  ((0xFF, 0xFF, 0xC0), (0xFF, 0xFF, 0x00)),
                                  ((0xC0, 0xFF, 0xC0), (0x00, 0xFF, 0x00)),
                                  ((0xC0, 0xFF, 0xFF), (0x00, 0xFF, 0xFF)),
                                  ((0xC0, 0xC0, 0xFF), (0x00, 0x00, 0xFF)),
                                  ((0xFF, 0xC0, 0xFF), (0xFF, 0x00, 0xFF))]):
    PIET_COLOURS[_lo] = (_h, 0)
    PIET_COLOURS[_mid] = (_h, 1)
    PIET_COLOURS[tuple(0xC0 if c == 0xFF else 0x00 for c in _mid)] = (_h, 2)

# [lightness change][hue change]
PIET_TABLE = [
    ['noop',  'add',      'div',  'greater', 'dup',    'in_char'],
    ['push',  'sub',      'mod',  'pointer', 'roll',   'out_int'],
    ['pop',   'mul',      'not',  'switch',  'in_int', 'out_char'],
]

# ------------------------------------------------------------------ stacks


class Stack(list):
    """Piet++ stack. Elements are ints or nested Stacks; `parent` is the stack above."""

    def __init__(self, parent=None):
        super().__init__()
        self.parent = parent


class Machine:
    def __init__(self, grid, dialect, inp='', trace=False):
        self.g = grid
        self.h = len(grid)
        self.w = len(grid[0])
        self.dialect = dialect
        self.dp = 0
        self.cc = 0                 # 0 = left, 1 = right
        self.root = Stack()
        self.sp = self.root
        self.out = []
        self.inp = list(inp)
        self.trace = trace
        self.log = []
        self.pos = (0, 0)
        self.halted = False
        self.steps = 0

    # --- colours --------------------------------------------------------
    def at(self, x, y):
        return self.g[y][x]

    def is_black(self, x, y):
        if not (0 <= x < self.w and 0 <= y < self.h):
            return True
        c = self.at(x, y)
        return c == ((0, 0, 0) if self.dialect == 'pietpp' else 'black')

    def is_white(self, x, y):
        if not (0 <= x < self.w and 0 <= y < self.h):
            return False
        c = self.at(x, y)
        return c == ((3, 3, 3) if self.dialect == 'pietpp' else 'white')

    def command(self, frm, to):
        if self.dialect == 'pietpp':
            return PIETPP_TABLE[((to[1] - frm[1]) % 2,
                                 (to[0] - frm[0]) % 4,
                                 (to[2] - frm[2]) % 4)]
        dh = (to[0] - frm[0]) % 6
        dl = (to[1] - frm[1]) % 3
        return PIET_TABLE[dl][dh]

    # --- blocks ---------------------------------------------------------
    def block(self, x, y):
        col = self.at(x, y)
        seen, stack = set(), [(x, y)]
        while stack:
            p = stack.pop()
            if p in seen:
                continue
            px, py = p
            if not (0 <= px < self.w and 0 <= py < self.h) or self.at(px, py) != col:
                continue
            seen.add(p)
            stack += [(px + 1, py), (px - 1, py), (px, py + 1), (px, py - 1)]
        return seen

    def exit_codel(self, blk, dp, cc):
        dx, dy = DIRS[dp]
        far = max(p[0] * dx + p[1] * dy for p in blk)
        edge = [p for p in blk if p[0] * dx + p[1] * dy == far]
        side = (dp + (3 if cc == 0 else 1)) % 4
        sx, sy = DIRS[side]
        return max(edge, key=lambda p: p[0] * sx + p[1] * sy)

    # --- stack helpers --------------------------------------------------
    def push(self, v):
        self.sp.append(v)

    def binop(self, f):
        s = self.sp
        if len(s) < 2 or not all(isinstance(v, int) for v in s[-2:]):
            return
        b = s.pop()
        a = s.pop()
        try:
            self.push(f(a, b))
        except ZeroDivisionError:
            self.push(a)
            self.push(b)

    def do(self, cmd, size):
        s = self.sp
        if cmd in ('noop', 'roll_ctx', 'read', 'write'):
            pass
        elif cmd in ('push', 'push_int'):
            self.push(size)
        elif cmd == 'push_stack':
            self.push(Stack(s))
        elif cmd == 'pop':
            if s:
                s.pop()
        elif cmd == 'dup':
            if s:
                v = s[-1]
                self.push(list(v) if isinstance(v, Stack) else v)
        elif cmd == 'roll':
            if len(s) >= 2 and all(isinstance(v, int) for v in s[-2:]):
                rolls = s.pop()
                depth = s.pop()
                if 0 <= depth <= len(s):
                    for _ in range(abs(rolls)):
                        if rolls > 0:
                            s.insert(len(s) - depth, s.pop())
                        else:
                            s.append(s.pop(len(s) - depth))
        elif cmd == 'push_up':
            if s and s.parent is not None:
                s.parent.append(s.pop())
        elif cmd == 'push_down':
            if len(s) >= 2 and isinstance(s[-2], Stack):
                v = s.pop()
                s[-1].append(v)
        elif cmd == 'pull_up':
            if s and isinstance(s[-1], Stack) and s[-1]:
                self.push(s[-1].pop())
        elif cmd == 'up':
            if s.parent is not None:
                self.sp = s.parent
        elif cmd == 'down':
            if s and isinstance(s[-1], Stack):
                self.sp = s[-1]
        elif cmd == 'add':
            self.binop(lambda a, b: a + b)
        elif cmd == 'sub':
            self.binop(lambda a, b: a - b)
        elif cmd == 'mul':
            self.binop(lambda a, b: a * b)
        elif cmd == 'div':
            self.binop(lambda a, b: a // b)
        elif cmd == 'mod':
            self.binop(lambda a, b: a % b)
        elif cmd == 'negate':
            if s and isinstance(s[-1], int):
                self.push(-s.pop())
        elif cmd == 'not':
            if s and isinstance(s[-1], int):
                self.push(1 if s.pop() == 0 else 0)
        elif cmd == 'greater':
            self.binop(lambda a, b: 1 if a > b else 0)
        elif cmd == 'equal':
            self.binop(lambda a, b: 1 if a == b else 0)
        elif cmd == 'lesser':
            self.binop(lambda a, b: 1 if a < b else 0)
        elif cmd == 'size':
            if s:
                v = s[-1]
                self.push(len(v) if isinstance(v, Stack) else -1)
        elif cmd == 'depth':
            d, cur = 0, self.sp
            while cur.parent is not None:
                d += 1
                cur = cur.parent
            self.push(d)
        elif cmd == 'in_int':
            digits = ''
            while self.inp and self.inp[0].isspace():
                self.inp.pop(0)
            while self.inp and (self.inp[0].isdigit() or (not digits and self.inp[0] == '-')):
                digits += self.inp.pop(0)
            if digits not in ('', '-'):
                self.push(int(digits))
        elif cmd == 'in_char':
            if self.inp:
                self.push(ord(self.inp.pop(0)))
        elif cmd in ('out_int', 'out_char'):
            if s:
                v = s.pop()
                items = list(v) if isinstance(v, Stack) else [v]
                for it in items:
                    if isinstance(it, int):
                        self.out.append(str(it) if cmd == 'out_int'
                                        else chr(it % 0x110000))
        elif cmd == 'pointer':
            if s and isinstance(s[-1], int):
                self.dp = (self.dp + s.pop()) % 4
        elif cmd in ('switch', 'toggle'):
            if s and isinstance(s[-1], int):
                self.cc = (self.cc + abs(s.pop())) % 2

    # --- main loop ------------------------------------------------------
    def run(self, limit=1000000):
        while not self.halted and self.steps < limit:
            self.steps += 1
            blk = self.block(*self.pos)
            size = len(blk)
            col = self.at(*self.pos)
            moved = False
            for attempt in range(8):
                ex, ey = self.exit_codel(blk, self.dp, self.cc)
                dx, dy = DIRS[self.dp]
                nx, ny = ex + dx, ey + dy
                if self.is_black(nx, ny):
                    if attempt % 2 == 0:
                        self.cc ^= 1
                    else:
                        self.dp = (self.dp + 1) % 4
                    continue
                if self.is_white(nx, ny):
                    landed = self.slide(nx, ny)
                    if landed is None:
                        self.halted = True
                        return self
                    self.pos = landed
                    moved = True
                    break
                cmd = self.command(col, self.at(nx, ny))
                self.do(cmd, size)
                if self.trace:
                    self.log.append((self.pos, (nx, ny), cmd, size, self.render()))
                self.pos = (nx, ny)
                moved = True
                break
            if not moved:
                self.halted = True
        return self

    def slide(self, x, y):
        """Slide through white; returns the colour codel entered, or None if trapped."""
        seen = set()
        while True:
            state = (x, y, self.dp, self.cc)
            if state in seen:
                return None
            seen.add(state)
            dx, dy = DIRS[self.dp]
            nx, ny = x + dx, y + dy
            while self.is_white(nx, ny):
                x, y = nx, ny
                nx, ny = x + dx, y + dy
            if self.is_black(nx, ny):
                self.cc ^= 1
                self.dp = (self.dp + 1) % 4
                continue
            return (nx, ny)

    def render(self):
        def r(s):
            return '[' + ' '.join(r(v) if isinstance(v, Stack) else str(v) for v in s) + ']'
        return r(self.root)

    def output(self):
        return ''.join(self.out)


# ------------------------------------------------------------------ loading

def detect_codel_size(im):
    """Largest n that divides both dimensions and leaves every n x n square uniform."""
    w, h = im.size
    px = im.load()
    best = 1
    for n in range(1, min(w, h) + 1):
        if w % n or h % n:
            continue
        ok = True
        for by in range(0, h, n):
            for bx in range(0, w, n):
                c = px[bx, by]
                for yy in range(by, by + n):
                    for xx in range(bx, bx + n):
                        if px[xx, yy] != c:
                            ok = False
                            break
                    if not ok:
                        break
                if not ok:
                    break
            if not ok:
                break
        if ok:
            best = n
    return best


def load(path, dialect=None, codel=None):
    im = Image.open(path).convert('RGB')
    if codel is None:
        codel = detect_codel_size(im)
    w, h = im.size
    px = im.load()
    raw = [[px[x * codel, y * codel] for x in range(w // codel)]
           for y in range(h // codel)]

    if dialect is None:
        flat = {c for row in raw for c in row}
        known_piet = sum(1 for c in flat
                         if c in PIET_COLOURS or c == (0, 0, 0) or c == (0xFF,) * 3)
        known_pp = sum(1 for c in flat if all(v in LEVEL for v in c))
        dialect = 'piet' if known_piet >= known_pp else 'pietpp'

    grid = []
    for row in raw:
        out = []
        for c in row:
            if dialect == 'pietpp':
                if not all(v in LEVEL for v in c):
                    raise SystemExit('colour %r is not on the Piet++ palette' % (c,))
                out.append(tuple(LEVEL[v] for v in c))
            else:
                if c == (0, 0, 0):
                    out.append('black')
                elif c == (0xFF, 0xFF, 0xFF):
                    out.append('white')
                elif c in PIET_COLOURS:
                    out.append(PIET_COLOURS[c])
                else:
                    out.append('white')      # the spec lets unknown colours be white
        grid.append(out)
    return grid, dialect, codel


def main():
    ap = argparse.ArgumentParser(description='Run a Piet or Piet++ program.')
    ap.add_argument('image')
    ap.add_argument('--dialect', choices=['piet', 'pietpp'], default=None,
                    help='default: guess from the colours used')
    ap.add_argument('--codel-size', type=int, default=None,
                    help='default: detect from the image')
    ap.add_argument('--input', default='', help='text supplied to the input commands')
    ap.add_argument('--trace', action='store_true', help='print every command executed')
    ap.add_argument('--limit', type=int, default=1000000, help='step ceiling')
    args = ap.parse_args()

    grid, dialect, codel = load(args.image, args.dialect, args.codel_size)
    m = Machine(grid, dialect, args.input, args.trace).run(args.limit)

    if args.trace:
        for frm, to, cmd, size, stack in m.log:
            print('%-9s %-9s %-11s size %-4d %s' % (frm, to, cmd, size, stack),
                  file=sys.stderr)
        print('dialect %s, codel size %d, %d steps, halted=%s'
              % (dialect, codel, m.steps, m.halted), file=sys.stderr)
    sys.stdout.write(m.output())


if __name__ == '__main__':
    main()

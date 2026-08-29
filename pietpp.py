"""Piet++ interpreter (per https://esolangs.org/wiki/Piet%2B%2B).

Navigation follows Piet. Commands are selected by the transition between
colour blocks: dG mod 2, dR mod 4, dB mod 4 over the 4-level colour space.
"""
from PIL import Image

LEVEL = {0x00: 0, 0x55: 1, 0xAA: 2, 0xFF: 3}
DIRS = {0: (1, 0), 1: (0, 1), 2: (-1, 0), 3: (0, -1)}  # right, down, left, up

TABLE = {
    (0, 0, 0): 'noop',      (0, 1, 0): 'push_int',  (0, 2, 0): 'push_stack', (0, 3, 0): 'pop',
    (0, 0, 1): 'dup',       (0, 1, 1): 'roll',      (0, 2, 1): 'roll_ctx',   (0, 3, 1): 'push_up',
    (0, 0, 2): 'push_down', (0, 1, 2): 'pull_up',   (0, 2, 2): 'up',         (0, 3, 2): 'down',
    (0, 0, 3): 'add',       (0, 1, 3): 'sub',       (0, 2, 3): 'mul',        (0, 3, 3): 'div',
    (1, 0, 0): 'mod',       (1, 1, 0): 'negate',    (1, 2, 0): 'not',        (1, 3, 0): 'greater',
    (1, 0, 1): 'equal',     (1, 1, 1): 'lesser',    (1, 2, 1): 'size',       (1, 3, 1): 'in_int',
    (1, 0, 2): 'in_char',   (1, 1, 2): 'out_int',   (1, 2, 2): 'out_char',   (1, 3, 2): 'depth',
    (1, 0, 3): 'read',      (1, 1, 3): 'write',     (1, 2, 3): 'pointer',    (1, 3, 3): 'toggle',
}


class Stack(list):
    """A Piet++ stack: elements are ints or nested Stacks. `parent` is the stack above."""
    def __init__(self, parent=None):
        super().__init__()
        self.parent = parent


def load(path, codel=1):
    im = Image.open(path).convert('RGB')
    w, h = im.size
    px = im.load()
    grid = [[None] * (w // codel) for _ in range(h // codel)]
    for y in range(h // codel):
        for x in range(w // codel):
            r, g, b = px[x * codel, y * codel]
            grid[y][x] = tuple(LEVEL.get(c, None) for c in (r, g, b))
    return grid


class Machine:
    def __init__(self, grid, inp='', trace=False):
        self.g = grid
        self.h = len(grid)
        self.w = len(grid[0])
        self.dp = 0
        self.cc = 0            # 0 = left, 1 = right
        self.root = Stack()
        self.sp = self.root
        self.out = []
        self.inp = list(inp)
        self.trace = trace
        self.log = []
        self.pos = (0, 0)
        self.halted = False

    # --- colour helpers -------------------------------------------------
    def at(self, x, y):
        return self.g[y][x]

    def is_black(self, x, y):
        return not (0 <= x < self.w and 0 <= y < self.h) or self.at(x, y) == (0, 0, 0)

    def is_white(self, x, y):
        return 0 <= x < self.w and 0 <= y < self.h and self.at(x, y) == (3, 3, 3)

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
        best = max(blk, key=lambda p: p[0] * dx + p[1] * dy)
        edge = [p for p in blk if p[0] * dx + p[1] * dy == best[0] * dx + best[1] * dy]
        side = (dp + (3 if cc == 0 else 1)) % 4   # cc left = 90deg counter-clockwise
        sx, sy = DIRS[side]
        return max(edge, key=lambda p: p[0] * sx + p[1] * sy)

    # --- stack helpers --------------------------------------------------
    def pop(self):
        return self.sp.pop() if self.sp else None

    def push(self, v):
        self.sp.append(v)

    def binop(self, f):
        if len(self.sp) < 2 or not all(isinstance(v, int) for v in self.sp[-2:]):
            return
        b = self.sp.pop(); a = self.sp.pop()
        try:
            self.push(f(a, b))
        except ZeroDivisionError:
            self.push(a); self.push(b)

    # --- one command ----------------------------------------------------
    def do(self, cmd, size):
        s = self.sp
        if cmd == 'noop':
            pass
        elif cmd == 'push_int':
            self.push(size)
        elif cmd == 'push_stack':
            self.push(Stack(s))
        elif cmd == 'pop':
            self.pop()
        elif cmd == 'dup':
            if s:
                v = s[-1]
                self.push(list(v) if isinstance(v, Stack) else v)
        elif cmd == 'roll':
            if len(s) >= 2 and all(isinstance(v, int) for v in s[-2:]):
                depth = s.pop(); rolls = s.pop()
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
                v = s.pop(); s[-1].append(v)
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
                d += 1; cur = cur.parent
            self.push(d)
        elif cmd == 'in_int':
            digits = ''
            while self.inp and self.inp[0].isdigit():
                digits += self.inp.pop(0)
            if digits:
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
                        self.out.append(str(it) if cmd == 'out_int' else chr(it))
        elif cmd == 'pointer':
            if s and isinstance(s[-1], int):
                self.dp = (self.dp + s.pop()) % 4
        elif cmd == 'toggle':
            if s and isinstance(s[-1], int):
                self.cc = (self.cc + s.pop()) % 2
        # read / write / roll_ctx unused here
        return cmd

    # --- main loop ------------------------------------------------------
    def run(self, limit=100000):
        for _ in range(limit):
            if self.halted:
                break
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
                    res = self.slide(nx, ny)
                    if res is None:
                        self.halted = True
                        return self
                    self.pos = res
                    moved = True
                    break
                d = self.at(nx, ny)
                key = ((d[1] - col[1]) % 2, (d[0] - col[0]) % 4, (d[2] - col[2]) % 4)
                cmd = TABLE[key]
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
        """Slide through white. Returns the colour codel entered, or None if trapped."""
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

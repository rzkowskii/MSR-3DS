"""Small SH-4 interpreter, enough to run MSR.BIN's menu code at pack time without Ghidra.

Covers the integer set and the single-precision FPU operations that the frontend page
builders and their draw routines use. An unknown opcode raises Sh4Error: nothing is
silently skipped. Memory is the 16 MB of main RAM; anything outside it (hardware
registers) reads zero and ignores writes, and is counted in `outside`.

It is NOT a hardware model. fe_layout_extract.py --oracle checks its results against the
Ghidra p-code emulator on the same code.
"""
import math
import struct

BASE, SIZE = 0x8C000000, 0x01000000
SENTINEL = 0x7F000000


class Sh4Error(Exception):
    pass


def s8(v):
    return v - 0x100 if v & 0x80 else v


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


def s32(v):
    return v - 0x100000000 if v & 0x80000000 else v


def f32(bits):
    return struct.unpack("<f", struct.pack("<I", bits & 0xFFFFFFFF))[0]


def bits32(value):
    try:
        return struct.unpack("<I", struct.pack("<f", value))[0]
    except OverflowError:
        return 0x7F800000 if value > 0 else 0xFF800000


class Cpu:
    def __init__(self, image, load=0x8C010000):
        self.mem = bytearray(SIZE)
        self.mem[load - BASE:load - BASE + len(image)] = image
        self.hooks = {}
        self.outside = 0
        self.reset()

    def reset(self):
        self.r = [0] * 16
        self.fr = [0] * 16
        self.xf = [0] * 16
        self.pc = self.pr = self.macl = self.mach = self.gbr = self.fpul = 0
        self.fpscr = 0x00040001
        self.t = self.s = self.q = self.m = 0

    # ---- memory ----
    def _off(self, a, n):
        if (a >> 24) & 0xFF not in (0x8C, 0x0C, 0xAC):
            return None
        o = a & 0x00FFFFFF
        return o if o + n <= SIZE else None

    def read(self, a, n):
        o = self._off(a & 0xFFFFFFFF, n)
        if o is None:
            self.outside += 1
            return 0
        return int.from_bytes(self.mem[o:o + n], "little")

    def write(self, a, v, n):
        o = self._off(a & 0xFFFFFFFF, n)
        if o is None:
            self.outside += 1
            return
        self.mem[o:o + n] = (v & ((1 << (8 * n)) - 1)).to_bytes(n, "little")

    def u8(self, a):
        return self.read(a, 1)

    def u16(self, a):
        return self.read(a, 2)

    def u32(self, a):
        return self.read(a, 4)

    def flt(self, a):
        return f32(self.read(a, 4))

    def bytes_at(self, a, n):
        o = self._off(a & 0xFFFFFFFF, n)
        return bytes(n) if o is None else bytes(self.mem[o:o + n])

    def cstr(self, a, limit=512):
        o = self._off(a & 0xFFFFFFFF, 1)
        if o is None:
            return b""
        e = self.mem.find(b"\0", o, o + limit)
        return bytes(self.mem[o:e if e >= 0 else o + limit])

    def put(self, a, data):
        o = self._off(a, len(data))
        if o is None:
            raise Sh4Error("write outside RAM %08x" % a)
        self.mem[o:o + len(data)] = data

    # ---- execution ----
    def call(self, entry, args=(), budget=3_000_000, stack=0x8CBFF000, stack_words=(), fargs=()):
        """Call `entry`; returns r0. Raises Sh4Error on unknown opcode, wild PC or budget."""
        for i, v in enumerate(args):
            self.r[4 + i] = v & 0xFFFFFFFF
        for i, v in enumerate(fargs):
            self.fr[4 + i] = bits32(v)
        self.r[15] = stack
        for i, v in enumerate(stack_words):
            self.write(stack + 4 * i, v, 4)
        self.pr = SENTINEL
        self.pc = entry
        self.fpscr = 0x00040001
        n = 0
        while self.pc != SENTINEL:
            hook = self.hooks.get(self.pc)
            if hook is not None:
                if hook(self) is not False:        # False = run the real code as well
                    self.pc = self.pr
                    continue
            pc = self.pc
            if not (0x8C010000 <= pc < 0x8C200000):
                raise Sh4Error("wild pc %08x (pr %08x)" % (pc, self.pr))
            self.pc = pc + 2
            self.execute(self.u16(pc), pc)
            n += 1
            if n > budget:
                raise Sh4Error("budget at %08x (pr %08x)" % (pc, self.pr))
        return self.r[0]

    def delayed(self, pc, target):
        self.execute(self.u16(pc + 2), pc + 2)
        self.pc = target & 0xFFFFFFFF

    def addc(self, a, b, c):
        v = a + b + c
        return v & 0xFFFFFFFF, v >> 32

    def fpair(self, n):
        """Register pair for a 64-bit fmov (FPSCR.SZ=1)."""
        bank = self.xf if n & 1 else self.fr
        return bank, n & 14

    def fload(self, n, a):
        if self.fpscr & 0x00100000:
            bank, i = self.fpair(n)
            bank[i], bank[i + 1] = self.u32(a), self.u32(a + 4)
            return 8
        self.fr[n] = self.u32(a)
        return 4

    def fstore(self, m, a):
        if self.fpscr & 0x00100000:
            bank, i = self.fpair(m)
            self.write(a, bank[i], 4)
            self.write(a + 4, bank[i + 1], 4)
        else:
            self.write(a, self.fr[m], 4)

    def fsize(self):
        return 8 if self.fpscr & 0x00100000 else 4

    def dbl(self, n):
        return struct.unpack("<d", struct.pack("<II", self.fr[(n & 14) + 1], self.fr[n & 14]))[0]

    def setdbl(self, n, v):
        lo, hi = struct.unpack("<II", struct.pack("<d", v))
        self.fr[n & 14], self.fr[(n & 14) + 1] = hi, lo

    def execute(self, op, pc):
        r = self.r
        n, m, d = (op >> 8) & 15, (op >> 4) & 15, op & 15
        top = op >> 12
        imm = op & 0xFF
        M = 0xFFFFFFFF
        if top == 0x0:
            if d == 0x4:
                self.write(r[0] + r[n], r[m], 1)
            elif d == 0x5:
                self.write(r[0] + r[n], r[m], 2)
            elif d == 0x6:
                self.write(r[0] + r[n], r[m], 4)
            elif d == 0x7:
                self.macl = (r[n] * r[m]) & M
            elif d == 0xC:
                r[n] = s8(self.u8(r[0] + r[m])) & M
            elif d == 0xD:
                r[n] = s16(self.u16(r[0] + r[m])) & M
            elif d == 0xE:
                r[n] = self.u32(r[0] + r[m])
            elif op == 0x0008:
                self.t = 0
            elif op == 0x0018:
                self.t = 1
            elif op == 0x0009:
                pass
            elif op == 0x000B:
                self.delayed(pc, self.pr)
            elif op == 0x0019:
                self.m = self.q = self.t = 0
            elif op == 0x0028:
                self.macl = self.mach = 0
            elif op == 0x0048:
                self.s = 0
            elif op == 0x0058:
                self.s = 1
            elif imm == 0x23:
                self.delayed(pc, pc + 4 + r[n])
            elif imm == 0x03:
                target = pc + 4 + r[n]
                self.pr = pc + 4
                self.delayed(pc, target)
            elif imm == 0x29:
                r[n] = self.t
            elif imm == 0x0A:
                r[n] = self.mach
            elif imm == 0x1A:
                r[n] = self.macl
            elif imm == 0x2A:
                r[n] = self.pr
            elif imm == 0x5A:
                r[n] = self.fpul
            elif imm == 0x6A:
                r[n] = self.fpscr
            elif imm == 0x12:
                r[n] = self.gbr
            elif imm == 0x02:
                r[n] = 0x40000000 | self.t | self.s << 1 | self.q << 8 | self.m << 9
            elif imm in (0x83, 0x93, 0xA3, 0xB3):   # pref and cache block ops
                pass
            elif imm == 0xC3:                       # movca.l
                self.write(r[n], r[0], 4)
            else:
                self.bad(op, pc)
        elif top == 0x1:
            self.write(r[n] + d * 4, r[m], 4)
        elif top == 0x2:
            if d in (0, 1, 2):
                self.write(r[n], r[m], 1 << d)
            elif d in (4, 5, 6):
                k = 1 << (d - 4)
                v = r[m]
                r[n] = (r[n] - k) & M
                self.write(r[n], v, k)
            elif d == 7:
                self.q, self.m = r[n] >> 31, r[m] >> 31
                self.t = self.q ^ self.m
            elif d == 8:
                self.t = int(r[n] & r[m] == 0)
            elif d == 9:
                r[n] &= r[m]
            elif d == 10:
                r[n] ^= r[m]
            elif d == 11:
                r[n] |= r[m]
            elif d == 12:
                x = r[n] ^ r[m]
                self.t = int(any((x >> k) & 0xFF == 0 for k in (0, 8, 16, 24)))
            elif d == 13:
                r[n] = ((r[m] << 16) | (r[n] >> 16)) & M
            elif d == 14:
                self.macl = (r[n] & 0xFFFF) * (r[m] & 0xFFFF)
            elif d == 15:
                self.macl = (s16(r[n] & 0xFFFF) * s16(r[m] & 0xFFFF)) & M
            else:
                self.bad(op, pc)
        elif top == 0x3:
            a, b = r[n], r[m]
            if d == 0:
                self.t = int(a == b)
            elif d == 2:
                self.t = int(a >= b)
            elif d == 3:
                self.t = int(s32(a) >= s32(b))
            elif d == 4:                              # div1
                old_q = self.q
                self.q = a >> 31
                a = ((a << 1) | self.t) & M
                if old_q == self.m:
                    res = a - b
                    borrow = int(res < 0)
                else:
                    res = a + b
                    borrow = res >> 32
                res &= M
                self.q = self.q ^ self.m ^ borrow
                self.t = int(self.q == self.m)
                r[n] = res
            elif d == 5:
                v = a * b
                self.macl, self.mach = v & M, (v >> 32) & M
            elif d == 6:
                self.t = int(a > b)
            elif d == 7:
                self.t = int(s32(a) > s32(b))
            elif d == 8:
                r[n] = (a - b) & M
            elif d == 10:
                v = a - b - self.t
                r[n], self.t = v & M, int(v < 0)
            elif d == 11:
                v = s32(a) - s32(b)
                r[n], self.t = v & M, int(not -0x80000000 <= v < 0x80000000)
            elif d == 12:
                r[n] = (a + b) & M
            elif d == 13:
                v = s32(a) * s32(b)
                self.macl, self.mach = v & M, (v >> 32) & M
            elif d == 14:
                r[n], self.t = self.addc(a, b, self.t)
            elif d == 15:
                v = s32(a) + s32(b)
                r[n], self.t = v & M, int(not -0x80000000 <= v < 0x80000000)
            else:
                self.bad(op, pc)
        elif top == 0x4:
            self.op4(op, pc, n, m, d)
        elif top == 0x5:
            r[n] = self.u32(r[m] + d * 4)
        elif top == 0x6:
            v = r[m]
            if d == 0:
                r[n] = s8(self.u8(v)) & M
            elif d == 1:
                r[n] = s16(self.u16(v)) & M
            elif d == 2:
                r[n] = self.u32(v)
            elif d == 3:
                r[n] = v
            elif d in (4, 5, 6):
                k = 1 << (d - 4)
                x = self.read(v, k)
                r[m] = (v + k) & M
                r[n] = x if k == 4 else (s8(x) if k == 1 else s16(x)) & M
            elif d == 7:
                r[n] = v ^ M
            elif d == 8:
                r[n] = (v & 0xFFFF0000) | ((v & 0xFF) << 8) | ((v >> 8) & 0xFF)
            elif d == 9:
                r[n] = ((v >> 16) | (v << 16)) & M
            elif d == 10:
                x = -v - self.t
                r[n], self.t = x & M, int(x < 0)
            elif d == 11:
                r[n] = -v & M
            elif d == 12:
                r[n] = v & 0xFF
            elif d == 13:
                r[n] = v & 0xFFFF
            elif d == 14:
                r[n] = s8(v & 0xFF) & M
            else:
                r[n] = s16(v & 0xFFFF) & M
        elif top == 0x7:
            r[n] = (r[n] + s8(imm)) & M
        elif top == 0x8:
            if n == 0:
                self.write(r[m] + d, r[0], 1)
            elif n == 1:
                self.write(r[m] + d * 2, r[0], 2)
            elif n == 4:
                r[0] = s8(self.u8(r[m] + d)) & M
            elif n == 5:
                r[0] = s16(self.u16(r[m] + d * 2)) & M
            elif n == 8:
                self.t = int(r[0] == s8(imm) & M)
            elif n in (9, 11):
                if self.t == (1 if n == 9 else 0):
                    self.pc = pc + 4 + s8(imm) * 2
            elif n in (13, 15):
                taken = self.t == (1 if n == 13 else 0)
                self.delayed(pc, pc + 4 + s8(imm) * 2 if taken else pc + 4)
            else:
                self.bad(op, pc)
        elif top == 0x9:
            r[n] = s16(self.u16(pc + 4 + imm * 2)) & M
        elif top in (0xA, 0xB):
            disp = op & 0xFFF
            disp -= 0x1000 if disp & 0x800 else 0
            if top == 0xB:
                self.pr = pc + 4
            self.delayed(pc, pc + 4 + disp * 2)
        elif top == 0xC:
            if n == 0:
                self.write(self.gbr + imm, r[0], 1)
            elif n == 1:
                self.write(self.gbr + imm * 2, r[0], 2)
            elif n == 2:
                self.write(self.gbr + imm * 4, r[0], 4)
            elif n == 4:
                r[0] = s8(self.u8(self.gbr + imm)) & M
            elif n == 5:
                r[0] = s16(self.u16(self.gbr + imm * 2)) & M
            elif n == 6:
                r[0] = self.u32(self.gbr + imm * 4)
            elif n == 7:
                r[0] = (pc & ~3) + 4 + imm * 4
            elif n == 8:
                self.t = int(r[0] & imm == 0)
            elif n == 9:
                r[0] &= imm
            elif n == 10:
                r[0] ^= imm
            elif n == 11:
                r[0] |= imm
            else:
                self.bad(op, pc)
        elif top == 0xD:
            r[n] = self.u32((pc & ~3) + 4 + imm * 4)
        elif top == 0xE:
            r[n] = s8(imm) & M
        else:
            self.fpu(op, pc, n, m, d)

    def op4(self, op, pc, n, m, d):
        r = self.r
        M = 0xFFFFFFFF
        v = r[n]
        low = op & 0xFF
        if d == 12:                                   # shad
            s = s32(r[m])
            if s >= 0:
                r[n] = (v << (s & 31)) & M
            else:
                k = (-s) & 31
                r[n] = (s32(v) >> k) & M if k else (M if v >> 31 else 0)
        elif d == 13:                                 # shld
            s = s32(r[m])
            if s >= 0:
                r[n] = (v << (s & 31)) & M
            else:
                k = (-s) & 31
                r[n] = v >> k if k else 0
        elif low == 0x00 or low == 0x20:
            self.t, r[n] = v >> 31, (v << 1) & M
        elif low == 0x01:
            self.t, r[n] = v & 1, v >> 1
        elif low == 0x21:
            self.t, r[n] = v & 1, (s32(v) >> 1) & M
        elif low == 0x04:
            self.t = v >> 31
            r[n] = ((v << 1) | self.t) & M
        elif low == 0x05:
            self.t = v & 1
            r[n] = (v >> 1) | (self.t << 31)
        elif low == 0x24:
            t = v >> 31
            r[n], self.t = ((v << 1) | self.t) & M, t
        elif low == 0x25:
            t = v & 1
            r[n], self.t = (v >> 1) | (self.t << 31), t
        elif low in (0x08, 0x18, 0x28):
            r[n] = (v << {0x08: 2, 0x18: 8, 0x28: 16}[low]) & M
        elif low in (0x09, 0x19, 0x29):
            r[n] = v >> {0x09: 2, 0x19: 8, 0x29: 16}[low]
        elif low == 0x10:
            r[n] = (v - 1) & M
            self.t = int(r[n] == 0)
        elif low == 0x11:
            self.t = int(s32(v) >= 0)
        elif low == 0x15:
            self.t = int(s32(v) > 0)
        elif low == 0x0B:
            self.pr = pc + 4
            self.delayed(pc, v)
        elif low == 0x2B:
            self.delayed(pc, v)
        elif low in (0x22, 0x02, 0x12, 0x52, 0x62, 0x13):
            r[n] = (r[n] - 4) & M
            self.write(r[n], {0x22: self.pr, 0x02: self.mach, 0x12: self.macl, 0x52: self.fpul,
                              0x62: self.fpscr, 0x13: self.gbr}[low], 4)
        elif low in (0x26, 0x06, 0x16, 0x56, 0x66, 0x17):
            x = self.u32(v)
            r[n] = (v + 4) & M
            setattr(self, {0x26: "pr", 0x06: "mach", 0x16: "macl", 0x56: "fpul",
                           0x66: "fpscr", 0x17: "gbr"}[low], x)
        elif low in (0x2A, 0x0A, 0x1A, 0x5A, 0x6A, 0x1E):
            setattr(self, {0x2A: "pr", 0x0A: "mach", 0x1A: "macl", 0x5A: "fpul",
                           0x6A: "fpscr", 0x1E: "gbr"}[low], v)
        elif low == 0x1B:                             # tas.b
            x = self.u8(v)
            self.t = int(x == 0)
            self.write(v, x | 0x80, 1)
        else:
            self.bad(op, pc)

    def fpu(self, op, pc, n, m, d):
        r, fr = self.r, self.fr
        M = 0xFFFFFFFF
        pr = self.fpscr & 0x00080000
        if op == 0xF3FD:
            self.fpscr ^= 0x00100000
        elif op == 0xFBFD:
            self.fpscr ^= 0x00200000
            self.fr, self.xf = self.xf, self.fr
        elif d == 6:
            self.fload(n, r[0] + r[m])
        elif d == 7:
            self.fstore(m, r[0] + r[n])
        elif d == 8:
            self.fload(n, r[m])
        elif d == 9:
            k = self.fload(n, r[m])
            r[m] = (r[m] + k) & M
        elif d == 10:
            self.fstore(m, r[n])
        elif d == 11:
            r[n] = (r[n] - self.fsize()) & M
            self.fstore(m, r[n])
        elif d == 12:
            if self.fpscr & 0x00100000:
                src, i = self.fpair(m)
                dst, j = self.fpair(n)
                dst[j], dst[j + 1] = src[i], src[i + 1]
            else:
                fr[n] = fr[m]
        elif d in (0, 1, 2, 3, 4, 5):
            a, b = (self.dbl(n), self.dbl(m)) if pr else (f32(fr[n]), f32(fr[m]))
            if d == 4:
                self.t = int(a == b)
                return
            if d == 5:
                self.t = int(a > b)
                return
            if d == 3:
                res = a / b if b else (math.nan if a == 0 else math.copysign(math.inf, a))
            else:
                res = (a + b, a - b, a * b)[d]
            if pr:
                self.setdbl(n, res)
            else:
                fr[n] = bits32(res)
        elif d == 14:
            fr[n] = bits32(f32(fr[0]) * f32(fr[m]) + f32(fr[n]))
        elif d == 13:
            k = (op >> 4) & 15
            if k == 0:
                fr[n] = self.fpul
            elif k == 1:
                self.fpul = fr[n]
            elif k == 2:
                if pr:
                    self.setdbl(n, float(s32(self.fpul)))
                else:
                    fr[n] = bits32(float(s32(self.fpul)))
            elif k == 3:
                v = self.dbl(n) if pr else f32(fr[n])
                if math.isnan(v):
                    self.fpul = 0x80000000
                else:
                    self.fpul = int(max(-2147483648.0, min(2147483647.0, v))) & M
            elif k == 4:
                fr[n] ^= 0x80000000
            elif k == 5:
                fr[n & (14 if pr else 15)] &= 0x7FFFFFFF
            elif k == 6:
                v = f32(fr[n])
                fr[n] = bits32(math.sqrt(v) if v >= 0 else math.nan)
            elif k == 7:                              # fsrra
                v = f32(fr[n])
                # float32 1.0f / sqrtf(v): the square root is rounded to float32 first (13 Dec, X1 evidence:
                # 0 of 10119 live STYLE mismatches against the original with this form)
                fr[n] = bits32(1.0 / f32(bits32(math.sqrt(v))) if v > 0 else math.inf)
            elif k == 8:
                fr[n] = 0
            elif k == 9:
                fr[n] = 0x3F800000
            elif k == 10:                             # fcnvsd
                self.setdbl(n, f32(self.fpul))
            elif k == 11:                             # fcnvds
                self.fpul = bits32(self.dbl(n))
            elif k == 14:                             # fipr
                # FIPR FVm, FVn = 1111 nnmm 1110 1101: n is the 4-bit field, FVn = n >> 2, FVm = n & 3; the dot
                # product goes to FR[FVn + 3] (it went to FVm + 3 before 13 Dec). Each product and each sum is rounded
                # to float32 (it was one binary64 sum).
                m_, v_ = (n & 3) * 4, (n >> 2) * 4
                acc = 0.0
                for i in range(4):
                    acc = f32(bits32(acc + f32(bits32(f32(fr[m_ + i]) * f32(fr[v_ + i])))))
                fr[v_ + 3] = bits32(acc)
            elif k == 15 and not n & 1:               # fsca
                ang = (self.fpul & 0xFFFF) * math.pi / 32768
                fr[n], fr[n + 1] = bits32(math.sin(ang)), bits32(math.cos(ang))
            elif k == 15 and n & 3 == 1:              # ftrv
                a = n & 12
                vec = [f32(fr[a + i]) for i in range(4)]
                for i in range(4):
                    fr[a + i] = bits32(sum(f32(self.xf[i + 4 * j]) * vec[j] for j in range(4)))
            else:
                self.bad(op, pc)
        else:
            self.bad(op, pc)

    def bad(self, op, pc):
        raise Sh4Error("opcode %04x at %08x (pr %08x)" % (op, pc, self.pr))

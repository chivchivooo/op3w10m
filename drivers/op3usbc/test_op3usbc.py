#!/usr/bin/env python3
"""Runs the built op3usbc.sys in an ARM emulator against a model of the phone.

  python test_op3usbc.py [op3usbc.sys]        needs: pip install unicorn pefile

The model stops the test the moment 5 V go on without an accessory or against a foreign voltage, when a
clock-gated block is touched, when a protected register is written without unlocking, or when the driver
touches anything it has no business with.
"""
import random
import struct
import sys
from pathlib import Path

import pefile
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R8, UC_ARM_REG_R9,
                               UC_ARM_REG_R10, UC_ARM_REG_R11, UC_ARM_REG_SP)

SYS = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).with_name("op3usbc.sys")).read_bytes()
PE = pefile.PE(data=SYS)
STUBS, HEAP, STACK, IO, RET = 0x70000000, 0x20000000, 0x30000000, 0x50000000, 0x71000000
MS = 10000
SAVED = [UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6, UC_ARM_REG_R7, UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11]
EV = {n: i + 1 for i, n in enumerate("START CHIP CHIP_FAIL GPIO PMIC_FAIL ROLE ROLE_FAIL ATTACH BOOST_ON BOOST_OFF BOOST_REFUSED "
                                     "BOOST_FAIL FAULT LATCHED DETACH STOP CONFIG LEFTOVER ASLEEP ROLE_ASKED POWER STATE PROBE "
                                     "LINKED SILENT RESTARTED RESTART_OFF".split())}
NAME = {v: k for k, v in EV.items()}


def relocated(base):
    img = bytearray(PE.get_memory_mapped_image())
    delta = base - PE.OPTIONAL_HEADER.ImageBase
    if delta:
        for block in PE.DIRECTORY_ENTRY_BASERELOC:
            for e in block.entries:
                if e.type == 3:
                    v, = struct.unpack_from("<I", img, e.rva)
                    struct.pack_into("<I", img, e.rva, v + delta & 0xFFFFFFFF)
                elif e.type == 7:                               # a Thumb MOVW/MOVT pair
                    h = list(struct.unpack_from("<4H", img, e.rva))
                    get = lambda a, b: (a & 15) << 12 | (a >> 10 & 1) << 11 | (b >> 12 & 7) << 8 | b & 255
                    v = (get(h[0], h[1]) | get(h[2], h[3]) << 16) + delta & 0xFFFFFFFF
                    for i, x in ((0, v & 0xFFFF), (2, v >> 16)):
                        h[i] = h[i] & ~0x40F | x >> 12 | (x >> 11 & 1) << 10
                        h[i + 1] = h[i + 1] & ~0x70FF | (x >> 8 & 7) << 12 | x & 255
                    struct.pack_into("<4H", img, e.rva, *h)
                elif e.type:
                    raise ValueError(f"relocation type {e.type}")
    return bytes(img)


class Violation(Exception):
    pass


class Phone:
    """Hardware and Windows as the driver sees them."""

    def __init__(self, base=0x10000, cable="none", **opt):
        self.o = dict(modes=0x20, chip_id=0x12, chip=True, id_line=True, urs_from=0, urs=True, saved_role=None, role=None,
                      role_fails=False, denied=(), otg_cfg=0x28, icfg=0x03, leftover=False, faults=0, noise=0.0, blind_from=None,
                      display=1, vote=False,
                      off_after=350, touch_after=(5, 30, 80, 120), power_stuck=False, id_stuck=False, chip_stuck=False, empty=False,
                      cut=True, asleep_port=False,
                      dead=None, race=False, id_low=False, mark=None, op3touch=250, freeze_on_end=False)
        # dead: that many starts of the device role come up dead. race: a start before the cable bit is dead, too
        self.o.update(opt)
        self.t, self.plan, self.log, self.problems = 0, [], [], []
        self.rng = random.Random(5)
        self.pm = {0x21104: 2, 0x21204: 2, 0x21304: 2, 0x2C504: 0x10, 0x21242: 1 if self.o["leftover"] else 0,
                   0x211F1: self.o["otg_cfg"], 0x211F3: self.o["icfg"], 0x211F6: 0, 0x2130D: 0, 0x21310: 1,
                   0x2C540: 0 if self.o["id_line"] else 0x10, 0x2C546: 0x80, 0x2C510: 1}
        self.unlocked = None
        self.fusb = {0x01: self.o["chip_id"], 0x02: self.o["modes"], 0x03: 2, 0x11: 0, 0x12: 0}
        self.cable = None
        self.role = self.o["role"] or (1 if self.o["saved_role"] == 1 else 2)
        self.saved = self.o["saved_role"]
        self.faults_left = self.o["faults"]
        self.boost_since = None
        self.boosts = []
        self.role_calls = []
        self.ports = [0x2A0, 0x2A0]
        self.child = self.role                                  # the role device whose power Windows still counts
        self.usb_clocks = {0x0F03C: 1, 0x83018: 1, 0x0F008: 1, 0x0F010: 1, 0x50000: 1, 0x6A004: 1}
        self.usb_power = 0 if self.o["asleep_port"] else 1
        if not self.usb_power:
            self.usb_clocks = dict.fromkeys(self.usb_clocks, 0)
        self.frozen = None
        self.address = 0                                        # given by the PC
        self.wedged = False
        self.cable_bit = 0
        self.mark = self.o["mark"]
        self.values = {}
        self.born = 0
        self.gcc = {0x52004: (1 << 15 if self.o["vote"] else 0) | 0x20000, 0x26008: 0, 0x26020: 0x80000000, 0x26024: 5}
        self.pins = [0x3, 0x3]
        self.qup = {0x004: 4}
        self.fifo, self.rx, self.pointer = [], [], 0
        self.qup_words = 0
        self.maps, self.next_map, self.handles, self.next_handle = {}, IO, {}, 0x100
        self.infinite_waits = 0
        self.stop_at = None
        self.asleep = False
        self.pool = set()
        self.set_cable(cable)
        self.cpu(base)
        if self.o["dead"] is not None:
            self.device_starts()

    # ---- port ----
    def set_cable(self, c):
        was, self.cable = self.cable, c
        self.cable_since = self.t
        dual = self.fusb[0x02] == 0x20
        if c == "none" and was == "accessory" and self.o["chip_stuck"]:
            self.ghost = True                                   # the chip goes on reporting an accessory
        if c == "none" and getattr(self, "ghost", False):
            self.ports[0] = 0x2A0
            self.note("cable", c, "not noticed by the chip")
            self.check()
            return was
        self.ghost = False
        self.ports[0] = 0x603 if c == "accessory" and not self.o["empty"] else 0x2A0
        acc = c == "accessory" and dual
        self.fusb[0x11], self.fusb[0x12] = {"accessory": (0x19, 0x10) if acc else (0, 0), "pc": (0x2B, 0x08), "charger": (0x1F, 0x08), "dead_pc": (0x2B, 0x08), "none": (0, 0),
                                            "strange": (0x19, 0x10)}[c]
        if not (self.o["id_stuck"] and self.pm.get(0x2C510) == 0):
            self.pm[0x2C510] = 0 if acc or c == "strange" else 1
        if self.o["id_low"]:
            self.pm[0x2C510] = 0                                # as Windows leaves it on the phone
        if self.o["dead"] is not None and self.role == 2 and hasattr(self, "chan") and c != was:
            self.replugged(c)
        foreign = c in ("pc", "strange", "charger")
        self.pm[0x21310], self.pm[0x2130D] = (4, 8) if foreign else (1, 0)
        self.note("cable", c)
        self.check()
        return was

    def note(self, *a):
        self.log.append((self.t // MS,) + a)

    def bad(self, text):
        self.problems.append(f"{self.t // MS} ms: {text}")
        raise Violation(text)

    def boost(self):
        return self.pm[0x21242] & 1

    def check(self):
        on = self.boost()
        if on and self.boost_since is None:
            self.boost_since = self.t
        if not on and self.boost_since is not None:
            self.boosts.append((self.boost_since // MS, self.t // MS))
            self.boost_since = None

    # ---- PMIC ----
    def pm_write(self, addr, v):
        p, r = addr >> 8, addr & 0xFF
        if p not in (0x211, 0x212):
            self.bad(f"write to {addr:05X}")
        if p in self.o["denied"]:
            return False
        if r == 0xD0:
            self.unlocked = p if v == 0xA5 else None
            return True
        if (p, r) not in ((0x211, 0xF1), (0x211, 0xF3), (0x211, 0xF6), (0x212, 0x42)):
            self.bad(f"write to {addr:05X}")
        if r >= 0xF0 and self.unlocked != p:
            self.bad(f"{addr:05X} written without unlocking")
        self.unlocked = None
        old = self.pm[addr]
        allowed = {0xF1: 0x0C, 0xF3: 0x03, 0xF6: 0x04, 0x42: 0x01}[r]
        if (old ^ v) & ~allowed & 0xFF:
            self.bad(f"{addr:05X}: {old:02X} -> {v:02X} changes other bits")
        if addr == 0x21242 and v & 1 and not old & 1:
            self.note("5V on")
            if self.cable != "accessory":
                self.bad(f"5 V on with cable '{self.cable}'")
            if self.pm[0x21310] & 6 or self.pm[0x2130D] & 0x38:
                self.bad("5 V on against a foreign voltage")
            if self.asleep:
                self.bad("5 V on after the system went down")
            if self.role != 1:
                self.bad("5 V on without the host role")
            if self.pm[0x211F1] & 0x0C != 8 or not self.pm[0x211F6] & 4 or self.pm[0x211F3] & 3 != 3:
                self.bad("5 V on before the block was set up")
            if self.faults_left:
                self.faults_left -= 1
                self.pm[0x21310] |= 0x10
        if addr == 0x21242 and old & 1 and not v & 1:
            self.note("5V off")
            self.pm[0x21310] &= ~0x18
        self.pm[addr] = v
        self.check()
        return True

    # ---- USB block: who has power, and when Windows touches it ----
    def powered(self):
        return self.usb_power and self.usb_clocks[0x0F008] and self.usb_clocks[0x0F03C]

    def later(self, ms, f):
        self.plan.append((int(self.t) // MS + ms, f))
        self.plan.sort(key=lambda x: x[0])

    # The device role and the PC, switched on by the option "dead".
    def device_starts(self):
        self.born += 1
        me = self.born
        self.address = 0
        self.wedged = self.o["dead"] > 0 or (self.o["race"] and self.cable == "pc" and not self.cable_bit)
        self.o["dead"] = max(0, self.o["dead"] - 1)
        self.own_power()
        self.bit_later()
        if not self.wedged:
            self.later(1500, lambda: me == self.born and self.replugged(self.cable))

    def bit_later(self):
        self.later(self.o["op3touch"], lambda: setattr(self, "cable_bit", int(bool(self.powered()) and self.cable in ("pc", "charger"))))

    def replugged(self, c):
        self.address = 0
        if self.wedged:                                         # keeps its power and hears nothing
            return
        me = self.born
        if c == "pc":
            self.own_power()
            self.bit_later()
            self.later(1200, lambda: me == self.born and self.cable == "pc" and self.role == 2 and setattr(self, "address", 5))
        else:
            self.later(7000 if c == "charger" else 300, lambda: me == self.born and self.cable == c and self.role == 2 and self.cut_power())

    def cut_power(self):
        self.cable_bit = 0
        """The power manager takes away what the old role had."""
        self.usb_power = 1 if self.o["power_stuck"] else 0
        if not self.usb_power:
            self.usb_clocks = dict.fromkeys(self.usb_clocks, 0)

    def set_role(self, role):
        old, self.role = self.role, {1: 1, 2: 2, 4: 0, 5: 2}[role]
        self.saved = None if role == 5 else role
        self.note("role", self.role)
        if self.o["freeze_on_end"] and role == 4:
            self.frozen = self.t // MS
            self.bad("frozen on purpose")
        if self.role != 2:
            self.born += 1
            self.address = 0
        if old and old != self.role and self.o["cut"]:
            self.later(self.o["off_after"], self.cut_power)
        if self.role:
            now = self.role
            for ms in self.o["touch_after"]:
                self.later(ms, lambda: self.role == now and self.touch())
            self.later(max(self.o["touch_after"]) + 20, lambda: self.role == now and self.own_power())
            if self.role == 2 and self.o["dead"] is not None:
                self.device_starts()

    def touch(self):
        if not self.powered():
            self.frozen = self.t // MS
            self.bad("Windows writes to the USB controller without power: the phone freezes")

    def own_power(self):
        self.usb_power = 1
        self.usb_clocks = dict.fromkeys(self.usb_clocks, 1)

    # ---- memory-mapped blocks ----
    def io_write(self, phys, v):
        if 0x04C00000 <= phys < 0x05000000 or 0x04400000 <= phys < 0x04C00000:
            is_read = phys >= 0x04C00000
            ch, r = divmod(phys - (0x04C00000 if is_read else 0x04400000), 0x8000)
            c = self.chan.setdefault((is_read, ch), {0x08: 0, 0x18: 0, 0x10: 0})
            c[r] = v
            if r == 0:
                ppid = self.ppids.get(ch)
                reg = v >> 4 & 0xFF
                op = v >> 27
                c[0x08] = 1
                if is_read:
                    if op != 1:
                        self.bad("write through a read channel")
                    c[0x18] = self.pm.get(ppid << 8 | reg, 0)
                    if self.rng.random() < self.o["noise"]:         # another driver used the channel at the same time
                        c[0x18] = self.rng.choice((0, 1, 4, 0x10, 0xFF))
                    if self.o["blind_from"] is not None and ppid == 0x2C5 and self.t >= self.o["blind_from"] * MS:
                        c[0x08] = 3
                else:
                    if op != 0:
                        self.bad("unexpected command on a write channel")
                    if not self.pm_write(ppid << 8 | reg, c[0x10] & 0xFF):
                        c[0x08] = 5
            return
        if 0x00300000 <= phys < 0x00384000:
            r = phys - 0x00300000
            if r == 0x0F004 or r in self.usb_clocks:
                if self.role != 0:
                    self.bad("USB power changed while a role is active")
                if r == 0x0F004:
                    self.usb_power = 0 if v & 1 else 1
                    self.bit_later()
                else:
                    if v & 1 and not self.usb_power:
                        self.bad("USB clock on without power")
                    self.usb_clocks[r] = v & 1
                return
            if r not in (0x52004, 0x26008, 0x26020, 0x26024):
                self.bad(f"clock register {r:05X} written")
            if r == 0x52004 and (v ^ self.gcc[r]) & ~(1 << 15):
                self.bad("somebody else's clock vote changed")
            self.gcc[r] = v & ~1 if r == 0x26020 else v
            return
        if phys in (0x01047000, 0x01048000):
            self.pins[phys >> 12 & 1 ^ 1] = v
            return
        if 0x075B5000 <= phys < 0x075B6000:
            self.qup_access()
            r = phys & 0xFFF
            if r == 0x00C:
                self.qup, self.fifo, self.rx = {0x004: 4}, [], []
            elif r == 0x004:
                self.qup[4] = 4 | v & 3
                if v & 3 == 0:
                    self.fifo, self.rx = [], []
                elif v & 3 == 1 and self.fifo:
                    self.transfer()
            elif r == 0x110:
                self.fifo += [v & 0xFFFF, v >> 16]
            else:
                self.qup[r] = v
            return
        self.bad(f"write to physical {phys:08X}")

    def io_read(self, phys):
        if 0x0400F000 <= phys < 0x04010000:
            r = phys & 0xFFF
            return 0x20010000 if r == 0 else self.ppids.get((r - 0x800) // 4, 0) << 8 if r >= 0x800 else 0
        if 0x04400000 <= phys < 0x05000000:
            is_read = phys >= 0x04C00000
            ch, r = divmod(phys - (0x04C00000 if is_read else 0x04400000), 0x8000)
            return self.chan.get((is_read, ch), {}).get(r, 0)
        if 0x00300000 <= phys < 0x00384000:
            r = phys - 0x00300000
            if r == 0x0F004:
                return 0x80000000 if self.usb_power else 1
            if r in self.usb_clocks:
                return 1 if self.usb_clocks[r] else 0x80000000
            if r == 0x25004:
                return 0 if self.gcc[0x52004] & 1 << 15 else 0x80000000
            if r == 0x26008:
                return self.gcc[r] & 1 | (0 if self.gcc[r] & 1 else 0x80000000)
            if r == 0x26020:
                return self.gcc[r] & 1 | (0 if self.gcc[0x26008] & 1 else 0x80000000)
            return self.gcc.get(r, 0)
        if 0x06A00000 <= phys < 0x06A01000:
            if self.role != 1 or not self.powered():
                self.bad("USB controller read without power or in another role")
            r = phys & 0xFFF
            if r not in (0, 0x420, 0x430):
                self.bad(f"controller register {r:03X}")
            return 0x01100020 if r == 0 else self.ports[r >> 4 & 1]
        if 0x06A0C000 <= phys < 0x06A0D000 or 0x06AF8000 <= phys < 0x06AF9000:
            if not self.powered():
                self.frozen = self.t // MS
                self.bad("USB controller read without power")
            if self.role == 1:
                self.bad("device registers read as a host")
            known = {0x06A0C700: self.address << 3, 0x06A0C704: 0x80000000, 0x06A0C70C: 0x00820000, 0x06A0C110: 0x2000,
                     0x06A0C200: 0x2400, 0x06AF8810: 0x10000000 | self.cable_bit << 20}
            if phys not in known:
                self.bad(f"controller register {phys:08X}")
            return known[phys]
        if phys in (0x01047000, 0x01048000):
            return self.pins[phys >> 12 & 1 ^ 1]
        if 0x075B5000 <= phys < 0x075B6000:
            self.qup_access()
            r = phys & 0xFFF
            if r == 0x018:
                return 0x20 if self.rx else 0
            if r == 0x218:
                return self.rx.pop(0) if self.rx else 0
            return self.qup.get(r, 0)
        self.bad(f"read of physical {phys:08X}")

    def qup_access(self):
        if not (self.gcc[0x52004] & 1 << 15 and self.gcc[0x26008] & 1):
            self.bad("I2C block touched with its clock off")

    def transfer(self):
        words, self.fifo = [w for w in self.fifo if w], []
        if any(p >> 2 & 15 != 3 for p in self.pins):
            self.bad("transfer with the pins not on I2C7")
        if self.qup.get(0x400) != 0x35D or self.qup.get(0) != 0x20F:
            self.bad("I2C block not set up")
        if words[0] & 0xFF00 != 0x100 or words[0] >> 1 & 0x7F != 0x21:
            self.bad(f"I2C address {words[0]:04X}")
        self.qup_words += 1
        if not self.o["chip"]:
            self.qup[0x404] = 8
            return
        self.qup[0x404] = 0
        if words[0] & 1:
            if words[1] != 0x401 or self.qup.get(0x208) != 1:
                self.bad("read request")
            self.rx = [self.fusb.get(self.pointer, 0)]
            return
        if self.qup.get(0x150) != len(words) or words[-1] >> 8 != 3 or any(w >> 8 != 2 for w in words[1:-1]):
            self.bad("write request")
        data = [w & 0xFF for w in words[1:]]
        self.pointer = data[0]
        if self.pointer == 0x13:
            self.bad("interrupt register read")
        if len(data) == 2:
            if data[0] != 0x02 or data[1] not in (0x20, 0x04):
                self.bad(f"FUSB301 register {data[0]:02X} = {data[1]:02X}")
            if self.boost():
                self.bad("chip restarted with 5 V on")
            self.fusb[2] = data[1]
            self.ghost = False                                  # starting over clears its memory
            if self.o["id_stuck"] and data[1] == 0x04:
                self.pm[0x2C510] = 1
            since = self.cable_since
            self.set_cable(self.cable)
            self.cable_since = since

    # ---- processor and kernel ----
    def cpu(self, base):
        self.ppids = {0x10: 0x210, 0x11: 0x211, 0x12: 0x212, 0x13: 0x213, 0x20: 0x2C4, 0x21: 0x2C5, 0x22: 0x3C0}
        self.chan = {}
        m = self.m = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        pe = PE
        img = relocated(base)
        m.mem_map(base, (len(img) + 0xFFF) & ~0xFFF)
        m.mem_write(base, img)
        for a, n in ((STUBS, 0x4000), (HEAP, 0x40000), (STACK, 0x40000), (IO, 0x400000), (RET, 0x1000)):
            m.mem_map(a, n)
        self.entry = base + pe.OPTIONAL_HEADER.AddressOfEntryPoint
        self.names = {}
        delta = base - PE.OPTIONAL_HEADER.ImageBase
        for d in PE.DIRECTORY_ENTRY_IMPORT:
            for i in d.imports:
                a = STUBS + 4 * len(self.names)
                self.names[a] = i.name.decode()
                m.mem_write(i.address + delta, struct.pack("<I", a | 1))
        m.mem_write(STUBS, b"\x00\xbf" * 0x1000)
        m.hook_add(UC_HOOK_CODE, self.on_stub, begin=STUBS, end=STUBS + 0x3FFF)
        m.hook_add(UC_HOOK_MEM_READ, self.on_read, begin=IO, end=IO + 0x3FFFFF)
        m.hook_add(UC_HOOK_MEM_WRITE, self.on_write, begin=IO, end=IO + 0x3FFFFF)
        self.heap = HEAP + 0x1000
        self.error = None
        self.strike = 0
        self.on_role = lambda role: None
        self.irql = 0

    def alloc(self, n):
        a, self.heap = self.heap, self.heap + (n + 15 & ~15)
        return a

    def u32(self, a):
        return struct.unpack("<I", self.m.mem_read(a, 4))[0]

    def w32(self, a, *v):
        self.m.mem_write(a, struct.pack("<%dI" % len(v), *[x & 0xFFFFFFFF for x in v]))

    def text(self, a):
        s = b""
        while (c := bytes(self.m.mem_read(a, 2))) != b"\0\0":
            s += c
            a += 2
        return s.decode("utf-16le")

    def phys(self, a):
        for v, (p, n) in self.maps.items():
            if v <= a < v + n:
                return p + a - v
        self.bad(f"access to unmapped {a:08X}")

    def guard(self, f, *a):
        try:
            return f(*a)
        except Violation:
            self.m.emu_stop()
            self.error = self.problems[-1]

    def on_read(self, m, kind, addr, size, value, x):
        def go():
            if size != 4 or addr & 3:
                self.bad("register access is not 32 bits")
            self.w32(addr, self.io_read(self.phys(addr)))
        self.guard(go)

    def on_write(self, m, kind, addr, size, value, x):
        def go():
            if size != 4 or addr & 3:
                self.bad("register access is not 32 bits")
            self.io_write(self.phys(addr), value & 0xFFFFFFFF)
        self.guard(go)

    def advance(self, dt):
        end = self.t + dt
        while self.plan and self.plan[0][0] * MS <= end:
            when, f = self.plan.pop(0)
            self.t = max(self.t, when * MS)
            f()
        self.t = max(self.t, end)
        slow = self.o["id_stuck"] or self.o["chip_stuck"]
        if self.boost() and self.cable != "accessory" and self.t - max(self.cable_since, self.boost_since or 0) > (3600 if slow else 700 if self.o["id_low"] else 350) * MS:
            self.bad(f"5 V still on {(self.t - self.cable_since) // MS} ms after the accessory left")

    def on_stub(self, m, addr, size, x):
        name = self.names.get(addr)
        if name:
            self.guard(self.kernel, name)

    def kernel(self, name):
        m = self.m
        r = [m.reg_read(q) for q in (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)]
        sp = m.reg_read(UC_ARM_REG_SP)
        arg = lambda i: self.u32(sp + 4 * (i - 4))
        if sp & 7:
            self.bad(f"{name}: stack not aligned")
        if self.irql and name not in ("KeStallExecutionProcessor", "KeReleaseSpinLock"):
            self.bad(f"{name} at DISPATCH_LEVEL")
        ret = 0
        if name == "KeStallExecutionProcessor":
            self.advance(r[0] * 10)
        elif name == "KeAcquireSpinLockRaiseToDpc":
            self.irql = 2
        elif name == "KeReleaseSpinLock":
            self.irql = 0
            if self.strike and self.cable == "accessory" and self.role == 1:
                self.strike -= 1
                if not self.strike:                                 # between two register accesses of the worker
                    keep = self.m.context_save()
                    self.power_down()
                    self.m.context_restore(keep)
        elif name == "KeQueryInterruptTime":
            m.reg_write(UC_ARM_REG_R1, self.t >> 32)
            ret = self.t & 0xFFFFFFFF
        elif name == "KeDelayExecutionThread":
            self.advance(-struct.unpack("<q", m.mem_read(r[2], 8))[0])
        elif name == "KeWaitForMultipleObjects":
            ret = self.wait(arg(6), r[1])
        elif name in ("KeInitializeEvent", "KeInitializeSpinLock"):
            self.w32(r[0], 0)
        elif name == "KeSetEvent":
            self.w32(r[0], 1)
        elif name == "MmMapIoSpaceEx":
            phys, n, prot = r[0] | r[1] << 32, r[2], r[3]
            ok = {0x0400F000: 0x202, 0x00300000: 0x204, 0x01047000: 0x204, 0x075B5000: 0x204, 0x06A00000: 0x202,
                  0x06A0C000: 0x202, 0x06AF8000: 0x202}
            if phys not in ok and not 0x04400000 <= phys < 0x05000000:
                self.bad(f"maps {phys:08X}")
            if 0x04400000 <= phys < 0x04C00000 and self.ppids.get((phys - 0x04400000) >> 15) not in (0x211, 0x212):
                self.bad("write access to a foreign peripheral")
            ret = self.next_map
            self.next_map += n + 0xFFF & ~0xFFF
            self.maps[ret] = (phys, n)
        elif name == "MmUnmapIoSpace":
            if self.maps.get(r[0], (0, 0))[1] != r[1]:
                self.bad("wrong unmap")
            del self.maps[r[0]]
        elif name == "IoGetDeviceInterfaces":
            if bytes(m.mem_read(r[0], 4)) != struct.pack("<I", 0x5E837B9C):
                self.bad("wrong interface")
            there = self.o["urs"] and self.t >= self.o["urs_from"] * MS
            s = ("\\??\\ACPI#QCOM24B6" + "\0" if there else "") + "\0"
            a = self.alloc(2 * len(s))
            m.mem_write(a, s.encode("utf-16le"))
            self.w32(r[3], a)
            self.pool.add(a)
        elif name == "ExFreePoolWithTag":
            self.pool.remove(r[0])
        elif name == "RtlInitUnicodeString":
            n = 2 * len(self.text(r[1]))
            m.mem_write(r[0], struct.pack("<HHI", n, n + 2, r[1]))
        elif name in ("ZwCreateFile", "ZwCreateKey", "ZwOpenKey"):
            path = self.text(self.u32(self.u32(r[2] + 8) + 4))
            if name == "ZwCreateFile" and (path != "\\??\\ACPI#QCOM24B6" or arg(8) != 0x20 or not r[1] & 0x100000):
                self.bad("role switch opened wrongly")
            if name != "ZwCreateFile" and "op3usbc" not in path and "QCOM24B6" not in path:
                self.bad("key " + path)
            self.next_handle += 4
            self.handles[self.next_handle] = path
            self.w32(r[0], self.next_handle)
        elif name == "ZwClose":
            del self.handles[r[0]]
        elif name == "ZwDeviceIoControlFile":
            code, inp, n = arg(5), arg(6), arg(7)
            if code == 0x2A0010:
                self.w32(arg(8), self.role)
            elif code == 0x2A000C and n == 4:
                role = self.u32(inp)
                self.role_calls.append((self.t // MS, role))
                self.on_role(role)
                if self.o["role_fails"]:
                    ret = 0xC0000001
                else:
                    if self.boost():
                        self.bad("role changed with 5 V on")
                    self.set_role(role)
                    self.advance(4 * MS)
            else:
                self.bad(f"request {code:08X}")
        elif name == "ZwDeleteValueKey":
            if "QCOM24B6" not in self.handles[r[0]] or self.text(self.u32(r[1] + 4)) != "RoleSwitchMode":
                self.bad("deletes a wrong value")
            ret = 0 if self.saved is not None else 0xC0000034
            self.saved = None
        elif name == "ZwSetValueKey":
            if "op3usbc" not in self.handles[r[0]] or arg(5) > 512:
                self.bad("writes a wrong value")
            raw = bytes(m.mem_read(arg(4), arg(5)))
            what = self.text(self.u32(r[1] + 4))
            self.values[what] = raw
            if what == "Restarting":
                if (r[3], len(raw)) != (4, 4):
                    self.bad("the mark is not a number")
                self.mark, = struct.unpack("<I", raw)
                self.note("mark", self.mark)
            if what != "Log":
                if what not in ("Restarting", "RegistersSilent", "RegistersLinked"):
                    self.bad("value " + what)
                m.reg_write(UC_ARM_REG_R0, 0)
                m.reg_write(UC_ARM_REG_PC, m.reg_read(UC_ARM_REG_LR))
                return
            self.events = [struct.unpack_from("<IHH", raw, i) for i in range(0, len(raw), 8)]
            self.saves = getattr(self, "saves", 0) + 1
        elif name == "ZwQueryValueKey":
            if r[2] != 2 or self.text(self.u32(r[1] + 4)) != "Restarting" or arg(4) < 16:
                self.bad("wrong query")
            if self.mark is None:
                ret = 0xC0000034
            else:
                self.w32(r[3], 0, 4, 4, self.mark)
                self.w32(arg(5), 16)
        elif name == "PsCreateSystemThread":
            self.thread = (arg(5), arg(6))
            self.next_handle += 4
            self.handles[self.next_handle] = "thread"
            self.w32(r[0], self.next_handle)
        elif name == "ObReferenceObjectByHandle":
            self.w32(arg(4), HEAP + 0x800)
            self.refs = 1
        elif name == "ObfDereferenceObject":
            self.refs = 0
        elif name == "PsTerminateSystemThread":
            self.ended = True
            m.emu_stop()
            return
        elif name == "KeWaitForSingleObject":
            if r[0] == HEAP + 0x800 and not getattr(self, "ended", False):
                self.bad("waits for a thread that still runs")
        elif name == "PoRegisterPowerSettingCallback":
            self.callback = (r[2], r[3])
            self.w32(arg(4), 0x5555)
        elif name == "PoUnregisterPowerSettingCallback":
            self.callback = None
        elif name == "IoCreateDevice":
            dev, ext = self.alloc(0x100), self.alloc(r[1] + 0x40)
            self.w32(dev + 0x28, ext)
            self.w32(dev + 0x1C, 0x80)
            self.w32(arg(6), dev)
            self.dev, self.ext = dev, ext
        elif name == "IoAttachDeviceToDeviceStack":
            ret = self.lower = HEAP + 0x900
        elif name in ("IofCallDriver", "PoCallDriver"):
            if r[0] != self.lower:
                self.bad("request sent elsewhere")
            self.passed = name
            loc = self.u32(r[1] + 0x60) - (0x28 if self.sync else 0)
            if self.sync:
                fn, ctx = self.u32(loc + 0x20), self.u32(loc + 0x24)
                self.w32(ctx, 1)
                self.completion = fn
        elif name == "IofCompleteRequest":
            self.completed = self.u32(r[0] + 0x18)
        elif name in ("ZwFlushKey", "PoStartNextPowerIrp", "IoDetachDevice", "IoDeleteDevice"):
            pass
        else:
            self.bad("unexpected call " + name)
        m.reg_write(UC_ARM_REG_R0, ret & 0xFFFFFFFF)
        m.reg_write(UC_ARM_REG_PC, m.reg_read(UC_ARM_REG_LR))

    def wait(self, timeout, objects):
        if self.irql:
            self.bad("waits at DISPATCH_LEVEL")
        disp = self.u32(objects + 4)
        limit = None if not timeout else self.t - struct.unpack("<q", self.m.mem_read(timeout, 8))[0]
        if limit is None:
            self.infinite_waits += 1
        while True:
            if self.stop_at is not None and self.t >= self.stop_at * MS:
                return 0
            if self.u32(disp):
                self.w32(disp, 0)
                return 1
            stops = [x for x in (limit, self.stop_at * MS if self.stop_at is not None else None, self.plan[0][0] * MS if self.plan else None) if x is not None]
            nxt = max(min(stops), self.t + 1)
            self.advance(nxt - self.t)
            if limit is not None and self.t >= limit:
                return 0x102

    def call(self, fn, *args, sp=STACK + 0x3F000):
        m = self.m
        keep = [0x40000000 + i for i in range(8)]
        for q, v in zip(SAVED, keep):
            m.reg_write(q, v)
        for q, v in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), args):
            m.reg_write(q, v & 0xFFFFFFFF)
        m.reg_write(UC_ARM_REG_SP, sp)
        m.reg_write(UC_ARM_REG_LR, RET | 1)
        self.error = None
        try:
            m.emu_start(fn | 1, RET, count=400_000_000)
        except UcError as e:
            raise AssertionError(f"crash {e} at {m.reg_read(UC_ARM_REG_PC):08X}")
        if self.error:
            raise AssertionError(self.error)
        if m.reg_read(UC_ARM_REG_PC) == RET:
            assert m.reg_read(UC_ARM_REG_SP) == sp and [m.reg_read(q) for q in SAVED] == keep, "registers not restored"
        return m.reg_read(UC_ARM_REG_R0)

    # ---- Windows drives the driver ----
    def irp(self, major, minor, power=None):
        irp, stack = self.alloc(0x80), self.alloc(0xC0) + 0x50
        self.m.mem_write(irp, b"\0" * 0x80)
        self.w32(irp + 0x60, stack)
        self.w32(irp + 0x18, 0xC00000BB)
        self.m.mem_write(irp + 0x23, b"\x03")
        self.m.mem_write(stack, bytes([major, minor]))
        if power:
            self.w32(stack + 8, 0, power[0], power[1], 0)
        self.sync = major == 0x1B and minor == 0
        self.passed = self.completed = None
        fn = self.u32(self.driver + 0x38 + 4 * major)
        return self.call(fn & ~1, self.dev, irp, sp=STACK + 0x1F000)

    def load(self):
        self.driver, dx = self.alloc(0x100), self.alloc(0x20)
        self.w32(self.driver + 0x18, dx)
        assert self.call(self.entry, self.driver, 0) == 0
        assert self.call(self.u32(dx + 4) & ~1, self.driver, HEAP + 0x900) == 0
        assert self.irp(0x1B, 0) == 0 and self.completed == 0 and self.passed
        self.set_display(self.o["display"])
        return self

    def set_display(self, on):
        a = self.alloc(4)
        self.w32(a, on)
        fn, ctx = self.callback
        keep = [self.m.reg_read(q) for q in range(66, 82)]          # the callback runs on another processor
        ctxsave = self.m.context_save()
        self.nested(fn & ~1, 0, a, 4, ctx)
        self.m.context_restore(ctxsave)

    def nested(self, fn, *args):
        """Runs driver code in a second thread while the worker is inside a kernel call."""
        m2 = self.m
        regs = (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3)
        for q, v in zip(regs, args):
            m2.reg_write(q, v & 0xFFFFFFFF)
        m2.reg_write(UC_ARM_REG_SP, STACK + 0xF000)
        m2.reg_write(UC_ARM_REG_LR, RET + 0x100 | 1)
        irql, self.irql = self.irql, 0
        m2.emu_start(fn | 1, RET + 0x100, count=5_000_000)
        self.irql = irql
        if self.error:
            raise Violation(self.error)

    def power_down(self):
        """A system power request comes in while the worker is wherever it is."""
        save = self.m.context_save()
        irp, stack = self.alloc(0x80), self.alloc(0xC0) + 0x50
        self.m.mem_write(irp, b"\0" * 0x80)
        self.w32(irp + 0x60, stack)
        self.m.mem_write(stack, bytes([0x16, 2]))
        self.w32(stack + 8, 0, 0, 6, 0)
        self.sync = False
        self.passed = None
        self.nested(self.u32(self.driver + 0x38 + 4 * 0x16) & ~1, self.dev, irp)
        self.asleep = True
        self.note("system down")
        self.m.context_restore(save)

    def run(self, until, *plan):
        self.plan = sorted(self.plan + list(plan), key=lambda p: p[0])
        self.stop_at = until
        self.events = []
        fn, ctx = self.thread
        self.ended = False
        self.call(fn & ~1, ctx)
        assert self.ended, "thread did not end"
        return self

    def end(self):
        self.irp(0x1B, 2)
        assert not self.maps, "mappings left"
        assert not self.handles, f"handles left {self.handles}"
        assert not self.pool, "pool left"
        assert not self.boost(), "5 V left on"
        assert self.refs == 0 and self.callback is None
        assert not self.gcc[0x26008] & 1, "clock left on"
        assert bool(self.gcc[0x52004] & 1 << 15) == self.o["vote"], "clock vote left"
        return self

    def names_of(self):
        return [NAME[e[1]] for e in self.events]


def ph(**o):
    return Phone(**o).load()


def plug(p, c):
    return lambda: p.set_cable(c)


TESTS = []


def test(f):
    TESTS.append(f)
    return f


@test
def nothing_attached(b):
    p = ph(base=b).run(20000).end()
    assert p.role == 2 and not p.role_calls and not p.boosts and p.names_of() == ["START", "CHIP", "GPIO", "ROLE", "STOP"], p.names_of()
    assert p.saves <= 3


@test
def accessory(b):
    p = ph(base=b)
    p.run(12000, (3000, plug(p, "accessory")), (9000, plug(p, "none"))).end()
    (on, off), = p.boosts
    assert 3000 < on < 5000 and 9000 <= off < 9350, p.boosts
    assert [r for _, r in p.role_calls] == [4, 1, 4, 5] and p.role == 2 and p.saved is None
    assert "ATTACH" in p.names_of() and "DETACH" in p.names_of() and "FAULT" not in p.names_of()


@test
def saved_role_is_removed_at_once(b):
    p = ph(base=b)
    seen = []
    p.run(9000, (2000, plug(p, "accessory")), (8000, lambda: seen.append((p.role, p.saved, p.boost()))))
    assert seen == [(1, None, 1)], seen


@test
def many_times(b):
    p = ph(base=b)
    plan = []
    for i in range(12):
        plan += [(2000 + 5000 * i, plug(p, "accessory")), (4500 + 5000 * i, plug(p, "none"))]
    p.run(66000, *plan).end()
    assert len(p.boosts) == 12 and p.role == 2 and len(p.events) == 64


@test
def pc_never_gets_voltage(b):
    for start in ("pc", "none"):
        p = ph(base=b, cable=start)
        p.run(30000, *[(1000 * i, plug(p, "pc" if i % 4 else "none")) for i in range(1, 28)]).end()
        assert not p.boosts and not p.role_calls and p.role == 2


@test
def pc_with_disturbed_reads(b):
    for seed in range(6):
        p = ph(base=b, cable="pc", noise=0.3)
        p.rng.seed(seed)
        p.run(15000).end()
        assert not p.boosts


@test
def accessory_with_disturbed_reads(b):
    for seed in range(4):
        p = ph(base=b, noise=0.03)
        p.rng.seed(seed)
        p.run(15000, (2000, plug(p, "accessory")), (9000, plug(p, "none"))).end()
        assert p.boosts and p.role == 2


@test
def strange_cable_is_refused(b):
    p = ph(base=b)
    p.run(9000, (2000, plug(p, "strange")), (7000, plug(p, "none"))).end()
    assert not p.boosts and not p.role_calls and p.names_of().count("BOOST_REFUSED") <= 1 and p.saves < 12


@test
def accessory_swapped_for_pc(b):
    for gap in (0, 30, 150, 600):
        p = ph(base=b)
        p.run(14000, (2000, plug(p, "accessory")), (7000, plug(p, "none")), (7000 + gap, plug(p, "pc"))).end()
        assert len(p.boosts) == 1 and p.role == 2


@test
def attached_at_start(b):
    p = ph(base=b, cable="accessory").run(5000)
    assert [r for _, r in p.role_calls][:2] == [4, 1] and len(p.boosts) == 1 and p.boosts[0][0] < 3000, (p.role_calls, p.boosts)


@test
def pulled_during_role_change(b):
    for dt in range(0, 900, 60):
        p = ph(base=b)

        def pull(p=p):
            p.set_cable("none")
        try:
            p.run(9000, (2000, plug(p, "accessory")), (2100 + dt, pull)).end()
        except AssertionError as e:
            # 5 V may start in the very moment of unplugging; the port is open then and they go off at the next look
            assert "5 V on with cable 'none'" in str(e), e
            continue
        assert p.role == 2


@test
def inrush_fault_once(b):
    p = ph(base=b, faults=1)
    p.run(12000, (2000, plug(p, "accessory")), (9000, plug(p, "none"))).end()
    assert len(p.boosts) == 2 and p.boosts[1][1] >= 9000 and "FAULT" in p.names_of() and "LATCHED" not in p.names_of()


@test
def short_circuit(b):
    p = ph(base=b, faults=99)
    p.run(20000, (2000, plug(p, "accessory")), (15000, plug(p, "none"))).end()
    assert len(p.boosts) == 3 and all(e - s <= 170 for s, e in p.boosts), p.boosts
    assert "LATCHED" in p.names_of() and p.role == 2


@test
def many_devices_on_one_adapter(b):
    """Every device plugged into the adapter may trip the current limit once. That must not add up."""
    p = ph(base=b)

    def trip():
        assert p.boost()
        p.pm[0x21310] |= 0x10
    p.run(70000, (2000, plug(p, "accessory")), *[(8000 + 6000 * i, trip) for i in range(9)], (65000, plug(p, "none"))).end()
    assert len(p.boosts) == 10 and p.boosts[-1][1] >= 65000 and "LATCHED" not in p.names_of()


@test
def slow_role_change_is_in_the_log(b):
    p = ph(base=b)
    seen = []
    p.on_role = lambda role: seen.append((role, [NAME[e[1]] for e in p.events][-1]))
    p.run(9000, (2000, plug(p, "accessory")), (6000, plug(p, "none"))).end()
    assert seen == [(4, "ROLE_ASKED"), (1, "ROLE_ASKED"), (4, "ROLE_ASKED"), (5, "ROLE_ASKED")], seen


@test
def works_again_after_short_circuit(b):
    p = ph(base=b, faults=3)
    p.run(20000, (2000, plug(p, "accessory")), (8000, plug(p, "none")), (11000, plug(p, "accessory"))).end()
    assert len(p.boosts) == 4 and p.boosts[3][0] > 11000


@test
def chip_in_device_mode(b):
    p = ph(base=b, modes=0x04)
    p.run(9000, (3000, plug(p, "accessory"))).end()
    assert p.fusb[2] == 0x20 and len(p.boosts) == 1


@test
def id_line_not_set_up(b):
    p = ph(base=b, id_line=False)
    p.run(12000, (3000, plug(p, "accessory")), (9000, plug(p, "none"))).end()
    assert len(p.boosts) == 1 and p.role == 2 and p.boosts[0][1] < 9350


@test
def id_line_saves_i2c(b):
    p = ph(base=b)
    p.run(60000).end()
    assert p.qup_words <= 6, p.qup_words


@test
def no_chip(b):
    for o in (dict(chip=False), dict(chip_id=0x33)):
        p = ph(base=b, **o)
        p.run(60000, (3000, plug(p, "accessory"))).end()
        assert not p.boosts and not p.role_calls and p.infinite_waits


@test
def no_chip_but_host_left_over(b):
    p = ph(base=b, chip=False, saved_role=1).run(5000).end()
    assert p.role == 2 and p.saved is None


@test
def host_left_over(b):
    p = ph(base=b, saved_role=1).run(5000).end()
    assert p.role == 2 and p.saved is None
    p = ph(base=b, saved_role=1, cable="pc").run(5000).end()
    assert p.role == 2 and p.saved is None and not p.boosts
    p = ph(base=b, saved_role=1, cable="accessory").run(5000)
    assert len(p.boosts) == 1 and p.boosts[0][0] < 1000


@test
def voltage_left_on(b):
    for c in ("none", "pc"):
        p = ph(base=b, leftover=True, cable=c).run(3000).end()
        assert p.boosts[0][1] < 100 and "LEFTOVER" in p.names_of()


@test
def role_switch_late(b):
    p = ph(base=b, urs_from=6)
    p.o["urs_from"] = 6000
    p.run(15000, (1000, plug(p, "accessory"))).end()
    assert len(p.boosts) == 1 and p.boosts[0][0] >= 6000


@test
def role_switch_missing(b):
    p = ph(base=b, urs=False, display=0)
    p.run(200000, (90000, plug(p, "accessory"))).end()
    assert not p.boosts and p.infinite_waits and p.saves < 8


@test
def role_refused(b):
    p = ph(base=b, role_fails=True)
    p.run(60000, (2000, plug(p, "accessory")), (30000, plug(p, "none")), (40000, plug(p, "accessory"))).end()
    assert not p.boosts and all(c[1] == 4 for c in p.role_calls), p.role_calls


@test
def writes_denied(b):
    for d in ((0x211,), (0x212,), (0x211, 0x212)):
        p = ph(base=b, denied=d)
        p.run(9000, (2000, plug(p, "accessory")), (6000, plug(p, "none"))).end()
        assert not p.boosts and p.role == 2, d


@test
def other_start_values(b):
    p = ph(base=b, otg_cfg=0x24, icfg=0x00)
    p.run(6000, (2000, plug(p, "accessory"))).end()
    assert p.pm[0x211F1] == 0x28 and p.pm[0x211F3] == 3 and len(p.boosts) == 1


@test
def display_off_means_no_polling(b):
    p = ph(base=b, display=0)
    p.run(600000).end()
    assert p.infinite_waits == 1 and p.saves <= 3


@test
def display_on_finds_the_accessory(b):
    p = ph(base=b, display=0)
    p.run(60000, (10000, plug(p, "accessory")), (30000, lambda: p.set_display(1))).end()
    assert len(p.boosts) == 1 and 30000 <= p.boosts[0][0] < 31500


@test
def stays_on_with_display_off(b):
    p = ph(base=b)
    p.run(60000, (2000, plug(p, "accessory")), (5000, lambda: p.set_display(0)), (50000, plug(p, "none"))).end()
    (on, off), = p.boosts
    assert off >= 50000 and off < 50350


@test
def system_goes_down(b):
    for when in list(range(2350, 3200, 17)) + [6000]:
        p = ph(base=b)
        p.run(9000, (2000, plug(p, "accessory")), (when, p.power_down))
        assert not p.boost(), when
        for on, off in p.boosts:
            assert off <= when + 40, (when, p.boosts)


@test
def system_goes_down_between_two_accesses(b):
    seen = set()
    for n in range(1, 60):
        p = ph(base=b)
        p.strike = n
        p.run(6000, (2000, plug(p, "accessory")))
        assert p.asleep and not p.boost(), n
        seen.add(len(p.boosts))
    assert seen == {0, 1}, seen                                     # both sides of the switch-on were hit


@test
def pc_without_voltage(b):
    for id_line in (True, False):
        p = ph(base=b, id_line=id_line)
        p.run(12000, (2000, plug(p, "dead_pc"))).end()
        assert not p.boosts and not p.role_calls


@test
def pc_without_id_line(b):
    p = ph(base=b, id_line=False, cable="pc")
    p.run(12000, (4000, plug(p, "none")), (6000, plug(p, "pc"))).end()
    assert not p.boosts and not p.role_calls and "BOOST_REFUSED" not in p.names_of()


@test
def driver_stops_with_accessory(b):
    p = ph(base=b)
    p.run(6000, (2000, plug(p, "accessory"))).end()
    assert p.role == 2 and p.saved is None and p.boosts[0][1] < 6100


@test
def id_unreadable(b):
    p = ph(base=b, blind_from=5000)
    p.run(12000, (2000, plug(p, "accessory"))).end()
    assert p.boosts[0][1] < 6500 and p.role == 2


@test
def clock_vote_of_others_kept(b):
    ph(base=b, vote=True).run(5000).end()


@test
def requests(b):
    p = ph(base=b)
    for major, minor in ((0x17, 0), (0x1B, 7), (0x1B, 1), (0x16, 3)):
        p.irp(major, minor)
        assert p.passed == ("PoCallDriver" if major == 0x16 else "IofCallDriver")
    p.irp(0x00, 0)
    assert p.completed == 0
    p.irp(0x16, 2, (1, 4))
    assert p.passed == "PoCallDriver"
    p.run(2000)
    p.irp(0x1B, 4)
    assert not p.maps
    p.irp(0x1B, 2)


@test
def old_power_goes_at_any_time(b):
    """The freeze of version 2: the power of the old role is gone when the new one touches the controller."""
    for off in (1, 4, 20, 60, 110, 350, 700, 1500, 3000):
        p = ph(base=b, off_after=off, touch_after=(1, 5, 30, 80, 120, 300))
        p.run(16000, (2000, plug(p, "accessory")), (9000, plug(p, "none"))).end()
        assert p.frozen is None and len(p.boosts) == 1 and p.role == 2, (off, p.boosts, p.role)


@test
def port_already_asleep(b):
    p = ph(base=b, asleep_port=True)
    p.run(14000, (2000, plug(p, "accessory")), (8000, plug(p, "none"))).end()
    assert p.frozen is None and len(p.boosts) == 1 and p.role == 2


@test
def old_power_never_goes(b):
    for o in (dict(power_stuck=True), dict(cut=False)):
        p = ph(base=b, **o)
        p.run(26000, (2000, plug(p, "accessory")), (12000, plug(p, "none"))).end()
        assert p.frozen is None and len(p.boosts) == 1 and p.role == 2, p.boosts


PC = dict(cable="pc", id_low=True)


@test
def good_pc_is_left_alone(b):
    for o in ({}, dict(id_low=False)):
        p = ph(base=b, dead=0, **{**PC, **o})
        p.run(90000, (40000, plug(p, "none")), (45000, plug(p, "pc"))).end()
        assert not p.role_calls and p.address == 5 and p.names_of().count("LINKED") == 2, p.names_of()
        assert p.values["RegistersLinked"][0] == 5 << 3 and p.mark is None and p.frozen is None


@test
def dead_start_is_repaired(b):
    for o in ({}, dict(id_low=False), dict(id_line=False)):
        p = ph(base=b, dead=1, **{**PC, **o})
        p.run(60000).end()
        assert [r for _, r in p.role_calls] == [4, 5] and 34000 < p.role_calls[0][0] < 36500, p.role_calls
        assert p.address == 5 and p.mark == 0 and p.saved is None and "RegistersSilent" in p.values, p.log
        assert p.names_of()[-2:] == ["LINKED", "STOP"], p.names_of()


@test
def role_waits_for_the_cable_bit(b):
    """The likely cause: a role that starts before op3touch.sys has set the bit is dead."""
    for delay in (20, 250, 700):
        p = ph(base=b, dead=1, race=True, op3touch=delay, **PC)
        p.run(60000).end()
        assert len(p.role_calls) == 2 and p.address == 5, (delay, p.log)


@test
def stays_dead(b):
    p = ph(base=b, dead=99, **PC)
    p.run(300000, *[(60000 + 30000 * i, plug(p, "pc" if i % 2 else "none")) for i in range(7)]).end()
    assert [r for _, r in p.role_calls] == [4, 5, 4, 5] and p.frozen is None and p.mark == 0, p.role_calls


@test
def old_role_keeps_its_power(b):
    """Then the new role must not be asked for, however long it takes."""
    for o in (dict(cut=False), dict(power_stuck=True)):
        p = ph(base=b, dead=99, **PC, **o)
        p.run(200000, (90000, plug(p, "none")), (100000, plug(p, "accessory")), (120000, plug(p, "none"))).end()
        assert [r for _, r in p.role_calls] == [4] and p.frozen is None and not p.boosts, p.role_calls


@test
def old_power_goes_late_in_a_restart(b):
    for off in (1, 60, 350, 599, 601, 1500, 5000, 20000, 50000):
        p = ph(base=b, dead=1, off_after=off, touch_after=(1, 5, 30, 80, 120, 300), **PC)
        p.run(120000).end()
        assert [r for _, r in p.role_calls] == [4, 5] and p.address == 5 and p.frozen is None, (off, p.role_calls)


@test
def frozen_once_never_again(b):
    p = ph(base=b, dead=1, freeze_on_end=True, **PC)
    try:
        p.run(60000)
        raise RuntimeError("did not freeze")
    except AssertionError as e:
        assert "frozen on purpose" in str(e), e
    assert p.mark == 1
    p = ph(base=b, dead=1, mark=p.mark, freeze_on_end=True, **PC)
    p.run(90000).end()
    assert not p.role_calls and "RESTART_OFF" in p.names_of() and "RegistersSilent" in p.values and p.mark == 1


@test
def charger_is_left_alone(b):
    p = ph(base=b, dead=0, cable="charger", id_low=True)
    p.run(90000).end()
    assert not p.role_calls and p.frozen is None and not p.boosts


@test
def switched_off_during_a_restart(b):
    for when in range(34500, 38500, 97):
        p = ph(base=b, dead=1, **PC)
        p.run(45000, (when, p.power_down))
        assert p.frozen is None and p.mark in (None, 0), (when, p.mark)


@test
def restart_with_display_off(b):
    p = ph(base=b, dead=1, display=0, **PC)
    p.run(120000, (70000, lambda: p.set_display(1))).end()
    assert p.role_calls[0][0] > 70000 and p.address == 5


@test
def unplugged_during_a_restart(b):
    for when in range(34500, 38500, 131):
        for back in ("pc", "accessory"):
            p = ph(base=b, dead=1, **PC)
            p.run(70000, (when, plug(p, "none")), (when + 3000, plug(p, back)), (60000, plug(p, "none"))).end()
            assert p.frozen is None and p.role == 2 and p.mark in (None, 0), (when, back, p.log)
            assert back == "pc" or len(p.boosts) == 1, (when, p.boosts)


@test
def accessory_after_a_repair(b):
    p = ph(base=b, dead=1, **PC)
    p.run(90000, (50000, plug(p, "none")), (55000, plug(p, "accessory")), (65000, plug(p, "none")), (70000, plug(p, "pc"))).end()
    assert len(p.boosts) == 1 and p.role == 2 and p.address == 5 and p.names_of().count("LINKED") == 2, p.names_of()


@test
def restart_refused(b):
    p = ph(base=b, dead=1, role_fails=True, **PC)
    p.run(90000).end()
    assert [r for _, r in p.role_calls] == [4] and p.mark == 0


@test
def id_line_stays_low(b):
    p = ph(base=b, id_stuck=True)
    p.run(16000, (2000, plug(p, "accessory")), (8000, plug(p, "none"))).end()
    assert "DETACH" in p.names_of() and p.role == 2 and p.boosts[-1][1] < 9200, p.boosts


@test
def chip_does_not_notice_unplugging(b):
    for o in (dict(chip_stuck=True), dict(chip_stuck=True, id_stuck=True)):
        p = ph(base=b, **o)
        p.run(22000, (2000, plug(p, "accessory")), (9000, plug(p, "none"))).end()
        assert "PROBE" in p.names_of() and "DETACH" in p.names_of() and p.role == 2, p.names_of()
        assert p.boosts[-1][1] < 12700, p.boosts


@test
def empty_adapter_stays_attached(b):
    p = ph(base=b, empty=True)
    seen = []
    p.run(50000, (2000, plug(p, "accessory")), (49000, lambda: seen.append((p.role, p.boost(), p.names_of().count("PROBE"), "DETACH" in p.names_of()))))
    assert seen == [(1, 1, 2, False)], seen
    p.end()


@test
def working_device_is_never_probed(b):
    p = ph(base=b)
    seen = []
    p.run(60000, (2000, plug(p, "accessory")), (59000, lambda: seen.append((p.role, p.boost(), "DETACH" in p.names_of()))))
    assert seen == [(1, 1, False)] and "PROBE" not in p.names_of(), seen
    p.end()


@test
def system_goes_down_during_role_change(b):
    for when in range(2300, 4400, 90):
        p = ph(base=b)
        p.run(9000, (2000, plug(p, "accessory")), (when, p.power_down))
        assert not p.boost() and p.frozen is None, when


def one(job):
    f, b = TESTS[job[0]], job[1]
    try:
        f(b)
    except Exception as e:
        return f"FAIL {f.__name__} at {b:#x}: {type(e).__name__} {e}"
    return None


if __name__ == "__main__":
    from multiprocessing import Pool
    jobs = [(i, b) for i in range(len(TESTS)) for b in (0x10000, 0x8A430000)]
    with Pool(6) as pool:
        failed = [x for x in pool.imap(one, jobs) if x]
    print("\n".join(failed + [f"{len(jobs) - len(failed)} of {len(jobs)} passed"]))
    sys.exit(bool(failed))

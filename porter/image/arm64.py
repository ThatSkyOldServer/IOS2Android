"""Bounded ARM64 stub construction for explicit binary patch recipes."""
import struct

from .macho import encode_arm64_branch


class Arm64Code:
    def __init__(self, address):
        if type(address) is not int or address < 0 or address % 4:
            raise ValueError("ARM64 code address must be aligned")
        self.address = address
        self.words = []
        self.labels = {}
        self.branches = []

    @property
    def pc(self):
        return self.address + 4 * len(self.words)

    def emit(self, *words):
        if any(type(word) is not int or not 0 <= word <= 0xffffffff for word in words):
            raise ValueError("ARM64 instructions must be uint32 words")
        self.words.extend(words)

    def label(self, name):
        if name in self.labels:
            raise ValueError("Duplicate ARM64 stub label: " + name)
        self.labels[name] = self.pc

    def branch(self, target, condition=None):
        if isinstance(target, str):
            self.branches.append((len(self.words), target, condition))
            self.emit(0)
        else:
            self.emit(encode_arm64_branch(self.pc, target, condition))

    def call_helper(self, table, index, arguments, output=None, output_bits=64):
        # AAPCS64 helper call: preserve X0-X17, LR, all Q registers and NZCV.
        # X16 holds saved NZCV before argument moves; X18 is platform-reserved.
        # The helper preserves X19-X29. Argument moves must not form a cycle.
        if type(table) is not int or table < 0 or table % 8 or type(index) is not int or not 0 <= index <= 4095:
            raise ValueError("Invalid aligned ARM64 helper table or index")
        if len(arguments) > 8:
            raise ValueError("ARM64 helper supports at most eight integer arguments")
        if output is not None and (type(output) is not int or not 0 <= output < 18 or output_bits not in (32, 64)):
            raise ValueError("ARM64 helper output is not a saved register")
        overwritten = set()
        for target, (source, displacement) in enumerate(arguments):
            if type(source) is not int or not 0 <= source <= 30 or type(displacement) is not int or not -4095 <= displacement <= 4095:
                raise ValueError("Invalid ARM64 helper argument")
            if source == 16:
                raise ValueError("X16 is reserved for the helper call's saved flags")
            if source in overwritten:
                raise ValueError("ARM64 helper arguments would overwrite a later source register")
            if source != target or displacement:
                overwritten.add(target)
        self.emit(0xD10003FF | (672 << 10))
        for register in range(0, 18, 2):
            self.emit(0xA9000000 | (register << 15) | ((register + 1) << 10) | (31 << 5) | register)
        self.emit(0xF9000000 | (18 << 10) | (31 << 5) | 30,
                  0xD53B4210, 0xF9000000 | (19 << 10) | (31 << 5) | 16)
        for register in range(0, 32, 2):
            self.emit(0xAD000000 | ((10 + register) << 15) | ((register + 1) << 10) | (31 << 5) | register)
        for target, (source, displacement) in enumerate(arguments):
            if displacement:
                opcode = 0xD1000000 if displacement < 0 else 0x91000000
                self.emit(opcode | (abs(displacement) << 10) | (source << 5) | target)
            else:
                self.emit(0xAA0003E0 | (source << 16) | target)
        delta = ((table & ~4095) - (self.pc & ~4095)) >> 12
        if not -(1 << 20) <= delta < (1 << 20):
            raise ValueError("Native helper table is out of ADRP range")
        immediate = delta & ((1 << 21) - 1)
        self.emit(0x90000010 | ((immediate & 3) << 29) | ((immediate >> 2) << 5),
                  0xF9400210 | (((table & 4095) // 8) << 10),
                  0xF9400210 | (index << 10), 0xD63F0200)
        if output is not None:
            if output_bits == 32:
                self.emit(0x2A0003E0)  # mov w0,w0: match the replaced LDR Wn zero extension.
            self.emit(0xF9000000 | (output << 10) | (31 << 5))
        for register in range(0, 32, 2):
            self.emit(0xAD400000 | ((10 + register) << 15) | ((register + 1) << 10) | (31 << 5) | register)
        self.emit(0xF9400000 | (19 << 10) | (31 << 5) | 16, 0xD51B4210,
                  0xF9400000 | (18 << 10) | (31 << 5) | 30)
        for register in range(0, 18, 2):
            self.emit(0xA9400000 | (register << 15) | ((register + 1) << 10) | (31 << 5) | register)
        self.emit(0x910003FF | (672 << 10))

    def finish(self):
        for index, name, condition in self.branches:
            self.words[index] = encode_arm64_branch(self.address + 4 * index, self.labels[name], condition)
        return struct.pack("<" + "I" * len(self.words), *self.words)

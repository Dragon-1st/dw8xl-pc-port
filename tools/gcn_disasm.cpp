// SPDX-License-Identifier: GPL-2.0-or-later
// Lists a raw GCN shader binary (as written by SANCTUARY_DIAG_DIR / SANCTUARY_DUMP_SHADERS) with the
// runtime's own decoder: one instruction per line, dword offset, opcode, operands (field:code) and the
// raw control bits. A reading aid for shaders the runtime cannot compile yet (llvm-mc no longer
// disassembles GFX7). Build: ninja -C out/gpu gcn-disasm; run: gcn-disasm <file.bin>.
#include <cstdio>
#include <cstring>
#include <vector>
#include <magic_enum/magic_enum.hpp>
#include "shader_recompiler/frontend/decode.h"

using namespace Shader::Gcn;

static void PrintOperand(const InstOperand& op) {
    const auto name = magic_enum::enum_name(op.field);
    std::printf(" %.*s", int(name.size()), name.data());
    if (op.code != 0xFFFFFFFF) {
        std::printf(":%u", op.code);
    }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: gcn-disasm <shader.bin>\n");
        return 2;
    }
    FILE* file = std::fopen(argv[1], "rb");
    if (!file) {
        std::perror(argv[1]);
        return 1;
    }
    std::vector<u32> code;
    u32 word;
    while (std::fread(&word, sizeof(word), 1, file) == 1) {
        code.push_back(word);
    }
    std::fclose(file);

    GcnCodeSlice slice(code.data(), code.data() + code.size());
    GcnDecodeContext decoder;
    while (!slice.atEnd()) {
        const u32 pc = u32(slice.position() - code.data());
        const GcnInst inst = decoder.decodeInstruction(slice);
        const auto name = magic_enum::enum_name(inst.opcode);
        std::printf("%04x  %-24.*s", pc, int(name.size()), name.data());
        for (u32 i = 0; i < inst.dst_count; ++i) {
            PrintOperand(inst.dst[i]);
        }
        std::printf(" <-");
        for (u32 i = 0; i < inst.src_count; ++i) {
            PrintOperand(inst.src[i]);
        }
        u64 control = 0;
        std::memcpy(&control, &inst.control, std::min(sizeof(control), sizeof(inst.control)));
        if (control) {
            std::printf("  ctl %016llx", static_cast<unsigned long long>(control));
        }
        std::printf("\n");
        if (inst.opcode == Opcode::S_ENDPGM) {
            break;
        }
    }
    return 0;
}

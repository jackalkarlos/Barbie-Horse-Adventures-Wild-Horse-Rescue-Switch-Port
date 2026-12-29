// Shared by desktop live builds and the offline ioprecomp --blocks target.
inline std::int32_t simm(std::uint32_t w) { return static_cast<std::int16_t>(w & 0xFFFFu); }

void emit_u32(std::string &out, std::uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%Xu", v);
    out += buf;
}

void emit_bail(std::string &out, std::uint32_t idx, std::uint32_t n) {
    char buf[192];
    if (idx + 1u == n) {
        std::snprintf(buf, sizeof buf,
                      "{ ctx->budget = budget + %uu; ctx->next = base + %uu; ctx->after = bnext; return 1; }",
                      n - idx, idx * 4u);
    } else {
        std::snprintf(buf, sizeof buf,
                      "{ ctx->budget = budget + %uu; ctx->next = base + %uu; ctx->after = base + %uu; return 1; }",
                      n - idx, idx * 4u, (idx + 1u) * 4u);
    }
    out += buf;
}

// Emit C++ for one R3000 instruction inside a block. Matches runtime/src/iop/cpu.cpp block semantics exactly.
void emit_insn(std::string &out, std::uint32_t w, std::uint32_t idx, std::uint32_t n, std::uint32_t bp) {
    const std::uint32_t op = w >> 26;
    const std::uint32_t rs = (w >> 21) & 31u;
    const std::uint32_t rt = (w >> 16) & 31u;
    const std::uint32_t rd = (w >> 11) & 31u;
    const std::uint32_t sa = (w >> 6) & 31u;
    const std::uint32_t imm = w & 0xFFFFu;
    const std::uint32_t simm_u = static_cast<std::uint32_t>(simm(w));
    const std::uint32_t bbytes = n * 4u;
    char buf[384];

    if (op == 0x00) {
        const std::uint32_t fn = w & 63u;
        switch (fn) {
        case 0x00:  // sll
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] << %uu;\n", rd, rt, sa); out += buf; }
            return;
        case 0x02:  // srl
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] >> %uu;\n", rd, rt, sa); out += buf; }
            return;
        case 0x03:  // sra
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = static_cast<std::uint32_t>(static_cast<std::int32_t>(r[%u]) >> %uu);\n", rd, rt, sa); out += buf; }
            return;
        case 0x04:  // sllv
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] << (r[%u] & 31u);\n", rd, rt, rs); out += buf; }
            return;
        case 0x06:  // srlv
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] >> (r[%u] & 31u);\n", rd, rt, rs); out += buf; }
            return;
        case 0x07:  // srav
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = static_cast<std::uint32_t>(static_cast<std::int32_t>(r[%u]) >> (r[%u] & 31u));\n", rd, rt, rs); out += buf; }
            return;
        case 0x08:  // jr
            std::snprintf(buf, sizeof buf, "  bnext = r[%u];\n", rs);
            out += buf;
            return;
        case 0x09:  // jalr
            if (rd) {
                std::snprintf(buf, sizeof buf, "  { const std::uint32_t t_ = r[%u]; r[%u] = base + %uu; bnext = t_; }\n", rs, rd, idx * 4u + 8u);
            } else {
                std::snprintf(buf, sizeof buf, "  bnext = r[%u];\n", rs);
            }
            out += buf;
            return;
        case 0x0F:  // sync -> nop
            return;
        case 0x10:  // mfhi
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = *hi;\n", rd); out += buf; }
            return;
        case 0x11:  // mthi
            std::snprintf(buf, sizeof buf, "  *hi = r[%u];\n", rs);
            out += buf;
            return;
        case 0x12:  // mflo
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = *lo;\n", rd); out += buf; }
            return;
        case 0x13:  // mtlo
            std::snprintf(buf, sizeof buf, "  *lo = r[%u];\n", rs);
            out += buf;
            return;
        case 0x18:  // mult
            std::snprintf(buf, sizeof buf,
                          "  { const std::int64_t m_ = static_cast<std::int64_t>(static_cast<std::int32_t>(r[%u])) * static_cast<std::int32_t>(r[%u]);"
                          " *lo = static_cast<std::uint32_t>(m_); *hi = static_cast<std::uint32_t>(static_cast<std::uint64_t>(m_) >> 32); }\n",
                          rs, rt);
            out += buf;
            return;
        case 0x19:  // multu
            std::snprintf(buf, sizeof buf,
                          "  { const std::uint64_t m_ = static_cast<std::uint64_t>(r[%u]) * r[%u];"
                          " *lo = static_cast<std::uint32_t>(m_); *hi = static_cast<std::uint32_t>(m_ >> 32); }\n",
                          rs, rt);
            out += buf;
            return;
        case 0x1A:  // div
            std::snprintf(buf, sizeof buf,
                          "  { const auto n_ = static_cast<std::int32_t>(r[%u]), q_ = static_cast<std::int32_t>(r[%u]);"
                          " if (q_ == 0) { *lo = n_ < 0 ? 1u : 0xFFFFFFFFu; *hi = static_cast<std::uint32_t>(n_); }"
                          " else if (n_ == INT32_MIN && q_ == -1) { *lo = static_cast<std::uint32_t>(INT32_MIN); *hi = 0; }"
                          " else { *lo = static_cast<std::uint32_t>(n_ / q_); *hi = static_cast<std::uint32_t>(n_ %% q_); } }\n",
                          rs, rt);
            out += buf;
            return;
        case 0x1B:  // divu
            std::snprintf(buf, sizeof buf,
                          "  { const std::uint32_t n_ = r[%u], q_ = r[%u];"
                          " if (q_ == 0) { *lo = 0xFFFFFFFFu; *hi = n_; }"
                          " else { *lo = n_ / q_; *hi = n_ %% q_; } }\n",
                          rs, rt);
            out += buf;
            return;
        case 0x20: case 0x21:  // add / addu
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] + r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x22: case 0x23:  // sub / subu
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] - r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x24:  // and
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] & r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x25:  // or
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] | r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x26:  // xor
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] ^ r[%u];\n", rd, rs, rt); out += buf; }
            return;
        case 0x27:  // nor
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = ~(r[%u] | r[%u]);\n", rd, rs, rt); out += buf; }
            return;
        case 0x2A:  // slt
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = static_cast<std::int32_t>(r[%u]) < static_cast<std::int32_t>(r[%u]);\n", rd, rs, rt); out += buf; }
            return;
        case 0x2B:  // sltu
            if (rd) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] < r[%u];\n", rd, rs, rt); out += buf; }
            return;
        default:
            return;
        }
    }

    switch (op) {
    case 0x01: {  // regimm (bltz/bgez/bltzal/bgezal)
        const std::uint32_t off = idx * 4u + 4u + (simm_u << 2);
        std::snprintf(buf, sizeof buf, "  { const bool t_ = static_cast<std::int32_t>(r[%u]) %s 0;", rs, (rt & 1u) ? ">=" : "<");
        out += buf;
        if ((rt & 0x1Eu) == 0x10u) {
            std::snprintf(buf, sizeof buf, " r[31] = base + %uu;", idx * 4u + 8u);
            out += buf;
        }
        std::snprintf(buf, sizeof buf, " if (t_) bnext = base + 0x%Xu; }\n", off);
        out += buf;
        return;
    }
    case 0x02:  // j
        std::snprintf(buf, sizeof buf, "  bnext = (base & 0xF0000000u) | 0x%Xu;\n", (w & 0x03FFFFFFu) << 2);
        out += buf;
        return;
    case 0x03:  // jal
        std::snprintf(buf, sizeof buf, "  r[31] = base + %uu; bnext = (base & 0xF0000000u) | 0x%Xu;\n", idx * 4u + 8u, (w & 0x03FFFFFFu) << 2);
        out += buf;
        return;
    case 0x04:  // beq
        std::snprintf(buf, sizeof buf, "  if (r[%u] == r[%u]) bnext = base + 0x%Xu;\n", rs, rt, idx * 4u + 4u + (simm_u << 2));
        out += buf;
        return;
    case 0x05:  // bne
        std::snprintf(buf, sizeof buf, "  if (r[%u] != r[%u]) bnext = base + 0x%Xu;\n", rs, rt, idx * 4u + 4u + (simm_u << 2));
        out += buf;
        return;
    case 0x06:  // blez
        std::snprintf(buf, sizeof buf, "  if (static_cast<std::int32_t>(r[%u]) <= 0) bnext = base + 0x%Xu;\n", rs, idx * 4u + 4u + (simm_u << 2));
        out += buf;
        return;
    case 0x07:  // bgtz
        std::snprintf(buf, sizeof buf, "  if (static_cast<std::int32_t>(r[%u]) > 0) bnext = base + 0x%Xu;\n", rs, idx * 4u + 4u + (simm_u << 2));
        out += buf;
        return;
    case 0x08: case 0x09:  // addi / addiu
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] + 0x%Xu;\n", rt, rs, simm_u); out += buf; }
        return;
    case 0x0A:  // slti
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = static_cast<std::int32_t>(r[%u]) < static_cast<std::int32_t>(0x%Xu);\n", rt, rs, simm_u); out += buf; }
        return;
    case 0x0B:  // sltiu
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] < 0x%Xu;\n", rt, rs, simm_u); out += buf; }
        return;
    case 0x0C:  // andi
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] & 0x%Xu;\n", rt, rs, imm); out += buf; }
        return;
    case 0x0D:  // ori
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] | 0x%Xu;\n", rt, rs, imm); out += buf; }
        return;
    case 0x0E:  // xori
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = r[%u] ^ 0x%Xu;\n", rt, rs, imm); out += buf; }
        return;
    case 0x0F:  // lui
        if (rt) { std::snprintf(buf, sizeof buf, "  r[%u] = 0x%Xu;\n", rt, w << 16); out += buf; }
        return;
    case 0x20:  // lb
    case 0x21:  // lh
    case 0x23:  // lw
    case 0x24:  // lbu
    case 0x25:  // lhu
    {
        const char *ty = (op == 0x20 || op == 0x24) ? "std::uint8_t" : (op == 0x21 || op == 0x25) ? "std::uint16_t" : "std::uint32_t";
        std::snprintf(buf, sizeof buf, "  { const std::uint32_t p_ = (r[%u] + 0x%Xu) & 0x1FFFFFFFu; if (p_ >= 0x00800000u) [[unlikely]] ", rs, simm_u);
        out += buf;
        emit_bail(out, idx, n);
        if (rt) {
            std::snprintf(buf, sizeof buf, " %s v_; std::memcpy(&v_, ram + (p_ & 0x1FFFFFu), sizeof(%s)); ", ty, ty);
            out += buf;
            if (op == 0x20) std::snprintf(buf, sizeof buf, "r[%u] = static_cast<std::uint32_t>(static_cast<std::int8_t>(v_)); }\n", rt);
            else if (op == 0x21) std::snprintf(buf, sizeof buf, "r[%u] = static_cast<std::uint32_t>(static_cast<std::int16_t>(v_)); }\n", rt);
            else std::snprintf(buf, sizeof buf, "r[%u] = v_; }\n", rt);
            out += buf;
        } else {
            out += " }\n";
        }
        return;
    }
    case 0x22:  // lwl
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t a_ = r[%u] + 0x%Xu, sh_ = (3u - (a_ & 3u)) * 8u, p_ = (a_ & ~3u) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u) [[unlikely]] ",
                      rs, simm_u);
        out += buf;
        emit_bail(out, idx, n);
        if (rt) {
            std::snprintf(buf, sizeof buf,
                          " std::uint32_t m_; std::memcpy(&m_, ram + (p_ & 0x1FFFFFu), 4);"
                          " r[%u] = (m_ << sh_) | (sh_ ? (r[%u] & ((1u << sh_) - 1u)) : 0u); }\n",
                          rt, rt);
            out += buf;
        } else {
            out += " }\n";
        }
        return;
    case 0x26:  // lwr
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t a_ = r[%u] + 0x%Xu, sh_ = (a_ & 3u) * 8u, p_ = (a_ & ~3u) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u) [[unlikely]] ",
                      rs, simm_u);
        out += buf;
        emit_bail(out, idx, n);
        if (rt) {
            std::snprintf(buf, sizeof buf,
                          " std::uint32_t m_; std::memcpy(&m_, ram + (p_ & 0x1FFFFFu), 4);"
                          " r[%u] = (m_ >> sh_) | (sh_ ? (r[%u] & ~(0xFFFFFFFFu >> sh_)) : 0u); }\n",
                          rt, rt);
            out += buf;
        } else {
            out += " }\n";
        }
        return;
    case 0x28:  // sb
    case 0x29:  // sh
    case 0x2B:  // sw
    {
        const unsigned sz = op == 0x28 ? 1u : op == 0x29 ? 2u : 4u;
        const char *ty = op == 0x28 ? "std::uint8_t" : op == 0x29 ? "std::uint16_t" : "std::uint32_t";
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t p_ = (r[%u] + 0x%Xu) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u || watching || ((p_ & 0x1FFFFFu) - 0x%Xu + %uu) < %uu) [[unlikely]] ",
                      rs, simm_u, bp, sz - 1u, bbytes + sz - 1u);
        out += buf;
        emit_bail(out, idx, n);
        std::snprintf(buf, sizeof buf,
                      " const %s v_ = static_cast<%s>(r[%u]); std::memcpy(ram + (p_ & 0x1FFFFFu), &v_, %uu);"
                      " if (code_line_hit(code_lines, p_ & 0x1FFFFFu)%s) [[unlikely]] cur_epoch = ++(*epoch); }\n",
                      ty, ty, rt, sz,
                      sz > 1 ? (sz == 2 ? " || code_line_hit(code_lines, (p_ + 1u) & 0x1FFFFFu)" : " || code_line_hit(code_lines, (p_ + 3u) & 0x1FFFFFu)") : "");
        out += buf;
        return;
    }
    case 0x2A:  // swl
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t a_ = r[%u] + 0x%Xu, sh_ = (3u - (a_ & 3u)) * 8u, p_ = (a_ & ~3u) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u || watching || ((p_ & 0x1FFFFFu) - 0x%Xu + 3u) < %uu) [[unlikely]] ",
                      rs, simm_u, bp, bbytes + 3u);
        out += buf;
        emit_bail(out, idx, n);
        std::snprintf(buf, sizeof buf,
                      " std::uint32_t m_; std::memcpy(&m_, ram + (p_ & 0x1FFFFFu), 4);"
                      " m_ = (r[%u] >> sh_) | (sh_ ? (m_ & ~(0xFFFFFFFFu >> sh_)) : 0u);"
                      " std::memcpy(ram + (p_ & 0x1FFFFFu), &m_, 4);"
                      " if (code_line_hit(code_lines, p_ & 0x1FFFFFu)) [[unlikely]] cur_epoch = ++(*epoch); }\n",
                      rt);
        out += buf;
        return;
    case 0x2E:  // swr
        std::snprintf(buf, sizeof buf,
                      "  { const std::uint32_t a_ = r[%u] + 0x%Xu, sh_ = (a_ & 3u) * 8u, p_ = (a_ & ~3u) & 0x1FFFFFFFu;"
                      " if (p_ >= 0x00800000u || watching || ((p_ & 0x1FFFFFu) - 0x%Xu + 3u) < %uu) [[unlikely]] ",
                      rs, simm_u, bp, bbytes + 3u);
        out += buf;
        emit_bail(out, idx, n);
        std::snprintf(buf, sizeof buf,
                      " std::uint32_t m_; std::memcpy(&m_, ram + (p_ & 0x1FFFFFu), 4);"
                      " m_ = (r[%u] << sh_) | (sh_ ? (m_ & ((1u << sh_) - 1u)) : 0u);"
                      " std::memcpy(ram + (p_ & 0x1FFFFFu), &m_, 4);"
                      " if (code_line_hit(code_lines, p_ & 0x1FFFFFu)) [[unlikely]] cur_epoch = ++(*epoch); }\n",
                      rt);
        out += buf;
        return;
    case 0x2F:  // cache -> nop
        return;
    default:
        return;
    }
}

bool is_branch_or_jump(std::uint32_t w) {
    const std::uint32_t op = w >> 26;
    if (op == 0x00) {
        const std::uint32_t fn = w & 63u;
        return fn == 0x08 || fn == 0x09;  // jr, jalr
    }
    return op >= 0x01 && op <= 0x07;  // regimm, j, jal, beq, bne, blez, bgtz
}

std::string generate_cluster_cpp(const std::vector<BlockInput> &batch, std::uint64_t stamp, const std::string &aot_name = {}) {
    // Map physical offset -> block index for direct internal chaining within this cluster.
    // If two blocks share the same p (e.g., code modified between submissions), skip chaining to that p.
    std::unordered_map<std::uint32_t, int> p_to_idx;
    p_to_idx.reserve(batch.size() * 2);
    for (std::size_t i = 0; i < batch.size(); ++i) {
        auto [it, inserted] = p_to_idx.emplace(batch[i].p, static_cast<int>(i));
        if (!inserted) it->second = -1;
    }

    std::string out;
    out.reserve(batch.size() * 1024 + 4096);
    out += "#include <climits>\n#include <cstdint>\n#include <cstring>\n\n";
    if (!aot_name.empty()) {
        out += "#include \"iop/aot.hpp\"\nnamespace {\nusing ps2::iop::live::NativeCtx;\n";
    } else out += "struct NativeCtx {\n"
           "    std::uint32_t *r;\n"
           "    std::uint32_t *hi;\n"
           "    std::uint32_t *lo;\n"
           "    std::uint8_t *ram;\n"
           "    std::uint64_t *code_lines;\n"
           "    std::uint64_t *epoch;\n"
           "    const std::uint32_t *watch_hi;\n"
           "    std::int64_t budget;\n"
           "    std::uint32_t next;\n"
           "    std::uint32_t after;\n"
           "};\n"
           "using NativeFn = int (*)(NativeCtx *);\n"
           "struct ExportEntry {\n"
           "    std::uint32_t p;\n"
           "    std::uint64_t hash;\n"
           "    NativeFn fn;\n"
           "};\n\n";
    out += "static inline bool code_line_hit(const std::uint64_t *lines, std::uint32_t q) {\n"
           "    return ((lines[q >> 12] >> ((q >> 6) & 63u)) & 1u) != 0;\n"
           "}\n"
           "static inline void mark_code_lines(std::uint64_t *lines, std::uint32_t bp, std::uint32_t n) {\n"
           "    const std::uint32_t end = bp + n * 4u;\n"
           "    for (std::uint32_t q = bp; q < end; q += 4u)\n"
           "        lines[q >> 12] |= std::uint64_t{1} << ((q >> 6) & 63u);\n"
           "}\n"
           "static inline bool check_words(const std::uint8_t *have, const std::uint32_t *want, std::uint32_t n) {\n"
           "    std::uint32_t diff = 0;\n"
           "    for (std::uint32_t i = 0; i < n; ++i) {\n"
           "        std::uint32_t x;\n"
           "        std::memcpy(&x, have + i * 4u, 4);\n"
           "        diff |= x ^ want[i];\n"
           "    }\n"
           "    return diff == 0;\n"
           "}\n\n";

    char buf[1024];
    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::snprintf(buf, sizeof buf, "static const std::uint32_t kWords_%zu[%zu] = {", i, batch[i].words.size());
        out += buf;
        for (std::size_t j = 0; j < batch[i].words.size(); ++j) {
            if (j) out += ',';
            emit_u32(out, batch[i].words[j]);
        }
        out += "};\n";
    }
    std::snprintf(buf, sizeof buf, "static std::uint64_t g_valid_epoch[%zu] = {};\n\n", batch.size());
    out += buf;

    out += "static int run_cluster(NativeCtx *__restrict ctx, std::uint32_t start_id) {\n"
           "    std::uint32_t *__restrict r = ctx->r;\n"
           "    std::uint32_t *__restrict hi = ctx->hi;\n"
           "    std::uint32_t *__restrict lo = ctx->lo;\n"
           "    std::uint8_t *__restrict ram = ctx->ram;\n"
           "    std::uint64_t *__restrict code_lines = ctx->code_lines;\n"
           "    std::uint64_t *__restrict epoch = ctx->epoch;\n"
           "    const bool watching = (*ctx->watch_hi != 0);\n"
           "    std::int64_t budget = ctx->budget;\n"
           "    std::uint32_t base = ctx->next;\n"
           "    std::uint64_t cur_epoch = *epoch;\n"
           "    std::uint32_t bnext = 0;\n"
           "    switch (start_id) {\n";
    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::snprintf(buf, sizeof buf, "    case %zuu: goto E_%zu;\n", i, i);
        out += buf;
    }
    out += "    default: return 0;\n    }\n";

    for (std::size_t i = 0; i < batch.size(); ++i) {
        const auto &b = batch[i];
        const auto n = static_cast<std::uint32_t>(b.words.size());
        // V_i: internal transition target — validates budget and RAM words if epoch moved.
        std::snprintf(buf, sizeof buf,
                      "V_%zu:\n"
                      "  if (budget < %u) { ctx->budget = budget; ctx->next = base; ctx->after = base + 4u; return 0; }\n"
                      "  if (g_valid_epoch[%zu] != cur_epoch) [[unlikely]] {\n"
                      "    if (!check_words(ram + 0x%Xu, kWords_%zu, %uu)) { ctx->budget = budget; ctx->next = base; ctx->after = base + 4u; return 0; }\n"
                      "    mark_code_lines(code_lines, 0x%Xu, %uu);\n"
                      "    g_valid_epoch[%zu] = cur_epoch;\n"
                      "  }\n"
                      "  goto L_%zu;\n"
                      "E_%zu:\n"
                      "  g_valid_epoch[%zu] = cur_epoch;\n"
                      "L_%zu:\n"
                      "  budget -= %u;\n"
                      "  bnext = base + %uu;\n",
                      i, n, i, b.p, i, n, b.p, n, i, i, i, i, i, n, n * 4u);
        out += buf;

        for (std::uint32_t idx = 0; idx < n; ++idx) emit_insn(out, b.words[idx], idx, n, b.p);

        // Chain directly to successor blocks inside the same cluster when statically known.
        const auto lookup_target = [&](std::uint32_t tp) -> int {
            const auto it = p_to_idx.find(tp);
            return it == p_to_idx.end() ? -1 : it->second;
        };

        if (n >= 2 && is_branch_or_jump(b.words[n - 2])) {
            const std::uint32_t bw = b.words[n - 2];
            const std::uint32_t bop = bw >> 26;
            if (bop == 0x02 || bop == 0x03) {  // j, jal
                const std::uint32_t tp = ((bw & 0x03FFFFFFu) << 2) & (kRamSize - 1u);
                const int jt = lookup_target(tp);
                if (jt >= 0) {
                    std::snprintf(buf, sizeof buf, "  if ((bnext & 0x1FFFFFFFu) < 0x00800000u) [[likely]] { base = bnext; goto V_%d; }\n", jt);
                    out += buf;
                }
            } else if (bop == 0x01 || (bop >= 0x04 && bop <= 0x07)) {  // conditional branch
                const std::uint32_t taken_off = (n - 2u) * 4u + 4u + (static_cast<std::uint32_t>(simm(bw)) << 2);
                const std::uint32_t tp = (b.p + taken_off) & (kRamSize - 1u);
                const std::uint32_t fp = (b.p + n * 4u) & (kRamSize - 1u);
                const int jt = lookup_target(tp);
                const int jf = lookup_target(fp);
                if (jt >= 0) {
                    std::snprintf(buf, sizeof buf,
                                  "  if (bnext == base + 0x%Xu && (bnext & 0x1FFFFFFFu) < 0x00800000u) { base = bnext; goto V_%d; }\n",
                                  taken_off, jt);
                    out += buf;
                }
                if (jf >= 0 && (jt < 0 || fp != tp)) {
                    std::snprintf(buf, sizeof buf,
                                  "  if (bnext == base + %uu && (bnext & 0x1FFFFFFFu) < 0x00800000u) { base = bnext; goto V_%d; }\n",
                                  n * 4u, jf);
                    out += buf;
                }
            }
        } else {
            // Straight-line block: falls through to base + n * 4
            const std::uint32_t fp = (b.p + n * 4u) & (kRamSize - 1u);
            const int jf = lookup_target(fp);
            if (jf >= 0) {
                std::snprintf(buf, sizeof buf, "  if ((bnext & 0x1FFFFFFFu) < 0x00800000u) [[likely]] { base = bnext; goto V_%d; }\n", jf);
                out += buf;
            }
        }
        out += "  ctx->budget = budget; ctx->next = bnext; ctx->after = bnext + 4u; return 0;\n";
    }
    out += "}\n\n";

    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::snprintf(buf, sizeof buf, "static int fn_%zu(NativeCtx *ctx) { return run_cluster(ctx, %zuu); }\n", i, i);
        out += buf;
    }
    if (!aot_name.empty()) {
        out += "static const ps2::iop::aot::Entry entries[] = {\n";
        for (std::size_t i = 0; i < batch.size(); ++i) {
            std::snprintf(buf, sizeof buf, "    {0x%Xu, %zuu, kWords_%zu, fn_%zu},\n", batch[i].p, batch[i].words.size(), i, i);
            out += buf;
        }
        return out + "};\n}\nvoid " + aot_name + "() { ps2::iop::aot::add(entries, sizeof entries / sizeof *entries); }\n";
    }
    out += "\nstatic const ExportEntry kTable[] = {\n";
    for (std::size_t i = 0; i < batch.size(); ++i) {
        std::snprintf(buf, sizeof buf, "    {0x%Xu, 0x%llXull, &fn_%zu},\n",
                      batch[i].p, static_cast<unsigned long long>(batch[i].hash), i);
        out += buf;
    }
    out += "};\n\n";

#ifdef _WIN32
    const char *exp = "extern \"C\" __declspec(dllexport)";
#else
    const char *exp = "extern \"C\" __attribute__((visibility(\"default\")))";
#endif
    std::snprintf(buf, sizeof buf,
                  "%s std::uint64_t ps2_iop_live_stamp() { return 0x%llXull; }\n"
                  "%s const ExportEntry *ps2_iop_live_init(std::uint32_t *count) { *count = %zuu; return kTable; }\n",
                  exp, static_cast<unsigned long long>(stamp), exp, batch.size());
    out += buf;
    return out;
}


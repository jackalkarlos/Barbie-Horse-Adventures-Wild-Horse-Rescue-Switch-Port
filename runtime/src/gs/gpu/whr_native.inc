// WHR's indirect textures arrive as linear CT32/CT16 rectangles. Remember
// ownership of each 256-byte cell, not another image of GS RAM. The first
// sample gathers directly from the original rows into the GPU's RGBA view.
// Included in gpu.cpp so all records share the renderer's submission order.
namespace whrsurf { extern bool active; }
namespace whrtex {
using U = std::uint32_t;
using Byte = std::uint8_t;
using Id = std::uint64_t;
using Blob = std::shared_ptr<const WhrBlob>;
struct Cell {
    Blob source;
    U base, stride, psm;
    bool pending;
};
struct XY { Byte x, y; };
struct Palette {
    std::array<U, kClutEntries> entries = {};
    U known = 0;
    bool pending = false;
};
struct Stats {
    unsigned long long assets, reused, transfer, other, loads, clut_gpu, incomplete, missing, hit, made, bytes, fallback, restored, reads;
} count{};
Cell cells[16384];
U occupied[512]; // which cells on each page have known original pixels
XY inverse[20][256];
U linear[20][256];
std::unordered_map<Id, Blob> sources;
std::vector<Palette> palettes;
std::size_t cached;
Id next;
bool enabled = false;

void reset(const std::vector<U> *clut = nullptr) {
    for (auto &c : cells) c = {};
    std::fill_n(occupied, 512, 0u);
    sources.clear();
    cached = 0;
    palettes.clear();
    if (!enabled) return;
    palettes.resize(g_clut_slot + 1);
    auto &p = palettes[g_clut_slot];
    if (clut && clut->size() >= kClutEntries)
        std::copy_n(clut->data(), kClutEntries, p.entries.data());
    p.known = ~0u;
    for (U psm : {0u, 2u, 10u, 19u}) {
        U f[5];
        fmt_words(psm, 0, 2, f);
        const U bytes = psm == 19 ? 1 : psm == 0 ? 4 : 2;
        const U width = psm == 0 ? 8 : 16;
        for (U i = 0; i < 256 / bytes; ++i) {
            const U x = i % width, y = i / width;
            U sh, mask;
            const U at = (loc_at_1x(f, x, y, sh, mask) & 63) * 4 + sh / 8;
            linear[psm][i] = at;
            for (U j = 0; j < bytes; ++j)
                inverse[psm][at+j] = {Byte(x*bytes+j), Byte(y)};
        }
    }
}

// A saved state may refer to textures uploaded long before its first frame.
// Import its cells as independent linear rows. Replacing a page releases it.
void import_state(const std::vector<U> &vram, U scale) {
    if (!enabled || !scale || vram.size() < (kMemorySize/4)*Id(scale)*scale) return;
    for (U page=0; page<512; ++page) {
        auto rows = std::make_shared<WhrBlob>();
        rows->uid = ++next;
        rows->data.resize(8192);
        for (U b=page*32; b<page*32+32; ++b) {
            const U base = (b&31)*256;
            for (U i=0; i<64; ++i) {
                const U v = vram[(b*64+linear[0][i]/4)*scale*scale];
                std::memcpy(rows->data.data()+base+i*4,&v,4);
            }
            cells[b] = {rows,base,32,0,false};
        }
        occupied[page] = ~0u;
    }
}

void init() {
    enabled = os::env_on("WHR_NATIVE_GS") && g_hw && g_hw_decode && g_scale == 1 &&
        g_hw_dec_base == kCachedWords && g_hw_dec_psms == ~0ull && track_ids() &&
        !g_live && !g_bench.configured && !g_profile_out && !g_cap2_on &&
        !g_tex_overrides_enabled && !g_tex_dump_enabled && g_tex_pack.empty() && !hwcache::g_on;
    count = {};
    reset();
    if (enabled) std::fprintf(stderr, "[whr-115] direct RGBA textures enabled\n");
}
void report() {
    if (!enabled) return;
    std::fprintf(stderr, "[whr-115] sources %llu reused %llu, transfers %llu legacy %llu, palettes %llu legacy %llu, RGBA hits %llu new %llu bytes %llu fallback %llu, materialized %llu blocks in %llu reads\n",
        count.assets, count.reused, count.transfer, count.other, count.loads, count.clut_gpu,
        count.hit, count.made, count.bytes, count.fallback, count.restored, count.reads);
    if (whrsurf::active)
        std::fprintf(stderr,"[whr-115] incomplete palette loads %llu, draws requiring unavailable bands %llu\n",
                     count.incomplete,count.missing);
}

Blob capture(const Image &im, U pixels, const Byte *bytes, std::size_t n, U lead) {
    const U p = im.dpsm, cw = p == 0 ? 8 : 16, ch = p == 19 ? 16 : 8;
    if (lead || (p != 0 && p != 2 && p != 10 && p != 19) ||
        im.dsax % cw || !im.rrw || im.rrw % cw || im.done % im.rrw ||
        (im.dsay + im.done / im.rrw) % ch || (pixels % (ch * im.rrw) && (p != 0 || pixels%im.rrw)) ||
        im.dsax + im.rrw > 2048 || im.dsay + (im.done + pixels) / im.rrw > 2048 ||
        n > kMemorySize || im.bpp != (p == 0 ? 32u : p == 19 ? 8u : 16u)) return {};
    const Id hash = content_key(bytes, n);
    const auto it = sources.find(hash);
    if (it != sources.end() && it->second->data.size() == n && !std::memcmp(bytes, it->second->data.data(), n)) {
        ++count.reused;
        return it->second;
    }
    if (cached + n > (16u << 20) || sources.size() >= 16384) {
        sources.clear();
        cached = 0;
    }
    auto b = std::make_shared<WhrBlob>();
    b->uid = ++next;
    b->data.assign(bytes, bytes+n);
    sources[hash] = b;
    ++count.assets;
    cached += n;
    return b;
}
inline U word(const Cell &c, U at);
bool install(const PreOp &op) {
    const auto *r = op.rec;
    const U bytes = r[10] / 8, stride = r[5] * bytes;
    U f[5];
    fmt_words(r[2], r[0], r[1], f);
    const U tail = (op.y1+1) & 7u;
    if (tail) {
        bool complete = true;
        for_cells(f,op.x0,op.y1,op.x1,op.y1,[&](U b,U,U,U,U) {
            if (!cells[b].source) complete = false;
        });
        if (!complete && !whrsurf::active) return false;
    }
    for_cells(f, op.x0, op.y0, op.x1, op.y1, [&](U b, U x, U y, U, U y1) {
        if (y1 > op.y1) {
            // CT32 images 12 or 22 rows tall keep the old rows of the final cell.
            auto rows = std::make_shared<WhrBlob>();
            rows->uid = ++next;
            rows->data.resize(256);
            for (U j=0; j<tail; ++j)
                std::memcpy(rows->data.data()+j*32,
                    op.blob->data.data()+(y+j-op.y0)*stride+(x-op.x0)*4,32);
            for (U i=tail*8; i<64; ++i) {
                U v = cells[b].source ? word(cells[b],linear[0][i]) : 0;
                std::memcpy(rows->data.data()+i*4,&v,4);
            }
            cells[b] = {rows,0,32,0,true};
        } else cells[b] = {op.blob, (y - op.y0)*stride + (x - op.x0)*bytes, stride, r[2], true};
        occupied[b>>5] |= 1u << (b & 31);
    });
    ++count.transfer;
    return true;
}

inline const Byte *address(const Cell &c, U at) {
    const auto a = inverse[c.psm][at];
    return c.source->data.data() + c.base + a.x + a.y*c.stride;
}
inline U word(const Cell &c, U at) {
    if (c.psm != 0)
        return U(*address(c,at)) | U(*address(c,at+1))<<8 |
               U(*address(c,at+2))<<16 | U(*address(c,at+3))<<24;
    U v;
    std::memcpy(&v, address(c, at), 4);
    return v;
}
inline U half(const Cell &c, U at) {
    if (c.psm == 19) return *address(c,at) | U(*address(c,at+1))<<8;
    std::uint16_t v;
    std::memcpy(&v, address(c, at), 2);
    return v;
}
// Small palette updates (including 16 CT16 pixels on Forest Trail) and
// partial DMA packets are copy-on-write edits of the affected source tiles.
// Never mutate the shared immutable upload or overwrite untouched entries.
struct TileEdit {
    U b = ~0u;
    std::shared_ptr<WhrBlob> rows;
    void put(U w, U sh, U mask, U value) {
        const U tile = w >> 6;
        if (tile != b) {
            b = tile;
            const auto &old = cells[b];
            rows = std::make_shared<WhrBlob>();
            rows->uid = ++next;
            rows->data.resize(256);
            if (old.source) {
                for (U i=0; i<64; ++i) {
                    const U v = word(old,linear[0][i]);
                    std::memcpy(rows->data.data()+4*i,&v,4);
                }
            }
            cells[b] = {rows,0,32,0,true};
            occupied[b>>5] |= 1u << (b&31);
        }
        const XY xy=inverse[0][(w&63)*4];
        Byte *at=rows->data.data()+xy.y*32+xy.x;
        U v;
        std::memcpy(&v,at,4);
        v=(v&~(mask<<sh))|((value&mask)<<sh);
        std::memcpy(at,&v,4);
    }
};
bool patch(const PreOp &op) {
    const auto *r=op.rec;
    const U bits=r[10];
    if (op.clut || op.blob || !r[5] || !bits || bits>32) return false;
    const Byte *data=reinterpret_cast<const Byte *>(g_arena.data()+r[8]);
    const Id end=Id(r[9])+Id(r[7])*bits;
    if (Id(r[8])*4+(end+7)/8 > Id(g_arena.size())*4) return false;
    U fmt[5];
    fmt_words(r[2],r[0],r[1],fmt);
    TileEdit edit;
    for (U k=0; k<r[7]; ++k) {
        const Id bit=Id(r[9])+Id(k)*bits;
        Id v=0;
        std::memcpy(&v,data+(bit>>3),((bit&7)+bits+7)/8);
        U sh,mask;
        const U i=r[6]+k;
        const U w=loc_at_1x(fmt,(r[3]+i%r[5])&2047,(r[4]+i/r[5])&2047,sh,mask);
        edit.put(w,sh,mask,U(v>>(bit&7)));
    }
    ++count.transfer;
    return true;
}
// A legacy read through a different format, a DMA or an explicit state save
// can require the original bytes. Emit only the requested pending cells.
// Records and pixels are referenced by offsets across arena reallocations.
void resolve(Range r, bool invalidate = false) {
    if (!enabled || r.lo >= r.hi || (whrsurf::active && !invalidate)) return;
    if (r.hi > kMemorySize) r = {0, kMemorySize};
    const U lo = U(r.lo >> 8), end = U((r.hi + 255) >> 8);
    static std::vector<std::array<U, 12>> records;
    records.clear();
    for (U page = lo >> 5; page <= (end-1) >> 5; ++page) {
        U bits = occupied[page];
        while (bits) {
            const U b = (page << 5) + __builtin_ctz(bits);
            bits &= bits-1;
            if (b < lo || b >= end) continue;
            auto &c = cells[b];
            if (c.pending && !whrsurf::active) {
                U block[64];
                for (U i=0; i<64; ++i) block[i] = word(c, linear[0][i]);
                const U src = arena_append(block, sizeof block);
                records.push_back({b,1,0,0,0,8,0,64,src,0,32,U(records.size())*64});
                c.pending = false;
            }
            if (invalidate) {
                c = {};
                occupied[page] &= ~(1u << (b & 31));
            }
        }
    }
    if (records.empty()) return;
    const U n = U(records.size()), at = arena_append(records.data(), n*48);
    dispatch_linear(kUpload, n*64, push_params({at, n, n*64}));
    count.restored += n;
    ++count.reads;
}

void push_palette(U slot) {
    if (slot >= palettes.size() || !palettes[slot].pending) return;
    auto &p = palettes[slot];
    post::drain();
    wt::write(g_queue, g_clut, Id(slot)*kClutEntries*4, p.entries.data(), kClutEntries*4);
    p.pending = false;
}
bool load_palette(const U *r) {
    if (r[1] >= palettes.size()) palettes.resize(r[1]+1);
    auto &dst = palettes[r[1]];
    dst.known = 0;
    dst.pending = false;
    if (r[0] >= palettes.size()) return false;
    U f[5];
    fmt_words(r[3] == PSMCT24 ? PSMCT32 : r[3], r[2], r[4] ? r[7] : 1u, f);
    const U start = r[10] & 511, n = r[10] >> 16;
    // If the GPU supplied an unknown band, the next full replacement
    // of that band restores CPU ownership. Preserve every untouched band.
    U bands = 0;
    for (U k=0; k<n; k+=16) bands |= 1u << (((start+k)&511)/16);
    dst.entries = palettes[r[0]].entries;
    dst.known = palettes[r[0]].known & ~bands;
    if (!whrsurf::active && (dst.known | bands) != ~0u) return false;
    // A transition may point a CLUT at the old framebuffer. Track exactly
    // which 16-colour groups can be sampled until the next replacement.
    U missing = 0;
    for (U k=0; k<n; ++k) {
        const U j = (k & ~24u) | ((k & 8u)<<1) | ((k & 16u)>>1);
        const U x = r[4] ? r[8]*16+k : r[6] ? j&15 : k&7;
        const U y = r[4] ? r[9] : r[6] ? j>>4 : k>>3;
        U shift, mask;
        const U w = loc_at_1x(f,x,y,shift,mask);
        const auto &c = cells[w>>6];
        if (!c.source) {
            if (!whrsurf::active) return false;
            missing |= 1u << (((start+k)&511)/16);
            continue;
        }
        dst.entries[(start+k)&511] = (word(c, (w&63)*4) >> shift) & mask;
    }
    dst.known |= bands & ~missing;
    if (missing) ++count.incomplete;
    dst.pending = !whrsurf::active;
    ++count.loads;
    return true;
}

bool texture(const U *w, U &offset) {
    const U p = w[14], tw = w[15]&255, th = w[15]>>8;
    if ((p != 0 && p != 2 && p != 10 && p != 19 && p != 20) || tw>10 || th>10) return false;
    const U width = 1u<<tw, height = 1u<<th, words = width*height;
    const auto inside = [](U mode, U region, U size) {
        return !(mode&2) || ((region&1023)<size && (region>>16)<size);
    };
    if (!inside(w[7]>>24,w[18],width) || !inside(w[7]>>26,w[19],height)) return false;
    if (whrsurf::active && (p == 19 || p == 20)) {
        const U slot = w[22] % kClutSlots;
        const U need = p == 19 ? 0xffffu : 1u << (w[17]&15);
        if (slot >= palettes.size() || (palettes[slot].known & need) != need) {
            ++count.missing;
            return false;
        }
    }
    Id ident;
    if (!texture_id(w, ident)) return false;
    const Id pal = palette_id(w);
    U key[8];
    key_of(w,key);
    if (whrsurf::active) key[0]=0; // keyed by source content across relocations
    const Id hash = kept_hash(key,pal,ident);
    auto [first,last] = g_kept_index.equal_range(hash);
    for (auto it=first; it!=last; ++it) {
        auto &e = g_kept[it->second];
        if (e.pal != pal || e.ident != ident || !std::equal(key,key+8,e.key)) continue;
        e.used = g_serial;
        e.batch = g_dec_batch;
        offset = e.offset;
        ++count.hit;
        return true;
    }
    U colors[256];
    if (p == 19 || p == 20) {
        const U slot = w[22] % kClutSlots;
        if (!whrsurf::active && (slot >= palettes.size() || palettes[slot].known != ~0u)) return false;
        const U base = p == 19 ? 0 : (w[17]&15)*16;
        for (U i=0; i<(p == 19 ? 256u : 16u); ++i) {
            const U c = palettes[slot].entries[base+i];
            colors[i] = w[16] <= 1 ? c : expand16_1x(c,w);
        }
    }
    static std::vector<U> rgba;
    rgba.resize(words);
    bool ok = true;
    for_cells(w+25,0,0,width-1,height-1,[&](U b,U x,U y,U x1,U y1) {
        const auto &c = cells[b];
        if (!c.source || !ok) { ok = false; return; }
        const U cw = x1+1-x, nx = std::min(cw,width-x), ny = std::min(y1+1-y,height-y);
        for (U j=0; j<ny; ++j) {
            U *dst = rgba.data()+(y+j)*width+x;
            const U *map = p == 20 ? nullptr : linear[p]+j*cw;
            if (p == c.psm && p == 0)
                std::memcpy(dst,c.source->data.data()+c.base+j*c.stride,nx*4);
            else if (p == 19) {
                for (U i=0; i<nx; ++i) dst[i] = colors[*address(c,map[i])];
            } else if (p == 20) {
                for (U i=0; i<nx; ++i) {
                    U sh, mask;
                    U at = loc_at_1x(w+25,x+i,y+j,sh,mask);
                    dst[i] = colors[(word(c,(at&63)*4)>>sh)&15];
                }
            } else if (p == 0) {
                for (U i=0; i<nx; ++i) dst[i] = word(c,map[i]);
            } else {
                for (U i=0; i<nx; ++i) dst[i] = expand16_1x(half(c,map[i]),w);
            }
        }
    });
    // Queue writes execute before this submission. Never recycle an offset
    // referenced by an earlier draw or decode in the same submission.
    const U order = std::max(6u,tw+th);
    if (!ok || !kept_room(order,offset)) return false;
    U at;
    if (g_kept_free.empty()) {
        at = U(g_kept.size());
        g_kept.emplace_back();
    } else {
        at = g_kept_free.back();
        g_kept_free.pop_back();
    }
    auto &e = g_kept[at];
    std::copy_n(key,8,e.key);
    e.pal = pal; e.ident = ident; e.used = g_serial; e.batch = g_dec_batch;
    e.offset = offset; e.order = order; e.live = true;
    g_kept_index.emplace(hash,at);
    post::drain();
    wt::write(g_queue,g_decoded,Id(offset)*4,rgba.data(),words*4);
    ++count.made;
    count.bytes += words*4;
    return true;
}

void legacy_texture(const U *w) {
    const U tw = w[15]&255, th = w[15]>>8;
    if (tw>10 || th>10 || (w[7]&0x0a000000u)) resolve({0,kMemorySize});
    else resolve(pages(w[12],w[13],w[14],0,0,(1<<tw)-1,(1<<th)-1));
    if (w[14] >= 19) push_palette(w[22]%kClutSlots);
    ++count.fallback;
}
} // namespace whrtex

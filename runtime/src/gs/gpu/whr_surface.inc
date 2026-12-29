// Native WHR render targets. The old renderer can still be selected at
// startup; this path never allocates or samples its GS memory buffer.
namespace whrsurf {
using U = std::uint32_t;
using Id = std::uint64_t;
bool active;
WGPUBuffer unused = nullptr; // bound to the unused storage slot of the shared vertex layout
WGPUBindGroupLayout layout = nullptr;
WGPUPipelineLayout pl = nullptr;
WGPUComputePipeline convert = nullptr;
WGPUBindGroupLayout movie_layout = nullptr;
WGPUPipelineLayout movie_pl = nullptr;
WGPUComputePipeline upload_movie = nullptr, upload_pss = nullptr;
unsigned long long pss_blocks, pss_batches, pss_full;
unsigned long long movies, shadows, frames, unsupported, saved, screen;
constexpr U kConvert = 7, kMovie = 8, kCopy = 9, kPss = 10;
bool want() {
    return os::env_on("WHR_SURFACES") && os::env_on("WHR_NATIVE_GS") &&
        os::env_on("WHR_DIRECT") && os::env_on("PS2_GS_HW") && os::env_on("PS2_HW_DECODE") &&
        g_scale == 1 && !g_bench.configured && !g_profile_out && !g_cap2_on &&
        !g_tex_overrides_enabled && !g_tex_dump_enabled && g_tex_pack.empty() &&
        os::env("PS2_DECODE_CACHE") != "0" && os::env("PS2_HW_DECODE_BASE").empty() &&
        os::env("PS2_HW_DECODE_PSMS").empty() && !os::env_on("PS2_GPU_HW") &&
        !os::env_on("PS2_GPU_HWCACHE");
}
void report() {
    if (!active) return;
    std::fprintf(stderr,"[whr-116] native targets, GS bytes %u, movie strips %llu, small targets %llu, direct %llu, captures %llu, states %llu, unsupported %llu\n",
        g_vram ? U(kMemorySize) : 0u,movies,shadows,frames,screen,saved,unsupported);
    if (pss_batches) std::fprintf(stderr,"[whr-116] PSS %llu tiles in %llu batches, %llu full frames\n",pss_blocks,pss_batches,pss_full);
}
void missing(const char *kind, U bp, U psm, U size) {
    if (++unsupported < 12)
        std::fprintf(stderr,"[whr-116] unsupported %s bp%u p%u extent%u\n",kind,bp,psm,size);
}

bool make_pass(bool upload,WGPUBindGroupLayout &bindings,WGPUPipelineLayout &pipe_layout,WGPUComputePipeline &pipeline) {
    static constexpr char movie_code[] = R"(
struct Config { rect:vec4u, options:vec4u }
@group(0) @binding(0) var dst: texture_storage_2d<rgba8unorm,write>;
@group(0) @binding(1) var<storage,read> pixels:array<u32>;
@group(0) @binding(2) var<uniform> conf:Config;
@compute @workgroup_size(8,8)
fn whr_movie(@builtin(global_invocation_id) p:vec3u) {
    let r=conf.rect;
    if(p.x>=r.x || p.y>=r.y) { return; }
    let value=pixels[conf.options.x + p.y*r.x+p.x];
    textureStore(dst,vec2i(r.zw+p.xy),unpack4x8unorm(value));
}
@compute @workgroup_size(8,8)
fn whr_pss(@builtin(global_invocation_id) p:vec3u) {
    if (p.x>=conf.rect.x || p.y>=conf.rect.y) { return; }
    let at=conf.options.x+(p.y>>4u)*257u;
    let pos=pixels[at];
    let xy=vec2u(p.x,p.y&15u);
    let pixel=pixels[at+1u+xy.y*16u+xy.x];
    textureStore(dst,vec2i(vec2u(pos&65535u,pos>>16u)+xy),unpack4x8unorm(pixel));
})";
    static constexpr char code[] = R"(
struct Config { rect:vec4u, options:vec4u }
@group(0) @binding(0) var src: texture_2d<f32>;
@group(0) @binding(1) var<storage,read_write> pixels: array<u32>;
@group(0) @binding(2) var<uniform> conf:Config;
@compute @workgroup_size(8,8)
fn whr_surface(@builtin(global_invocation_id) p:vec3u) {
    let r = conf.rect;
    if (p.x>=r.x || p.y>=r.y) { return; }
    let b = vec4u(round(textureLoad(src,vec2i(p.xy),0)*255.0));
    var c = b.x | (b.y<<8u) | (b.z<<16u);
    var a = b.w;
    if(r.w==2u || r.w==10u) {
        c &= 0xf8f8f8u;
        a = conf.options.x & 255u;
        if(b.w>=128u) { a = (conf.options.x>>8u)&255u; }
        else if(conf.options.y!=0u && c==0u) { a=0u; }
    }
    pixels[r.z+p.y*r.x+p.x] = c | (a<<24u);
})";
    WGPUBindGroupLayoutEntry le[3];
    for (U i=0; i<3; ++i) {
        le[i] = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        le[i].binding = i;
        le[i].visibility = WGPUShaderStage_Compute;
    }
    if (upload) {
        le[0].storageTexture.access = WGPUStorageTextureAccess_WriteOnly;
        le[0].storageTexture.format = WGPUTextureFormat_RGBA8Unorm;
        le[0].storageTexture.viewDimension = WGPUTextureViewDimension_2D;
        le[1].buffer.type = WGPUBufferBindingType_ReadOnlyStorage;
    } else {
        le[0].texture.sampleType = WGPUTextureSampleType_Float;
        le[0].texture.viewDimension = WGPUTextureViewDimension_2D;
        le[1].buffer.type = WGPUBufferBindingType_Storage;
    }
    le[2].buffer.type = WGPUBufferBindingType_Uniform;
    le[2].buffer.hasDynamicOffset = true;
    le[2].buffer.minBindingSize = kParamStride;
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = 3; ld.entries = le;
    bindings = wgpuDeviceCreateBindGroupLayout(g_device,&ld);
    if (!bindings) return false;
    WGPUPipelineLayoutDescriptor pd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pd.bindGroupLayoutCount = 1; pd.bindGroupLayouts = &bindings;
    pipe_layout = wgpuDeviceCreatePipelineLayout(g_device,&pd);
    if (!pipe_layout) return false;
    WGPUShaderSourceWGSL wg = WGPU_SHADER_SOURCE_WGSL_INIT;
    wg.code = view(upload ? movie_code : code);
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &wg.chain;
    WGPUShaderModule m = wgpuDeviceCreateShaderModule(g_device,&md);
    WGPUComputePipelineDescriptor cd = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    if (!m) return false;
    cd.layout = pipe_layout; cd.compute.module = m; cd.compute.entryPoint = view(upload ? "whr_movie" : "whr_surface");
    pipeline = wgpuDeviceCreateComputePipeline(g_device,&cd);
    if (upload) {
        cd.compute.entryPoint=view("whr_pss");
        upload_pss=wgpuDeviceCreateComputePipeline(g_device,&cd);
    }
    wgpuShaderModuleRelease(m);
    return pipeline != nullptr && (!upload || upload_pss != nullptr);
}

bool init() {
    return make_pass(false,layout,pl,convert) && make_pass(true,movie_layout,movie_pl,upload_movie);
}

void encode(WGPUCommandEncoder enc, const Command &c) {
    if (c.hw == kCopy) {
        WGPUTexelCopyTextureInfo src = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
        src.texture = g_hw_surface[c.param].color;
        src.origin = {c.whr_lo&65535u,c.whr_lo>>16,0};
        WGPUExtent3D size{c.x,c.y,1};
        if (c.param == c.slot) {
            // Self-copies may overlap. Use a scratch image for the source.
            dst.texture = g_hw_rt_copy;
            wgpuCommandEncoderCopyTextureToTexture(enc,&src,&dst,&size);
            src = dst;
        }
        dst.texture = g_hw_surface[c.slot].color;
        dst.origin = {c.whr_hi&65535u,c.whr_hi>>16,0};
        wgpuCommandEncoderCopyTextureToTexture(enc,&src,&dst,&size);
        return;
    }
    const bool upload = c.hw == kMovie || c.hw == kPss;
    WGPUBindGroupEntry be[3];
    for (U i=0; i<3; ++i) {
        be[i] = WGPU_BIND_GROUP_ENTRY_INIT;
        be[i].binding = i;
    }
    be[0].textureView = g_hw_surface[c.slot].color_view;
    be[1].buffer = upload ? g_data : g_decoded;
    be[1].size = upload ? g_data_size : g_decoded_words*4;
    be[2].buffer = g_params; be[2].size = kParamStride;
    WGPUBindGroupDescriptor desc = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    desc.layout = upload ? movie_layout : layout; desc.entryCount = 3; desc.entries = be;
    auto group = wgpuDeviceCreateBindGroup(g_device,&desc);
    auto pass = wgpuCommandEncoderBeginComputePass(enc,nullptr);
    wgpuComputePassEncoderSetPipeline(pass,c.hw==kPss ? upload_pss : upload ? upload_movie : convert);
    const U off = c.param*kParamStride;
    wgpuComputePassEncoderSetBindGroup(pass,0,group,1,&off);
    wgpuComputePassEncoderDispatchWorkgroups(pass,(c.x+7)/8,(c.y+7)/8,1);
    wgpuComputePassEncoderEnd(pass);
    wgpuComputePassEncoderRelease(pass);
    wgpuBindGroupRelease(group);
}
int find(U bp, U bw, U psm) {
    for (int i=0; i<g_hw_slots; ++i) {
        const auto &h = g_hw_slot[i];
        if (h.valid && h.fbp == bp && h.fbw == bw && h.fpsm == psm) return i;
    }
    return -1;
}
// The movie's two display pages share one 640x960 native image.
// DISPFB's base is in 256-byte blocks, so 4800 is the second 480 lines.
// Keep the original key for present deduplication and normalize only at use.
DisplaySource scanout(DisplaySource src) {
    if (src.fbp==4800 && src.fbw==10 && src.psm==0 &&
        src.width==640 && src.height==480) {
        src.fbp=0;
        src.dby+=480;
    }
    return src;
}
int acquire(U bp,U bw,U psm) {
    int slot = find(bp,bw,psm);
    if (slot>=0) return slot;
    slot = 0;
    for (int i=0; i<g_hw_slots; ++i) {
        if (!g_hw_slot[i].valid) { slot=i; break; }
        if (g_hw_slot[i].used<g_hw_slot[slot].used) slot=i;
    }
    auto &h = g_hw_slot[slot];
    h = {};
    h.fbp=bp; h.fbw=bw; h.fpsm=psm;
    h.valid=true;
    h.rx0=h.ry0=0;
    h.rx1=int(std::max(1u,bw)*64)-1;
    h.ry1=-1;
    return slot;
}
bool copy(Id buf, Id pos, Id reg) {
    const U w=reg&4095,h=(reg>>32)&4095;
    if (!w || !h) return true;
    const U sb=buf&16383,sw=(buf>>16)&63,sp=(buf>>24)&63;
    const U db=(buf>>32)&16383,dw=(buf>>48)&63,dp=(buf>>56)&63;
    const U sx=pos&2047,sy=(pos>>16)&2047,dx=(pos>>32)&2047,dy=(pos>>48)&2047;
    if (sx+w>kHwSize || sy+h>kHwSize || dx+w>kHwSize || dy+h>kHwSize) return false;
    const int from=find(sb,sw,sp), to=find(db,dw,dp);
    const Range changed=pages(db,dw,dp,dx,dy,dx+w-1,dy+h-1);
    if (from>=0) {
        if (sp!=dp || (to<0 && g_hw_slots<2)) return false;
        g_hw_slot[from].used=++g_hw_tick;
        const int dest=to<0 ? acquire(db,dw,dp) : to;
        auto &r=g_hw_slot[dest];
        r.ry1=std::max(r.ry1,int(dy+h-1));
        r.rx1=std::max(r.rx1,int(dx+w-1));
        r.used=++g_hw_tick;
        Command c{kRaster,w,h,U(from)};
        c.hw=kCopy; c.slot=dest; c.whr_lo=sx|(sy<<16); c.whr_hi=dx|(dy<<16);
        g_commands.push_back(c);
    } else {
        if (to>=0) return false;
        U src[5],dst[5],sh,mask;
        fmt_words(sp,sb,sw,src); fmt_words(dp,db,dw,dst);
        std::vector<U> pixels(w*h);
        for (U j=0;j<h;++j) for (U i=0;i<w;++i) {
            const U idx=loc_at_1x(src,sx+i,sy+j,sh,mask);
            const auto &cell=whrtex::cells[idx>>6];
            if (cell.source) pixels[j*w+i]=(whrtex::word(cell,(idx&63)*4)>>sh)&mask;
        }
        whrtex::TileEdit edit;
        for (U j=0;j<h;++j) for (U i=0;i<w;++i) {
            const U idx=loc_at_1x(dst,dx+i,dy+j,sh,mask);
            edit.put(idx,sh,mask,pixels[j*w+i]);
        }
    }
    mark_rendered(changed);
    clut_invalidate_range(changed);
    stamp_pages(changed,from>=0);
    return true;
}
void draw(int slot,const Batch &b,int x,int y) {
    auto &h = g_hw_slot[slot];
    h.zbp=b.zbp; h.zpsm=b.zpsm;
    h.rx1=std::max(h.rx1,x); h.ry1=std::max(h.ry1,y);
    h.zloaded=true;
    h.masked=h.stale=h.zstale=false;
}
bool movie(const PreOp &op) {
    const auto *r=op.rec;
    // Logo screens are ordinary strips. MPEG video switches DISPFB to a
    // different CT32 surface and writes individual macroblocks instead.
    if (op.pss_blocks) {
        const int slot=acquire(0,10,0);
        auto &h=g_hw_slot[slot];
        h.rx1=639; h.ry1=959; h.used=++g_hw_tick;
        const U rows=op.pss_blocks*16;
        Command cmd{kRaster,16,rows,push_params({16,rows,0,0,r[8]})};
        cmd.hw=kPss; cmd.slot=slot;
        g_commands.push_back(cmd);
        if (!pss_batches)
            std::fprintf(stderr,"[whr-116] first PSS tiles f%llu count %u, 640x480 via whr_pss\n",
                static_cast<unsigned long long>(frame_count()),op.pss_blocks);
        ++pss_batches;
        pss_blocks+=op.pss_blocks;
        pss_full+=op.pss_blocks==1200;
        return true;
    }
    if (!op.blob || r[0]!=2240 || r[1]!=10 || r[2]!=0 ||
        !r[5] || !r[7] || r[7]%r[5] || r[6]%r[5] || r[9] || r[10]!=32 ||
        op.x0>=640 || op.y0>=448 || r[5]>640-op.x0 || r[7]/r[5]>448-op.y0 ||
        op.blob->data.size()!=Id(r[7])*4) return false;
    auto slot=acquire(r[0],r[1],r[2]);
    auto &h=g_hw_slot[slot];
    h.ry1=447; h.zbp=6720; h.zpsm=48; h.zloaded=true; h.used=++g_hw_tick;
    // In 0.11.0 the very first IPU frame switched to a DMA copy into a
    // live render attachment. Use an ordered storage-image write instead.
    const U off=arena_append(op.blob->data.data(),op.blob->data.size());
    const U w=r[5], height=r[7]/w;
    Command c{kRaster,w,height,push_params({w,height,op.x0,op.y0,off})};
    c.hw=kMovie; c.slot=slot;
    if (!movies) {
        std::fprintf(stderr,"[whr-116] first logo strip f%llu %ux%u at %u,%u via whr_movie\n",
            static_cast<unsigned long long>(frame_count()),w,height,U(op.x0),U(op.y0));
        std::fflush(stderr);
    }
    g_commands.push_back(c);
    ++movies;
    return true;
}
// A sampled image is consumed before a subsequent conversion may reuse
// its destination. Command ordering supplies the dependency, not a CPU wait.
bool sample(const U *s,U &offset) {
    const int slot=find(s[12],s[13],s[14]);
    if (slot<0 || (s[15]&255)>10 || (s[15]>>8)>10) return false;
    const U w=1u<<(s[15]&255), h=1u<<(s[15]>>8);
    const U n=w*h;
    if(g_decoded_used+n>kDecodedWords) return false;
    offset=kCachedWords+g_decoded_used;
    g_decoded_used+=n;
    Command c{kRaster,w,h,push_params({w,h,offset,s[14],s[20],s[0]&32768u})};
    c.slot=slot; c.hw=kConvert;
    g_commands.push_back(c);
    ++shadows;
    return true;
}
} // namespace whrsurf

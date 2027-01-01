// SDL GPU driver on WebGPU (Emscripten, emdawnwebgpu), plugged into SDL as its PrivateGPUDriver.
//
// Shaders are WGSL text passed as SDL_GPU_SHADERFORMAT_PRIVATE, laid out as SDL lays out SPIR-V (see
// tools/shaders/gen_wgsl.py): group 0/2 the vertex/fragment textures (binding n) and samplers (16 + n),
// group 1/3 their uniform buffers (binding = slot). The device comes from the page
// (Module.preinitializedWebGPUDevice), which asks for the optional features the game uses.

#include "SDL_internal.h"
#include "gpu/SDL_sysgpu.h"

#include <emscripten/emscripten.h>
#include <webgpu/webgpu.h>

#define SAMPLER_BINDING_BASE 16
#define TEXTURE_GROUP(stage) ((stage) == 0 ? 0 : 2)
#define UNIFORM_GROUP(stage) ((stage) == 0 ? 1 : 3)
#define UNIFORM_BLOCK_SIZE   (1024 * 1024)
#define UNIFORM_ALIGNMENT    256
#define COPY_ROW_ALIGNMENT   256

typedef struct WebGPURenderer WebGPURenderer;

typedef struct UniformBlock
{
    WGPUBuffer buffer;
    Uint8 *data;
    Uint32 used;
    WGPUBindGroup groups[2]; // vertex, fragment
} UniformBlock;

typedef struct TextureSlot
{
    bool used;
    WGPUTextureViewDimension dimension;
    WGPUTextureSampleType sample_type;
} TextureSlot;

typedef struct WebGPUShader
{
    WGPUShaderModule module;
    char *entry;
    int stage; // 0 vertex, 1 fragment
    Uint32 num_samplers, num_storage_textures, num_storage_buffers, num_uniform_buffers;
    TextureSlot textures[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    WGPUSamplerBindingType samplers[MAX_TEXTURE_SAMPLERS_PER_STAGE]; // BindingNotUsed when the shader has none
} WebGPUShader;

// The layout of a stage's textures and samplers. Pipelines that agree on it share one, so that they share the bind groups too.
typedef struct TextureLayout
{
    int stage;
    TextureSlot textures[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    WGPUSamplerBindingType samplers[MAX_TEXTURE_SAMPLERS_PER_STAGE];
    WGPUBindGroupLayout layout;
    Uint32 id;
} TextureLayout;

// A bind group is dear to make and the same few hundred come back in every frame: they are kept by what is in them (the ids of
// the layout, the textures and the samplers, which are never given twice) until they have not been used for a while.
typedef struct TextureGroup
{
    struct TextureGroup *next;
    WGPUBindGroup group;
    Uint32 last_used; // submission
    Uint32 key_length;
    Uint32 key[1 + MAX_TEXTURE_SAMPLERS_PER_STAGE * 2];
} TextureGroup;

#define TEXTURE_GROUP_BUCKETS 4096 // (a power of two)
#define TEXTURE_GROUP_KEPT    1024 // submissions

typedef struct WebGPUGraphicsPipeline
{
    GraphicsPipelineCommonHeader common;
    WGPURenderPipeline pipeline;
    const TextureLayout *texture_layouts[2];
    TextureSlot textures[2][MAX_TEXTURE_SAMPLERS_PER_STAGE];
    bool samplers[2][MAX_TEXTURE_SAMPLERS_PER_STAGE];
} WebGPUGraphicsPipeline;

typedef struct WebGPUTexture
{
    TextureCommonHeader common;
    WGPUTexture texture;
    WGPUTextureView view; // for sampling
    Uint32 view_id;
    WGPUTextureFormat format;
} WebGPUTexture;

typedef struct WebGPUBuffer
{
    WGPUBuffer buffer;
    Uint32 size;
} WebGPUBuffer;

typedef struct WebGPUSampler
{
    WGPUSampler sampler;
    Uint32 id;
} WebGPUSampler;

typedef struct Readback
{
    WGPUBuffer buffer;
    Uint32 offset;       // into the transfer buffer
    Uint32 row_bytes;    // of the transfer buffer
    Uint32 padded_bytes; // of the readback buffer
    Uint32 rows;
} Readback;

typedef struct WebGPUTransferBuffer
{
    Uint8 *data;
    Uint32 size;
    Readback *readbacks;
    Uint32 readback_count;
} WebGPUTransferBuffer;

typedef struct WebGPUFence
{
    bool done;
} WebGPUFence;

typedef struct WebGPUCommandBuffer
{
    CommandBufferCommonHeader common;
    WebGPURenderer *renderer;
    WGPUCommandEncoder encoder;
    WGPURenderPassEncoder pass;
    WebGPUGraphicsPipeline *pipeline;

    UniformBlock **blocks;
    Uint32 block_count, block_capacity;
    Uint32 uniform_offsets[2][MAX_UNIFORM_BUFFERS_PER_STAGE];
    Uint32 uniform_lengths[2][MAX_UNIFORM_BUFFERS_PER_STAGE];
    bool uniforms_dirty[2];

    SDL_GPUTextureSamplerBinding samplers[2][MAX_TEXTURE_SAMPLERS_PER_STAGE];
    bool samplers_dirty[2];

    // What the pass has already: setting it again is left out.
    WGPUBindGroup set_groups[2];
    struct
    {
        WGPUBuffer buffer;
        Uint32 offset;
    } set_vertices[MAX_VERTEX_BUFFERS], set_indices;
    SDL_GPUIndexElementSize set_index_size;

    WGPUTexture swapchain_texture;
} WebGPUCommandBuffer;

typedef struct WebGPUWindow
{
    SDL_Window *window;
    WGPUSurface surface;
    Uint32 width, height;
    WebGPUTexture texture;
} WebGPUWindow;

struct WebGPURenderer
{
    SDL_GPUDevice *sdl_device;
    SDL_PropertiesID props;
    WGPUInstance instance;
    WGPUDevice device;
    WGPUQueue queue;
    bool timed_wait;
    WGPUBindGroupLayout uniform_layouts[2];

    TextureLayout **texture_layouts;
    Uint32 texture_layout_count, texture_layout_capacity;
    TextureGroup *texture_groups[TEXTURE_GROUP_BUCKETS];
    Uint32 last_id, submissions, tidied; // (tidied: the submission the groups were last looked through)

    UniformBlock **free_blocks;
    Uint32 free_block_count, free_block_capacity;

    WebGPUWindow **windows;
    Uint32 window_count;

    SDL_GPUSampler *blit_linear, *blit_nearest;
    SDL_GPUShader *blit_vertex, *blit_2d, *blit_2d_array;
    BlitPipelineCacheEntry *blit_pipelines;
    Uint32 blit_pipeline_count, blit_pipeline_capacity;

    // Released while commands that may use them are being recorded: destroyed once those are submitted, as SDL promises.
    Uint32 open_commands;
    WGPUTexture *released_textures;
    Uint32 released_texture_count, released_texture_capacity;
    WGPUBuffer *released_buffers;
    Uint32 released_buffer_count, released_buffer_capacity;
};

static WGPUStringView View(const char *s)
{
    WGPUStringView v = { s, s ? SDL_strlen(s) : 0 };
    return v;
}

static Uint32 AlignUp(Uint32 n, Uint32 a)
{
    return (n + a - 1) / a * a;
}

// Formats

static WGPUTextureFormat TextureFormat(SDL_GPUTextureFormat f)
{
    switch (f) {
    case SDL_GPU_TEXTUREFORMAT_A8_UNORM: return WGPUTextureFormat_R8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R8_UNORM: return WGPUTextureFormat_R8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R8G8_UNORM: return WGPUTextureFormat_RG8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM: return WGPUTextureFormat_RGBA8Unorm;
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB: return WGPUTextureFormat_RGBA8UnormSrgb;
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM: return WGPUTextureFormat_BGRA8Unorm;
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB: return WGPUTextureFormat_BGRA8UnormSrgb;
    case SDL_GPU_TEXTUREFORMAT_R16_UNORM: return WGPUTextureFormat_R16Unorm;
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM: return WGPUTextureFormat_RGBA16Unorm;
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UINT: return WGPUTextureFormat_RGBA16Uint;
    case SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT: return WGPUTextureFormat_RGBA16Float;
    case SDL_GPU_TEXTUREFORMAT_R32_FLOAT: return WGPUTextureFormat_R32Float;
    case SDL_GPU_TEXTUREFORMAT_R32G32B32A32_FLOAT: return WGPUTextureFormat_RGBA32Float;
    case SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM: return WGPUTextureFormat_BC1RGBAUnorm;
    case SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM: return WGPUTextureFormat_BC2RGBAUnorm;
    case SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM: return WGPUTextureFormat_BC3RGBAUnorm;
    case SDL_GPU_TEXTUREFORMAT_D16_UNORM: return WGPUTextureFormat_Depth16Unorm;
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM: return WGPUTextureFormat_Depth24Plus;
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT: return WGPUTextureFormat_Depth32Float;
    case SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT: return WGPUTextureFormat_Depth24PlusStencil8;
    case SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT: return WGPUTextureFormat_Depth32FloatStencil8;
    default: return WGPUTextureFormat_Undefined;
    }
}

static bool FormatAvailable(WebGPURenderer *r, SDL_GPUTextureFormat f)
{
    switch (TextureFormat(f)) {
    case WGPUTextureFormat_Undefined:
        return false;
    case WGPUTextureFormat_BC1RGBAUnorm:
    case WGPUTextureFormat_BC2RGBAUnorm:
    case WGPUTextureFormat_BC3RGBAUnorm:
        return wgpuDeviceHasFeature(r->device, WGPUFeatureName_TextureCompressionBC);
    case WGPUTextureFormat_R16Unorm:
    case WGPUTextureFormat_RGBA16Unorm:
        return wgpuDeviceHasFeature(r->device, WGPUFeatureName_TextureFormatsTier1) ||
               wgpuDeviceHasFeature(r->device, WGPUFeatureName_Unorm16TextureFormats);
    case WGPUTextureFormat_Depth32FloatStencil8:
        return wgpuDeviceHasFeature(r->device, WGPUFeatureName_Depth32FloatStencil8);
    default:
        return true;
    }
}

static WGPUVertexFormat VertexFormat(SDL_GPUVertexElementFormat f)
{
    switch (f) {
    case SDL_GPU_VERTEXELEMENTFORMAT_INT: return WGPUVertexFormat_Sint32;
    case SDL_GPU_VERTEXELEMENTFORMAT_INT2: return WGPUVertexFormat_Sint32x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_INT3: return WGPUVertexFormat_Sint32x3;
    case SDL_GPU_VERTEXELEMENTFORMAT_INT4: return WGPUVertexFormat_Sint32x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_UINT: return WGPUVertexFormat_Uint32;
    case SDL_GPU_VERTEXELEMENTFORMAT_UINT2: return WGPUVertexFormat_Uint32x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_UINT3: return WGPUVertexFormat_Uint32x3;
    case SDL_GPU_VERTEXELEMENTFORMAT_UINT4: return WGPUVertexFormat_Uint32x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_FLOAT: return WGPUVertexFormat_Float32;
    case SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2: return WGPUVertexFormat_Float32x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3: return WGPUVertexFormat_Float32x3;
    case SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4: return WGPUVertexFormat_Float32x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_BYTE2: return WGPUVertexFormat_Sint8x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_BYTE4: return WGPUVertexFormat_Sint8x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_UBYTE2: return WGPUVertexFormat_Uint8x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4: return WGPUVertexFormat_Uint8x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_BYTE2_NORM: return WGPUVertexFormat_Snorm8x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_BYTE4_NORM: return WGPUVertexFormat_Snorm8x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_UBYTE2_NORM: return WGPUVertexFormat_Unorm8x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM: return WGPUVertexFormat_Unorm8x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_SHORT2: return WGPUVertexFormat_Sint16x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_SHORT4: return WGPUVertexFormat_Sint16x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_USHORT2: return WGPUVertexFormat_Uint16x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_USHORT4: return WGPUVertexFormat_Uint16x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_SHORT2_NORM: return WGPUVertexFormat_Snorm16x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_SHORT4_NORM: return WGPUVertexFormat_Snorm16x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_USHORT2_NORM: return WGPUVertexFormat_Unorm16x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_USHORT4_NORM: return WGPUVertexFormat_Unorm16x4;
    case SDL_GPU_VERTEXELEMENTFORMAT_HALF2: return WGPUVertexFormat_Float16x2;
    case SDL_GPU_VERTEXELEMENTFORMAT_HALF4: return WGPUVertexFormat_Float16x4;
    default: return WGPUVertexFormat_Float32;
    }
}

static WGPUBlendFactor BlendFactor(SDL_GPUBlendFactor f)
{
    switch (f) {
    case SDL_GPU_BLENDFACTOR_ZERO: return WGPUBlendFactor_Zero;
    case SDL_GPU_BLENDFACTOR_ONE: return WGPUBlendFactor_One;
    case SDL_GPU_BLENDFACTOR_SRC_COLOR: return WGPUBlendFactor_Src;
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR: return WGPUBlendFactor_OneMinusSrc;
    case SDL_GPU_BLENDFACTOR_DST_COLOR: return WGPUBlendFactor_Dst;
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR: return WGPUBlendFactor_OneMinusDst;
    case SDL_GPU_BLENDFACTOR_SRC_ALPHA: return WGPUBlendFactor_SrcAlpha;
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA: return WGPUBlendFactor_OneMinusSrcAlpha;
    case SDL_GPU_BLENDFACTOR_DST_ALPHA: return WGPUBlendFactor_DstAlpha;
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA: return WGPUBlendFactor_OneMinusDstAlpha;
    case SDL_GPU_BLENDFACTOR_CONSTANT_COLOR: return WGPUBlendFactor_Constant;
    case SDL_GPU_BLENDFACTOR_ONE_MINUS_CONSTANT_COLOR: return WGPUBlendFactor_OneMinusConstant;
    case SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE: return WGPUBlendFactor_SrcAlphaSaturated;
    default: return WGPUBlendFactor_One;
    }
}

static WGPUBlendOperation BlendOp(SDL_GPUBlendOp op)
{
    switch (op) {
    case SDL_GPU_BLENDOP_SUBTRACT: return WGPUBlendOperation_Subtract;
    case SDL_GPU_BLENDOP_REVERSE_SUBTRACT: return WGPUBlendOperation_ReverseSubtract;
    case SDL_GPU_BLENDOP_MIN: return WGPUBlendOperation_Min;
    case SDL_GPU_BLENDOP_MAX: return WGPUBlendOperation_Max;
    default: return WGPUBlendOperation_Add;
    }
}

static WGPUCompareFunction CompareOp(SDL_GPUCompareOp op)
{
    switch (op) {
    case SDL_GPU_COMPAREOP_NEVER: return WGPUCompareFunction_Never;
    case SDL_GPU_COMPAREOP_LESS: return WGPUCompareFunction_Less;
    case SDL_GPU_COMPAREOP_EQUAL: return WGPUCompareFunction_Equal;
    case SDL_GPU_COMPAREOP_LESS_OR_EQUAL: return WGPUCompareFunction_LessEqual;
    case SDL_GPU_COMPAREOP_GREATER: return WGPUCompareFunction_Greater;
    case SDL_GPU_COMPAREOP_NOT_EQUAL: return WGPUCompareFunction_NotEqual;
    case SDL_GPU_COMPAREOP_GREATER_OR_EQUAL: return WGPUCompareFunction_GreaterEqual;
    default: return WGPUCompareFunction_Always;
    }
}

static WGPUStencilOperation StencilOp(SDL_GPUStencilOp op)
{
    switch (op) {
    case SDL_GPU_STENCILOP_ZERO: return WGPUStencilOperation_Zero;
    case SDL_GPU_STENCILOP_REPLACE: return WGPUStencilOperation_Replace;
    case SDL_GPU_STENCILOP_INCREMENT_AND_CLAMP: return WGPUStencilOperation_IncrementClamp;
    case SDL_GPU_STENCILOP_DECREMENT_AND_CLAMP: return WGPUStencilOperation_DecrementClamp;
    case SDL_GPU_STENCILOP_INVERT: return WGPUStencilOperation_Invert;
    case SDL_GPU_STENCILOP_INCREMENT_AND_WRAP: return WGPUStencilOperation_IncrementWrap;
    case SDL_GPU_STENCILOP_DECREMENT_AND_WRAP: return WGPUStencilOperation_DecrementWrap;
    default: return WGPUStencilOperation_Keep;
    }
}

static WGPUAddressMode AddressMode(SDL_GPUSamplerAddressMode m)
{
    switch (m) {
    case SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT: return WGPUAddressMode_MirrorRepeat;
    case SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE: return WGPUAddressMode_ClampToEdge;
    default: return WGPUAddressMode_Repeat;
    }
}

static WGPUStencilFaceState StencilFace(const SDL_GPUStencilOpState *s, bool enabled)
{
    WGPUStencilFaceState f = WGPU_STENCIL_FACE_STATE_INIT;
    if (enabled) {
        f.compare = CompareOp(s->compare_op);
        f.failOp = StencilOp(s->fail_op);
        f.depthFailOp = StencilOp(s->depth_fail_op);
        f.passOp = StencilOp(s->pass_op);
    } else {
        f.compare = WGPUCompareFunction_Always;
        f.failOp = f.depthFailOp = f.passOp = WGPUStencilOperation_Keep;
    }
    return f;
}

// Uniform buffers: each command buffer writes its uniforms into blocks of CPU memory, copied to their
// GPU buffers right before it is submitted (queue order keeps earlier submissions' data intact).

static UniformBlock *AcquireUniformBlock(WebGPURenderer *r)
{
    if (r->free_block_count > 0) {
        UniformBlock *b = r->free_blocks[--r->free_block_count];
        b->used = 0;
        return b;
    }
    UniformBlock *b = SDL_calloc(1, sizeof(UniformBlock));
    b->data = SDL_malloc(UNIFORM_BLOCK_SIZE + UNIFORM_BUFFER_SIZE);
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst;
    bd.size = UNIFORM_BLOCK_SIZE + UNIFORM_BUFFER_SIZE;
    b->buffer = wgpuDeviceCreateBuffer(r->device, &bd);
    for (int stage = 0; stage < 2; stage += 1) {
        WGPUBindGroupEntry entries[MAX_UNIFORM_BUFFERS_PER_STAGE];
        for (Uint32 i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; i += 1) {
            WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
            e.binding = i;
            e.buffer = b->buffer;
            e.size = UNIFORM_BUFFER_SIZE;
            entries[i] = e;
        }
        WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
        gd.layout = r->uniform_layouts[stage];
        gd.entryCount = MAX_UNIFORM_BUFFERS_PER_STAGE;
        gd.entries = entries;
        b->groups[stage] = wgpuDeviceCreateBindGroup(r->device, &gd);
    }
    return b;
}

static void ReturnUniformBlocks(WebGPUCommandBuffer *cmd)
{
    WebGPURenderer *r = cmd->renderer;
    for (Uint32 i = 0; i < cmd->block_count; i += 1) {
        EXPAND_ARRAY_IF_NEEDED(r->free_blocks, UniformBlock *, r->free_block_count + 1, r->free_block_capacity, r->free_block_capacity * 2 + 4);
        r->free_blocks[r->free_block_count++] = cmd->blocks[i];
    }
    cmd->block_count = 0;
}

static UniformBlock *CurrentBlock(WebGPUCommandBuffer *cmd)
{
    if (cmd->block_count == 0) {
        EXPAND_ARRAY_IF_NEEDED(cmd->blocks, UniformBlock *, 1, cmd->block_capacity, 4);
        cmd->blocks[cmd->block_count++] = AcquireUniformBlock(cmd->renderer);
    }
    return cmd->blocks[cmd->block_count - 1];
}

static void PushUniform(WebGPUCommandBuffer *cmd, int stage, Uint32 slot, const void *data, Uint32 length)
{
    UniformBlock *block = CurrentBlock(cmd);
    if (length == cmd->uniform_lengths[stage][slot] && SDL_memcmp(block->data + cmd->uniform_offsets[stage][slot], data, length) == 0) {
        return; // (as it is)
    }
    Uint32 needed = AlignUp(length, UNIFORM_ALIGNMENT);
    if (block->used + needed > UNIFORM_BLOCK_SIZE) {
        // A bind group covers one buffer: the other slots' current data moves to the new block too.
        UniformBlock *previous = block;
        EXPAND_ARRAY_IF_NEEDED(cmd->blocks, UniformBlock *, cmd->block_count + 1, cmd->block_capacity, cmd->block_capacity * 2);
        block = AcquireUniformBlock(cmd->renderer);
        cmd->blocks[cmd->block_count++] = block;
        for (int s = 0; s < 2; s += 1) {
            for (Uint32 i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; i += 1) {
                Uint32 n = cmd->uniform_lengths[s][i];
                if (n == 0 || (s == stage && i == slot)) {
                    continue;
                }
                SDL_memcpy(block->data + block->used, previous->data + cmd->uniform_offsets[s][i], n);
                cmd->uniform_offsets[s][i] = block->used;
                block->used += AlignUp(n, UNIFORM_ALIGNMENT);
            }
        }
        cmd->uniforms_dirty[0] = cmd->uniforms_dirty[1] = true;
    }
    SDL_memcpy(block->data + block->used, data, length);
    cmd->uniform_offsets[stage][slot] = block->used;
    cmd->uniform_lengths[stage][slot] = length;
    block->used += needed;
    cmd->uniforms_dirty[stage] = true;
}

// Shaders

// Whether the texture called `name` is read through a sampler anywhere (textureSample*, textureGather*):
// textures only loaded may have formats WebGPU cannot filter (rgba16unorm).
static bool SampledTexture(const char *wgsl, const char *name, size_t length)
{
    for (const char *p = SDL_strstr(wgsl, "texture"); p; p = SDL_strstr(p + 7, "texture")) {
        if (SDL_strncmp(p + 7, "Sample", 6) != 0 && SDL_strncmp(p + 7, "Gather", 6) != 0) {
            continue;
        }
        const char *open = SDL_strchr(p, '(');
        while (open && *++open == ' ') {
        }
        if (open && SDL_strncmp(open, name, length) == 0 && (open[length] == ',' || open[length] == ' ')) {
            return true;
        }
    }
    return false;
}

static void ParseBindings(WebGPUShader *shader, const char *wgsl)
{
    const int group = TEXTURE_GROUP(shader->stage);
    for (const char *p = SDL_strstr(wgsl, "@group("); p; p = SDL_strstr(p + 1, "@group(")) {
        const int g = SDL_atoi(p + 7);
        const char *b = SDL_strstr(p, "@binding(");
        const char *var = b ? SDL_strstr(b, "var") : NULL;
        const char *colon = var ? SDL_strchr(var, ':') : NULL;
        if (!colon || g != group) {
            continue;
        }
        const int binding = SDL_atoi(b + 9);
        const char *name = SDL_strchr(var, ' ');
        while (name && *name == ' ') {
            name += 1;
        }
        while (*++colon == ' ') {
        }
        if (SDL_strncmp(colon, "sampler", 7) == 0) {
            const int slot = binding - SAMPLER_BINDING_BASE;
            if (slot >= 0 && slot < MAX_TEXTURE_SAMPLERS_PER_STAGE) {
                shader->samplers[slot] = SDL_strncmp(colon, "sampler_comparison", 18) == 0 ? WGPUSamplerBindingType_Comparison : WGPUSamplerBindingType_Filtering;
            }
        } else if (SDL_strncmp(colon, "texture_", 8) == 0 && binding < MAX_TEXTURE_SAMPLERS_PER_STAGE) {
            TextureSlot *t = &shader->textures[binding];
            const char *element = SDL_strchr(colon, '<');
            t->used = true;
            if (SDL_strncmp(colon, "texture_2d_array", 16) == 0 || SDL_strncmp(colon, "texture_depth_2d_array", 22) == 0) {
                t->dimension = WGPUTextureViewDimension_2DArray;
            } else if (SDL_strncmp(colon, "texture_cube_array", 18) == 0) {
                t->dimension = WGPUTextureViewDimension_CubeArray;
            } else if (SDL_strncmp(colon, "texture_cube", 12) == 0 || SDL_strncmp(colon, "texture_depth_cube", 18) == 0) {
                t->dimension = WGPUTextureViewDimension_Cube;
            } else if (SDL_strncmp(colon, "texture_3d", 10) == 0) {
                t->dimension = WGPUTextureViewDimension_3D;
            } else {
                t->dimension = WGPUTextureViewDimension_2D;
            }
            if (SDL_strncmp(colon, "texture_depth", 13) == 0) {
                t->sample_type = WGPUTextureSampleType_Depth;
            } else if (element && SDL_strncmp(element, "<u32>", 5) == 0) {
                t->sample_type = WGPUTextureSampleType_Uint;
            } else if (element && SDL_strncmp(element, "<i32>", 5) == 0) {
                t->sample_type = WGPUTextureSampleType_Sint;
            } else {
                size_t length = (size_t)(colon - name);
                while (length > 0 && (name[length - 1] == ':' || name[length - 1] == ' ')) {
                    length -= 1;
                }
                t->sample_type = SampledTexture(wgsl, name, length) ? WGPUTextureSampleType_Float : WGPUTextureSampleType_UnfilterableFloat;
            }
        }
    }
}

static SDL_GPUShader *WEBGPU_CreateShader(SDL_GPURenderer *driverData, const SDL_GPUShaderCreateInfo *info)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    if (info->format != SDL_GPU_SHADERFORMAT_PRIVATE) {
        SDL_SetError("WebGPU: shaders are WGSL text (SDL_GPU_SHADERFORMAT_PRIVATE)");
        return NULL;
    }
    char *code = SDL_malloc(info->code_size + 1);
    SDL_memcpy(code, info->code, info->code_size);
    code[info->code_size] = '\0';

    WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
    source.code = View(code);
    WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    md.nextInChain = &source.chain;

    WebGPUShader *shader = SDL_calloc(1, sizeof(WebGPUShader));
    shader->module = wgpuDeviceCreateShaderModule(r->device, &md);
    shader->entry = SDL_strdup(info->entrypoint ? info->entrypoint : "main");
    shader->stage = info->stage == SDL_GPU_SHADERSTAGE_VERTEX ? 0 : 1;
    shader->num_samplers = info->num_samplers;
    shader->num_storage_textures = info->num_storage_textures;
    shader->num_storage_buffers = info->num_storage_buffers;
    shader->num_uniform_buffers = info->num_uniform_buffers;
    for (int i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i += 1) {
        shader->samplers[i] = WGPUSamplerBindingType_BindingNotUsed;
    }
    ParseBindings(shader, code);
    SDL_free(code);
    return (SDL_GPUShader *)shader;
}

static void WEBGPU_ReleaseShader(SDL_GPURenderer *driverData, SDL_GPUShader *s)
{
    WebGPUShader *shader = (WebGPUShader *)s;
    wgpuShaderModuleRelease(shader->module);
    SDL_free(shader->entry);
    SDL_free(shader);
}

// Pipelines

static const TextureLayout *LayoutOf(WebGPURenderer *r, const WebGPUShader *shader)
{
    for (Uint32 i = 0; i < r->texture_layout_count; i += 1) {
        const TextureLayout *l = r->texture_layouts[i];
        bool same = l->stage == shader->stage;
        for (Uint32 n = 0; same && n < MAX_TEXTURE_SAMPLERS_PER_STAGE; n += 1) {
            const TextureSlot *a = &l->textures[n], *b = &shader->textures[n];
            same = a->used == b->used && (!a->used || (a->dimension == b->dimension && a->sample_type == b->sample_type)) && l->samplers[n] == shader->samplers[n];
        }
        if (same) {
            return l;
        }
    }
    WGPUBindGroupLayoutEntry entries[MAX_TEXTURE_SAMPLERS_PER_STAGE * 2];
    Uint32 count = 0;
    const WGPUShaderStage visibility = shader->stage == 0 ? WGPUShaderStage_Vertex : WGPUShaderStage_Fragment;
    for (Uint32 i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i += 1) {
        if (shader->textures[i].used) {
            WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
            e.binding = i;
            e.visibility = visibility;
            e.texture.sampleType = shader->textures[i].sample_type;
            e.texture.viewDimension = shader->textures[i].dimension;
            entries[count++] = e;
        }
        if (shader->samplers[i] != WGPUSamplerBindingType_BindingNotUsed) {
            WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
            e.binding = SAMPLER_BINDING_BASE + i;
            e.visibility = visibility;
            e.sampler.type = shader->samplers[i];
            entries[count++] = e;
        }
    }
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = count;
    ld.entries = entries;
    TextureLayout *l = SDL_calloc(1, sizeof(TextureLayout));
    l->stage = shader->stage;
    SDL_memcpy(l->textures, shader->textures, sizeof(l->textures));
    SDL_memcpy(l->samplers, shader->samplers, sizeof(l->samplers));
    l->layout = wgpuDeviceCreateBindGroupLayout(r->device, &ld);
    l->id = ++r->last_id;
    EXPAND_ARRAY_IF_NEEDED(r->texture_layouts, TextureLayout *, r->texture_layout_count + 1, r->texture_layout_capacity, r->texture_layout_capacity * 2 + 16);
    r->texture_layouts[r->texture_layout_count++] = l;
    return l;
}

static SDL_GPUGraphicsPipeline *WEBGPU_CreateGraphicsPipeline(SDL_GPURenderer *driverData, const SDL_GPUGraphicsPipelineCreateInfo *info)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    WebGPUShader *vs = (WebGPUShader *)info->vertex_shader;
    WebGPUShader *fs = (WebGPUShader *)info->fragment_shader;
    WebGPUGraphicsPipeline *p = SDL_calloc(1, sizeof(WebGPUGraphicsPipeline));

    p->common.num_vertex_samplers = vs->num_samplers;
    p->common.num_vertex_storage_textures = vs->num_storage_textures;
    p->common.num_vertex_storage_buffers = vs->num_storage_buffers;
    p->common.num_vertex_uniform_buffers = vs->num_uniform_buffers;
    p->common.num_fragment_samplers = fs->num_samplers;
    p->common.num_fragment_storage_textures = fs->num_storage_textures;
    p->common.num_fragment_storage_buffers = fs->num_storage_buffers;
    p->common.num_fragment_uniform_buffers = fs->num_uniform_buffers;

    const WebGPUShader *stages[2] = { vs, fs };
    for (int s = 0; s < 2; s += 1) {
        p->texture_layouts[s] = LayoutOf(r, stages[s]);
        for (int i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i += 1) {
            p->textures[s][i] = stages[s]->textures[i];
            p->samplers[s][i] = stages[s]->samplers[i] != WGPUSamplerBindingType_BindingNotUsed;
        }
    }
    WGPUBindGroupLayout layouts[4] = { p->texture_layouts[0]->layout, r->uniform_layouts[0], p->texture_layouts[1]->layout, r->uniform_layouts[1] };
    WGPUPipelineLayoutDescriptor pld = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    pld.bindGroupLayoutCount = 4;
    pld.bindGroupLayouts = layouts;
    WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(r->device, &pld);

    const SDL_GPUVertexInputState *vi = &info->vertex_input_state;
    WGPUVertexBufferLayout buffers[MAX_VERTEX_BUFFERS];
    WGPUVertexAttribute attributes[MAX_VERTEX_ATTRIBUTES];
    Uint32 buffer_count = 0;
    for (Uint32 i = 0; i < vi->num_vertex_buffers; i += 1) {
        const SDL_GPUVertexBufferDescription *d = &vi->vertex_buffer_descriptions[i];
        if (d->slot + 1 > buffer_count) {
            buffer_count = d->slot + 1;
        }
    }
    for (Uint32 i = 0; i < buffer_count; i += 1) {
        WGPUVertexBufferLayout l = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
        l.stepMode = WGPUVertexStepMode_Vertex;
        buffers[i] = l;
    }
    for (Uint32 i = 0; i < vi->num_vertex_buffers; i += 1) {
        const SDL_GPUVertexBufferDescription *d = &vi->vertex_buffer_descriptions[i];
        buffers[d->slot].arrayStride = d->pitch;
        buffers[d->slot].stepMode = d->input_rate == SDL_GPU_VERTEXINPUTRATE_INSTANCE ? WGPUVertexStepMode_Instance : WGPUVertexStepMode_Vertex;
    }
    // Attributes grouped by buffer, so that each layout points at its own run of them.
    Uint32 attribute_count = 0;
    for (Uint32 slot = 0; slot < buffer_count; slot += 1) {
        buffers[slot].attributes = &attributes[attribute_count];
        for (Uint32 i = 0; i < vi->num_vertex_attributes; i += 1) {
            const SDL_GPUVertexAttribute *a = &vi->vertex_attributes[i];
            if (a->buffer_slot != slot) {
                continue;
            }
            WGPUVertexAttribute wa = WGPU_VERTEX_ATTRIBUTE_INIT;
            wa.format = VertexFormat(a->format);
            wa.offset = a->offset;
            wa.shaderLocation = a->location;
            attributes[attribute_count++] = wa;
            buffers[slot].attributeCount += 1;
        }
    }

    WGPUColorTargetState targets[MAX_COLOR_TARGET_BINDINGS];
    WGPUBlendState blends[MAX_COLOR_TARGET_BINDINGS];
    for (Uint32 i = 0; i < info->target_info.num_color_targets; i += 1) {
        const SDL_GPUColorTargetDescription *d = &info->target_info.color_target_descriptions[i];
        const SDL_GPUColorTargetBlendState *b = &d->blend_state;
        WGPUColorTargetState t = WGPU_COLOR_TARGET_STATE_INIT;
        t.format = TextureFormat(d->format);
        t.writeMask = b->enable_color_write_mask ? (WGPUColorWriteMask)b->color_write_mask : WGPUColorWriteMask_All;
        if (b->enable_blend) {
            WGPUBlendState bs = WGPU_BLEND_STATE_INIT;
            bs.color.operation = BlendOp(b->color_blend_op);
            bs.color.srcFactor = BlendFactor(b->src_color_blendfactor);
            bs.color.dstFactor = BlendFactor(b->dst_color_blendfactor);
            bs.alpha.operation = BlendOp(b->alpha_blend_op);
            bs.alpha.srcFactor = BlendFactor(b->src_alpha_blendfactor);
            bs.alpha.dstFactor = BlendFactor(b->dst_alpha_blendfactor);
            blends[i] = bs;
            t.blend = &blends[i];
        }
        targets[i] = t;
    }

    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = fs->module;
    fragment.entryPoint = View(fs->entry);
    fragment.targetCount = info->target_info.num_color_targets;
    fragment.targets = targets;

    WGPURenderPipelineDescriptor pd = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    pd.layout = layout;
    pd.vertex.module = vs->module;
    pd.vertex.entryPoint = View(vs->entry);
    pd.vertex.bufferCount = buffer_count;
    pd.vertex.buffers = buffers;
    pd.fragment = &fragment;

    switch (info->primitive_type) {
    case SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP: pd.primitive.topology = WGPUPrimitiveTopology_TriangleStrip; break;
    case SDL_GPU_PRIMITIVETYPE_LINELIST: pd.primitive.topology = WGPUPrimitiveTopology_LineList; break;
    case SDL_GPU_PRIMITIVETYPE_LINESTRIP: pd.primitive.topology = WGPUPrimitiveTopology_LineStrip; break;
    case SDL_GPU_PRIMITIVETYPE_POINTLIST: pd.primitive.topology = WGPUPrimitiveTopology_PointList; break;
    default: pd.primitive.topology = WGPUPrimitiveTopology_TriangleList; break;
    }
    pd.primitive.frontFace = info->rasterizer_state.front_face == SDL_GPU_FRONTFACE_CLOCKWISE ? WGPUFrontFace_CW : WGPUFrontFace_CCW;
    pd.primitive.cullMode = info->rasterizer_state.cull_mode == SDL_GPU_CULLMODE_FRONT ? WGPUCullMode_Front :
                            info->rasterizer_state.cull_mode == SDL_GPU_CULLMODE_BACK  ? WGPUCullMode_Back :
                                                                                         WGPUCullMode_None;

    WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
    if (info->target_info.has_depth_stencil_target) {
        const SDL_GPUDepthStencilState *ds = &info->depth_stencil_state;
        depth.format = TextureFormat(info->target_info.depth_stencil_format);
        depth.depthWriteEnabled = ds->enable_depth_test && ds->enable_depth_write ? WGPUOptionalBool_True : WGPUOptionalBool_False;
        depth.depthCompare = ds->enable_depth_test ? CompareOp(ds->compare_op) : WGPUCompareFunction_Always;
        depth.stencilFront = StencilFace(&ds->front_stencil_state, ds->enable_stencil_test);
        depth.stencilBack = StencilFace(&ds->back_stencil_state, ds->enable_stencil_test);
        depth.stencilReadMask = ds->enable_stencil_test ? ds->compare_mask : 0;
        depth.stencilWriteMask = ds->enable_stencil_test ? ds->write_mask : 0;
        if (info->rasterizer_state.enable_depth_bias) {
            depth.depthBias = (int32_t)info->rasterizer_state.depth_bias_constant_factor;
            depth.depthBiasSlopeScale = info->rasterizer_state.depth_bias_slope_factor;
            depth.depthBiasClamp = info->rasterizer_state.depth_bias_clamp;
        }
        pd.depthStencil = &depth;
    }
    pd.multisample.count = info->multisample_state.sample_count == SDL_GPU_SAMPLECOUNT_4 ? 4 : 1;
    pd.multisample.alphaToCoverageEnabled = info->multisample_state.enable_alpha_to_coverage;
    if (info->multisample_state.enable_mask) {
        pd.multisample.mask = info->multisample_state.sample_mask;
    }

    p->pipeline = wgpuDeviceCreateRenderPipeline(r->device, &pd);
    wgpuPipelineLayoutRelease(layout);
    return (SDL_GPUGraphicsPipeline *)p;
}

static void WEBGPU_ReleaseGraphicsPipeline(SDL_GPURenderer *driverData, SDL_GPUGraphicsPipeline *pipeline)
{
    WebGPUGraphicsPipeline *p = (WebGPUGraphicsPipeline *)pipeline;
    wgpuRenderPipelineRelease(p->pipeline);
    SDL_free(p);
}

static SDL_GPUComputePipeline *WEBGPU_CreateComputePipeline(SDL_GPURenderer *driverData, const SDL_GPUComputePipelineCreateInfo *info)
{
    SDL_SetError("WebGPU: compute pipelines are not supported");
    return NULL;
}

static void WEBGPU_ReleaseComputePipeline(SDL_GPURenderer *driverData, SDL_GPUComputePipeline *pipeline)
{
}

// Resources

static SDL_GPUSampler *WEBGPU_CreateSampler(SDL_GPURenderer *driverData, const SDL_GPUSamplerCreateInfo *info)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sd.addressModeU = AddressMode(info->address_mode_u);
    sd.addressModeV = AddressMode(info->address_mode_v);
    sd.addressModeW = AddressMode(info->address_mode_w);
    sd.magFilter = info->mag_filter == SDL_GPU_FILTER_LINEAR ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
    sd.minFilter = info->min_filter == SDL_GPU_FILTER_LINEAR ? WGPUFilterMode_Linear : WGPUFilterMode_Nearest;
    sd.mipmapFilter = info->mipmap_mode == SDL_GPU_SAMPLERMIPMAPMODE_LINEAR ? WGPUMipmapFilterMode_Linear : WGPUMipmapFilterMode_Nearest;
    sd.lodMinClamp = info->min_lod;
    sd.lodMaxClamp = info->max_lod;
    if (info->enable_compare) {
        sd.compare = CompareOp(info->compare_op);
    }
    // (WebGPU filters anisotropically only with every filter linear)
    if (info->enable_anisotropy && sd.magFilter == WGPUFilterMode_Linear && sd.minFilter == WGPUFilterMode_Linear && sd.mipmapFilter == WGPUMipmapFilterMode_Linear) {
        sd.maxAnisotropy = (uint16_t)SDL_clamp(info->max_anisotropy, 1.0f, 16.0f);
    }
    WebGPUSampler *s = SDL_calloc(1, sizeof(WebGPUSampler));
    s->sampler = wgpuDeviceCreateSampler(r->device, &sd);
    s->id = ++r->last_id;
    return (SDL_GPUSampler *)s;
}

static void WEBGPU_ReleaseSampler(SDL_GPURenderer *driverData, SDL_GPUSampler *sampler)
{
    WebGPUSampler *s = (WebGPUSampler *)sampler;
    wgpuSamplerRelease(s->sampler);
    SDL_free(s);
}

static void DestroyTexture(WebGPURenderer *r, WGPUTexture texture)
{
    if (r->open_commands == 0) {
        wgpuTextureDestroy(texture);
        wgpuTextureRelease(texture);
        return;
    }
    if (r->released_texture_count == r->released_texture_capacity) {
        r->released_texture_capacity = SDL_max(r->released_texture_capacity * 2, 16);
        r->released_textures = SDL_realloc(r->released_textures, r->released_texture_capacity * sizeof(*r->released_textures));
    }
    r->released_textures[r->released_texture_count++] = texture;
}

static void DestroyBuffer(WebGPURenderer *r, WGPUBuffer buffer)
{
    if (r->open_commands == 0) {
        wgpuBufferDestroy(buffer);
        wgpuBufferRelease(buffer);
        return;
    }
    if (r->released_buffer_count == r->released_buffer_capacity) {
        r->released_buffer_capacity = SDL_max(r->released_buffer_capacity * 2, 16);
        r->released_buffers = SDL_realloc(r->released_buffers, r->released_buffer_capacity * sizeof(*r->released_buffers));
    }
    r->released_buffers[r->released_buffer_count++] = buffer;
}

// A command buffer has been submitted or cancelled.
static void CommandsClosed(WebGPURenderer *r)
{
    r->open_commands -= 1;
    if (r->open_commands > 0) {
        return;
    }
    for (Uint32 i = 0; i < r->released_texture_count; i += 1) {
        wgpuTextureDestroy(r->released_textures[i]);
        wgpuTextureRelease(r->released_textures[i]);
    }
    for (Uint32 i = 0; i < r->released_buffer_count; i += 1) {
        wgpuBufferDestroy(r->released_buffers[i]);
        wgpuBufferRelease(r->released_buffers[i]);
    }
    r->released_texture_count = r->released_buffer_count = 0;
}

static WGPUTextureViewDimension ViewDimension(SDL_GPUTextureType type)
{
    switch (type) {
    case SDL_GPU_TEXTURETYPE_2D_ARRAY: return WGPUTextureViewDimension_2DArray;
    case SDL_GPU_TEXTURETYPE_3D: return WGPUTextureViewDimension_3D;
    case SDL_GPU_TEXTURETYPE_CUBE: return WGPUTextureViewDimension_Cube;
    case SDL_GPU_TEXTURETYPE_CUBE_ARRAY: return WGPUTextureViewDimension_CubeArray;
    default: return WGPUTextureViewDimension_2D;
    }
}

static SDL_GPUTexture *WEBGPU_CreateTexture(SDL_GPURenderer *driverData, const SDL_GPUTextureCreateInfo *info)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.format = TextureFormat(info->format);
    td.dimension = info->type == SDL_GPU_TEXTURETYPE_3D ? WGPUTextureDimension_3D : WGPUTextureDimension_2D;
    td.size.width = info->width;
    td.size.height = info->height;
    td.size.depthOrArrayLayers = info->layer_count_or_depth;
    td.mipLevelCount = info->num_levels;
    td.sampleCount = info->sample_count == SDL_GPU_SAMPLECOUNT_4 ? 4 : 1;
    td.usage = WGPUTextureUsage_CopyDst | WGPUTextureUsage_CopySrc;
    if (info->usage & (SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_GRAPHICS_STORAGE_READ)) {
        td.usage |= WGPUTextureUsage_TextureBinding;
    }
    if (info->usage & (SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
        td.usage |= WGPUTextureUsage_RenderAttachment;
    }
    WebGPUTexture *t = SDL_calloc(1, sizeof(WebGPUTexture));
    t->common.info = *info;
    t->format = td.format;
    t->texture = wgpuDeviceCreateTexture(r->device, &td);
    if (td.usage & WGPUTextureUsage_TextureBinding) {
        WGPUTextureViewDescriptor vd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
        vd.dimension = ViewDimension(info->type);
        if (IsDepthFormat(info->format)) {
            vd.aspect = WGPUTextureAspect_DepthOnly;
        }
        t->view = wgpuTextureCreateView(t->texture, &vd);
        t->view_id = ++r->last_id;
    }
    return (SDL_GPUTexture *)t;
}

static void WEBGPU_ReleaseTexture(SDL_GPURenderer *driverData, SDL_GPUTexture *texture)
{
    WebGPUTexture *t = (WebGPUTexture *)texture;
    if (t->view) {
        wgpuTextureViewRelease(t->view);
    }
    DestroyTexture((WebGPURenderer *)driverData, t->texture);
    SDL_free(t);
}

static SDL_GPUBuffer *WEBGPU_CreateBuffer(SDL_GPURenderer *driverData, SDL_GPUBufferUsageFlags usage, Uint32 size, const char *debugName)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = AlignUp(size, 4);
    bd.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_CopySrc;
    if (usage & SDL_GPU_BUFFERUSAGE_VERTEX) {
        bd.usage |= WGPUBufferUsage_Vertex;
    }
    if (usage & SDL_GPU_BUFFERUSAGE_INDEX) {
        bd.usage |= WGPUBufferUsage_Index;
    }
    if (usage & SDL_GPU_BUFFERUSAGE_INDIRECT) {
        bd.usage |= WGPUBufferUsage_Indirect;
    }
    if (usage & (SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE)) {
        bd.usage |= WGPUBufferUsage_Storage;
    }
    bd.label = View(debugName);
    WebGPUBuffer *b = SDL_calloc(1, sizeof(WebGPUBuffer));
    b->buffer = wgpuDeviceCreateBuffer(r->device, &bd);
    b->size = size;
    return (SDL_GPUBuffer *)b;
}

static void WEBGPU_ReleaseBuffer(SDL_GPURenderer *driverData, SDL_GPUBuffer *buffer)
{
    WebGPUBuffer *b = (WebGPUBuffer *)buffer;
    DestroyBuffer((WebGPURenderer *)driverData, b->buffer);
    SDL_free(b);
}

// Transfer buffers live in wasm memory: uploads copy them into a staging buffer as they are recorded,
// downloads copy into them when they are mapped.

static SDL_GPUTransferBuffer *WEBGPU_CreateTransferBuffer(SDL_GPURenderer *driverData, SDL_GPUTransferBufferUsage usage, Uint32 size, const char *debugName)
{
    WebGPUTransferBuffer *t = SDL_calloc(1, sizeof(WebGPUTransferBuffer));
    t->data = SDL_calloc(1, size);
    t->size = size;
    return (SDL_GPUTransferBuffer *)t;
}

static void FinishReadbacks(WebGPURenderer *r, WebGPUTransferBuffer *t);

static void WEBGPU_ReleaseTransferBuffer(SDL_GPURenderer *driverData, SDL_GPUTransferBuffer *transferBuffer)
{
    WebGPUTransferBuffer *t = (WebGPUTransferBuffer *)transferBuffer;
    for (Uint32 i = 0; i < t->readback_count; i += 1) {
        wgpuBufferRelease(t->readbacks[i].buffer);
    }
    SDL_free(t->readbacks);
    SDL_free(t->data);
    SDL_free(t);
}

static void *WEBGPU_MapTransferBuffer(SDL_GPURenderer *driverData, SDL_GPUTransferBuffer *transferBuffer, bool cycle)
{
    WebGPUTransferBuffer *t = (WebGPUTransferBuffer *)transferBuffer;
    FinishReadbacks((WebGPURenderer *)driverData, t);
    return t->data;
}

static void WEBGPU_UnmapTransferBuffer(SDL_GPURenderer *driverData, SDL_GPUTransferBuffer *transferBuffer)
{
}

static void WEBGPU_SetBufferName(SDL_GPURenderer *driverData, SDL_GPUBuffer *buffer, const char *text)
{
}

static void WEBGPU_SetTextureName(SDL_GPURenderer *driverData, SDL_GPUTexture *texture, const char *text)
{
}

static void WEBGPU_InsertDebugLabel(SDL_GPUCommandBuffer *commandBuffer, const char *text)
{
}

static void WEBGPU_PushDebugGroup(SDL_GPUCommandBuffer *commandBuffer, const char *name)
{
}

static void WEBGPU_PopDebugGroup(SDL_GPUCommandBuffer *commandBuffer)
{
}

// Render passes

static WGPUTextureView TargetView(WebGPUTexture *t, Uint32 mip, Uint32 layer)
{
    WGPUTextureViewDescriptor vd = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    vd.dimension = WGPUTextureViewDimension_2D;
    vd.baseMipLevel = mip;
    vd.mipLevelCount = 1;
    vd.baseArrayLayer = t->common.info.type == SDL_GPU_TEXTURETYPE_3D ? 0 : layer;
    vd.arrayLayerCount = 1;
    return wgpuTextureCreateView(t->texture, &vd);
}

static void WEBGPU_BeginRenderPass(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUColorTargetInfo *colorTargetInfos, Uint32 numColorTargets, const SDL_GPUDepthStencilTargetInfo *depthStencilTargetInfo)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WGPURenderPassColorAttachment colors[MAX_COLOR_TARGET_BINDINGS];
    WGPUTextureView views[MAX_COLOR_TARGET_BINDINGS * 2 + 1];
    Uint32 view_count = 0;
    for (Uint32 i = 0; i < numColorTargets; i += 1) {
        const SDL_GPUColorTargetInfo *c = &colorTargetInfos[i];
        WebGPUTexture *t = (WebGPUTexture *)c->texture;
        WGPURenderPassColorAttachment a = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        a.view = views[view_count++] = TargetView(t, c->mip_level, c->layer_or_depth_plane);
        if (t->common.info.type == SDL_GPU_TEXTURETYPE_3D) {
            a.depthSlice = c->layer_or_depth_plane;
        }
        a.loadOp = c->load_op == SDL_GPU_LOADOP_LOAD ? WGPULoadOp_Load : WGPULoadOp_Clear;
        a.storeOp = c->store_op == SDL_GPU_STOREOP_DONT_CARE ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
        a.clearValue.r = c->clear_color.r;
        a.clearValue.g = c->clear_color.g;
        a.clearValue.b = c->clear_color.b;
        a.clearValue.a = c->clear_color.a;
        if ((c->store_op == SDL_GPU_STOREOP_RESOLVE || c->store_op == SDL_GPU_STOREOP_RESOLVE_AND_STORE) && c->resolve_texture) {
            a.resolveTarget = views[view_count++] = TargetView((WebGPUTexture *)c->resolve_texture, c->resolve_mip_level, c->resolve_layer);
            a.storeOp = c->store_op == SDL_GPU_STOREOP_RESOLVE ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
        }
        colors[i] = a;
    }
    WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    WGPURenderPassDescriptor rd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rd.colorAttachmentCount = numColorTargets;
    rd.colorAttachments = colors;
    if (depthStencilTargetInfo) {
        const SDL_GPUDepthStencilTargetInfo *d = depthStencilTargetInfo;
        WebGPUTexture *t = (WebGPUTexture *)d->texture;
        depth.view = views[view_count++] = TargetView(t, 0, 0);
        depth.depthLoadOp = d->load_op == SDL_GPU_LOADOP_LOAD ? WGPULoadOp_Load : WGPULoadOp_Clear;
        depth.depthStoreOp = d->store_op == SDL_GPU_STOREOP_STORE ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
        depth.depthClearValue = d->clear_depth;
        if (IsStencilFormat(t->common.info.format)) {
            depth.stencilLoadOp = d->stencil_load_op == SDL_GPU_LOADOP_LOAD ? WGPULoadOp_Load : WGPULoadOp_Clear;
            depth.stencilStoreOp = d->stencil_store_op == SDL_GPU_STOREOP_STORE ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
            depth.stencilClearValue = d->clear_stencil;
        }
        rd.depthStencilAttachment = &depth;
    }
    cmd->pass = wgpuCommandEncoderBeginRenderPass(cmd->encoder, &rd);
    for (Uint32 i = 0; i < view_count; i += 1) {
        wgpuTextureViewRelease(views[i]);
    }
    cmd->pipeline = NULL;
    cmd->uniforms_dirty[0] = cmd->uniforms_dirty[1] = true;
    cmd->samplers_dirty[0] = cmd->samplers_dirty[1] = true;
    SDL_zeroa(cmd->set_groups);
    SDL_zeroa(cmd->set_vertices);
    SDL_zero(cmd->set_indices);
}

static void WEBGPU_EndRenderPass(SDL_GPUCommandBuffer *commandBuffer)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    wgpuRenderPassEncoderEnd(cmd->pass);
    wgpuRenderPassEncoderRelease(cmd->pass);
    cmd->pass = NULL;
}

static void WEBGPU_BindGraphicsPipeline(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUGraphicsPipeline *graphicsPipeline)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    if (cmd->pipeline == (WebGPUGraphicsPipeline *)graphicsPipeline) {
        return;
    }
    cmd->pipeline = (WebGPUGraphicsPipeline *)graphicsPipeline;
    wgpuRenderPassEncoderSetPipeline(cmd->pass, cmd->pipeline->pipeline);
    cmd->samplers_dirty[0] = cmd->samplers_dirty[1] = true; // (its layouts may be others; the uniforms' are always the same)
}

static void WEBGPU_SetViewport(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUViewport *v)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    wgpuRenderPassEncoderSetViewport(cmd->pass, v->x, v->y, v->w, v->h, v->min_depth, v->max_depth);
}

static void WEBGPU_SetScissor(SDL_GPUCommandBuffer *commandBuffer, const SDL_Rect *s)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    wgpuRenderPassEncoderSetScissorRect(cmd->pass, (Uint32)s->x, (Uint32)s->y, (Uint32)s->w, (Uint32)s->h);
}

static void WEBGPU_SetBlendConstants(SDL_GPUCommandBuffer *commandBuffer, SDL_FColor c)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WGPUColor color = { c.r, c.g, c.b, c.a };
    wgpuRenderPassEncoderSetBlendConstant(cmd->pass, &color);
}

static void WEBGPU_SetStencilReference(SDL_GPUCommandBuffer *commandBuffer, Uint8 reference)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    wgpuRenderPassEncoderSetStencilReference(cmd->pass, reference);
}

static void WEBGPU_BindVertexBuffers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, const SDL_GPUBufferBinding *bindings, Uint32 numBindings)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    for (Uint32 i = 0; i < numBindings; i += 1) {
        WebGPUBuffer *b = (WebGPUBuffer *)bindings[i].buffer;
        const Uint32 slot = firstSlot + i;
        if (cmd->set_vertices[slot].buffer == b->buffer && cmd->set_vertices[slot].offset == bindings[i].offset) {
            continue;
        }
        cmd->set_vertices[slot].buffer = b->buffer;
        cmd->set_vertices[slot].offset = bindings[i].offset;
        wgpuRenderPassEncoderSetVertexBuffer(cmd->pass, slot, b->buffer, bindings[i].offset, WGPU_WHOLE_SIZE);
    }
}

static void WEBGPU_BindIndexBuffer(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUBufferBinding *binding, SDL_GPUIndexElementSize indexElementSize)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WebGPUBuffer *b = (WebGPUBuffer *)binding->buffer;
    if (cmd->set_indices.buffer == b->buffer && cmd->set_indices.offset == binding->offset && cmd->set_index_size == indexElementSize) {
        return;
    }
    cmd->set_indices.buffer = b->buffer;
    cmd->set_indices.offset = binding->offset;
    cmd->set_index_size = indexElementSize;
    wgpuRenderPassEncoderSetIndexBuffer(cmd->pass, b->buffer, indexElementSize == SDL_GPU_INDEXELEMENTSIZE_16BIT ? WGPUIndexFormat_Uint16 : WGPUIndexFormat_Uint32,
                                        binding->offset, WGPU_WHOLE_SIZE);
}

static void BindSamplers(WebGPUCommandBuffer *cmd, int stage, Uint32 firstSlot, const SDL_GPUTextureSamplerBinding *bindings, Uint32 numBindings)
{
    for (Uint32 i = 0; i < numBindings; i += 1) {
        cmd->samplers[stage][firstSlot + i] = bindings[i];
    }
    cmd->samplers_dirty[stage] = true;
}

static void WEBGPU_BindVertexSamplers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, const SDL_GPUTextureSamplerBinding *bindings, Uint32 numBindings)
{
    BindSamplers((WebGPUCommandBuffer *)commandBuffer, 0, firstSlot, bindings, numBindings);
}

static void WEBGPU_BindFragmentSamplers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, const SDL_GPUTextureSamplerBinding *bindings, Uint32 numBindings)
{
    BindSamplers((WebGPUCommandBuffer *)commandBuffer, 1, firstSlot, bindings, numBindings);
}

static void WEBGPU_BindVertexStorageTextures(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, SDL_GPUTexture *const *storageTextures, Uint32 numBindings)
{
    SDL_SetError("WebGPU: storage textures are not supported");
}

static void WEBGPU_BindVertexStorageBuffers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, SDL_GPUBuffer *const *storageBuffers, Uint32 numBindings)
{
    SDL_SetError("WebGPU: storage buffers are not supported");
}

static void WEBGPU_BindFragmentStorageTextures(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, SDL_GPUTexture *const *storageTextures, Uint32 numBindings)
{
    SDL_SetError("WebGPU: storage textures are not supported");
}

static void WEBGPU_BindFragmentStorageBuffers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, SDL_GPUBuffer *const *storageBuffers, Uint32 numBindings)
{
    SDL_SetError("WebGPU: storage buffers are not supported");
}

static void WEBGPU_PushVertexUniformData(SDL_GPUCommandBuffer *commandBuffer, Uint32 slotIndex, const void *data, Uint32 length)
{
    PushUniform((WebGPUCommandBuffer *)commandBuffer, 0, slotIndex, data, length);
}

static void WEBGPU_PushFragmentUniformData(SDL_GPUCommandBuffer *commandBuffer, Uint32 slotIndex, const void *data, Uint32 length)
{
    PushUniform((WebGPUCommandBuffer *)commandBuffer, 1, slotIndex, data, length);
}

// The stage's textures and samplers as a bind group: one kept from before, or a new one.
static WGPUBindGroup TextureGroupOf(WebGPUCommandBuffer *cmd, int stage)
{
    WebGPURenderer *r = cmd->renderer;
    WebGPUGraphicsPipeline *p = cmd->pipeline;
    Uint32 key[1 + MAX_TEXTURE_SAMPLERS_PER_STAGE * 2], length = 0, hash = 2166136261u;
    key[length++] = p->texture_layouts[stage]->id;
    for (Uint32 i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i += 1) {
        const SDL_GPUTextureSamplerBinding *b = &cmd->samplers[stage][i];
        if (p->textures[stage][i].used) {
            key[length++] = ((WebGPUTexture *)b->texture)->view_id;
        }
        if (p->samplers[stage][i]) {
            key[length++] = ((WebGPUSampler *)b->sampler)->id;
        }
    }
    for (Uint32 i = 0; i < length; i += 1) {
        hash = (hash ^ key[i]) * 16777619u;
    }
    TextureGroup **bucket = &r->texture_groups[(hash ^ (hash >> 15)) & (TEXTURE_GROUP_BUCKETS - 1)];
    for (TextureGroup *g = *bucket; g; g = g->next) {
        if (g->key_length == length && SDL_memcmp(g->key, key, length * sizeof(Uint32)) == 0) {
            g->last_used = r->submissions;
            return g->group;
        }
    }

    WGPUBindGroupEntry entries[MAX_TEXTURE_SAMPLERS_PER_STAGE * 2];
    Uint32 count = 0;
    for (Uint32 i = 0; i < MAX_TEXTURE_SAMPLERS_PER_STAGE; i += 1) {
        const SDL_GPUTextureSamplerBinding *b = &cmd->samplers[stage][i];
        if (p->textures[stage][i].used) {
            WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
            e.binding = i;
            e.textureView = ((WebGPUTexture *)b->texture)->view;
            entries[count++] = e;
        }
        if (p->samplers[stage][i]) {
            WGPUBindGroupEntry e = WGPU_BIND_GROUP_ENTRY_INIT;
            e.binding = SAMPLER_BINDING_BASE + i;
            e.sampler = ((WebGPUSampler *)b->sampler)->sampler;
            entries[count++] = e;
        }
    }
    WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    gd.layout = p->texture_layouts[stage]->layout;
    gd.entryCount = count;
    gd.entries = entries;
    TextureGroup *g = SDL_calloc(1, sizeof(TextureGroup));
    g->group = wgpuDeviceCreateBindGroup(r->device, &gd);
    g->last_used = r->submissions;
    g->key_length = length;
    SDL_memcpy(g->key, key, length * sizeof(Uint32));
    g->next = *bucket;
    *bucket = g;
    return g->group;
}

// Lets go of the groups not used in the last `kept` submissions. (Not while commands are recorded: a pass may have one set.)
static void ReleaseTextureGroups(WebGPURenderer *r, Uint32 kept)
{
    for (Uint32 i = 0; i < TEXTURE_GROUP_BUCKETS; i += 1) {
        for (TextureGroup **at = &r->texture_groups[i]; *at;) {
            TextureGroup *g = *at;
            if (r->submissions - g->last_used >= kept) {
                *at = g->next;
                wgpuBindGroupRelease(g->group);
                SDL_free(g);
            } else {
                at = &g->next;
            }
        }
    }
}

static void FlushBindings(WebGPUCommandBuffer *cmd)
{
    for (int stage = 0; stage < 2; stage += 1) {
        if (cmd->samplers_dirty[stage]) {
            WGPUBindGroup group = TextureGroupOf(cmd, stage);
            if (group != cmd->set_groups[stage]) {
                wgpuRenderPassEncoderSetBindGroup(cmd->pass, TEXTURE_GROUP(stage), group, 0, NULL);
                cmd->set_groups[stage] = group;
            }
            cmd->samplers_dirty[stage] = false;
        }
        if (cmd->uniforms_dirty[stage]) {
            wgpuRenderPassEncoderSetBindGroup(cmd->pass, UNIFORM_GROUP(stage), CurrentBlock(cmd)->groups[stage], MAX_UNIFORM_BUFFERS_PER_STAGE, cmd->uniform_offsets[stage]);
            cmd->uniforms_dirty[stage] = false;
        }
    }
}

static void WEBGPU_DrawIndexedPrimitives(SDL_GPUCommandBuffer *commandBuffer, Uint32 numIndices, Uint32 numInstances, Uint32 firstIndex, Sint32 vertexOffset, Uint32 firstInstance)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    FlushBindings(cmd);
    wgpuRenderPassEncoderDrawIndexed(cmd->pass, numIndices, numInstances, firstIndex, vertexOffset, firstInstance);
}

static void WEBGPU_DrawPrimitives(SDL_GPUCommandBuffer *commandBuffer, Uint32 numVertices, Uint32 numInstances, Uint32 firstVertex, Uint32 firstInstance)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    FlushBindings(cmd);
    wgpuRenderPassEncoderDraw(cmd->pass, numVertices, numInstances, firstVertex, firstInstance);
}

static void WEBGPU_DrawPrimitivesIndirect(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUBuffer *buffer, Uint32 offset, Uint32 drawCount)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    FlushBindings(cmd);
    for (Uint32 i = 0; i < drawCount; i += 1) {
        wgpuRenderPassEncoderDrawIndirect(cmd->pass, ((WebGPUBuffer *)buffer)->buffer, offset + i * sizeof(SDL_GPUIndirectDrawCommand));
    }
}

static void WEBGPU_DrawIndexedPrimitivesIndirect(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUBuffer *buffer, Uint32 offset, Uint32 drawCount)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    FlushBindings(cmd);
    for (Uint32 i = 0; i < drawCount; i += 1) {
        wgpuRenderPassEncoderDrawIndexedIndirect(cmd->pass, ((WebGPUBuffer *)buffer)->buffer, offset + i * sizeof(SDL_GPUIndexedIndirectDrawCommand));
    }
}

// Compute passes (not used by the engine)

static void WEBGPU_BeginComputePass(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUStorageTextureReadWriteBinding *storageTextureBindings, Uint32 numStorageTextureBindings,
                                    const SDL_GPUStorageBufferReadWriteBinding *storageBufferBindings, Uint32 numStorageBufferBindings)
{
    SDL_SetError("WebGPU: compute passes are not supported");
}

static void WEBGPU_BindComputePipeline(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUComputePipeline *computePipeline)
{
}

static void WEBGPU_BindComputeSamplers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, const SDL_GPUTextureSamplerBinding *textureSamplerBindings, Uint32 numBindings)
{
}

static void WEBGPU_BindComputeStorageTextures(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, SDL_GPUTexture *const *storageTextures, Uint32 numBindings)
{
}

static void WEBGPU_BindComputeStorageBuffers(SDL_GPUCommandBuffer *commandBuffer, Uint32 firstSlot, SDL_GPUBuffer *const *storageBuffers, Uint32 numBindings)
{
}

static void WEBGPU_PushComputeUniformData(SDL_GPUCommandBuffer *commandBuffer, Uint32 slotIndex, const void *data, Uint32 length)
{
}

static void WEBGPU_DispatchCompute(SDL_GPUCommandBuffer *commandBuffer, Uint32 groupcountX, Uint32 groupcountY, Uint32 groupcountZ)
{
}

static void WEBGPU_DispatchComputeIndirect(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUBuffer *buffer, Uint32 offset)
{
}

static void WEBGPU_EndComputePass(SDL_GPUCommandBuffer *commandBuffer)
{
}

// Copy passes

static void WEBGPU_BeginCopyPass(SDL_GPUCommandBuffer *commandBuffer)
{
}

static void WEBGPU_EndCopyPass(SDL_GPUCommandBuffer *commandBuffer)
{
}

static WGPUBuffer StagingBuffer(WebGPURenderer *r, Uint32 size, Uint8 **mapped)
{
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = AlignUp(size, 4);
    bd.usage = WGPUBufferUsage_CopySrc;
    bd.mappedAtCreation = true;
    WGPUBuffer b = wgpuDeviceCreateBuffer(r->device, &bd);
    *mapped = wgpuBufferGetMappedRange(b, 0, bd.size);
    return b;
}

// Texel blocks of a copy: block columns and rows of the region, bytes of a block row.
typedef struct CopyShape
{
    Uint32 columns, rows, row_bytes;
} CopyShape;

static CopyShape Shape(SDL_GPUTextureFormat format, Uint32 w, Uint32 h)
{
    const Uint32 bw = (Uint32)Texture_GetBlockWidth(format), bh = (Uint32)Texture_GetBlockHeight(format);
    CopyShape s;
    s.columns = (w + bw - 1) / bw;
    s.rows = (h + bh - 1) / bh;
    s.row_bytes = s.columns * SDL_GPUTextureFormatTexelBlockSize(format);
    return s;
}

static WGPUTexelCopyTextureInfo TextureLocation(const SDL_GPUTextureRegion *region)
{
    WebGPUTexture *t = (WebGPUTexture *)region->texture;
    WGPUTexelCopyTextureInfo info = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    info.texture = t->texture;
    info.mipLevel = region->mip_level;
    info.origin.x = region->x;
    info.origin.y = region->y;
    info.origin.z = t->common.info.type == SDL_GPU_TEXTURETYPE_3D ? region->z : region->layer;
    if (IsDepthFormat(t->common.info.format)) {
        info.aspect = WGPUTextureAspect_DepthOnly;
    }
    return info;
}

static WGPUExtent3D BlockExtent(SDL_GPUTextureFormat format, const SDL_GPUTextureRegion *region)
{
    const Uint32 bw = (Uint32)Texture_GetBlockWidth(format), bh = (Uint32)Texture_GetBlockHeight(format);
    WGPUExtent3D e = { AlignUp(region->w, bw), AlignUp(region->h, bh), region->d ? region->d : 1 };
    return e;
}

static void WEBGPU_UploadToTexture(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUTextureTransferInfo *source, const SDL_GPUTextureRegion *destination, bool cycle)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WebGPUTransferBuffer *tb = (WebGPUTransferBuffer *)source->transfer_buffer;
    const SDL_GPUTextureFormat format = ((WebGPUTexture *)destination->texture)->common.info.format;
    const CopyShape region = Shape(format, destination->w, destination->h);
    const CopyShape src = Shape(format, source->pixels_per_row ? source->pixels_per_row : destination->w, source->rows_per_layer ? source->rows_per_layer : destination->h);
    const Uint32 depth = destination->d ? destination->d : 1;
    const Uint32 pitch = AlignUp(region.row_bytes, COPY_ROW_ALIGNMENT);

    Uint8 *mapped;
    WGPUBuffer staging = StagingBuffer(cmd->renderer, pitch * region.rows * depth, &mapped);
    for (Uint32 z = 0; z < depth; z += 1) {
        for (Uint32 y = 0; y < region.rows; y += 1) {
            SDL_memcpy(mapped + (z * region.rows + y) * pitch, tb->data + source->offset + (z * src.rows + y) * src.row_bytes, region.row_bytes);
        }
    }
    wgpuBufferUnmap(staging);

    WGPUTexelCopyBufferInfo from = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    from.buffer = staging;
    from.layout.bytesPerRow = pitch;
    from.layout.rowsPerImage = region.rows;
    const WGPUTexelCopyTextureInfo to = TextureLocation(destination);
    const WGPUExtent3D extent = BlockExtent(format, destination);
    wgpuCommandEncoderCopyBufferToTexture(cmd->encoder, &from, &to, &extent);
    // (destroyed once the commands are sent, not left for the page's garbage collection: its memory is the graphics
    // process's, which the collector does not see, so it piled up there between collections)
    DestroyBuffer(cmd->renderer, staging);
}

static void WEBGPU_UploadToBuffer(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUTransferBufferLocation *source, const SDL_GPUBufferRegion *destination, bool cycle)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WebGPUTransferBuffer *tb = (WebGPUTransferBuffer *)source->transfer_buffer;
    Uint8 *mapped;
    WGPUBuffer staging = StagingBuffer(cmd->renderer, destination->size, &mapped);
    SDL_memcpy(mapped, tb->data + source->offset, destination->size);
    wgpuBufferUnmap(staging);
    wgpuCommandEncoderCopyBufferToBuffer(cmd->encoder, staging, 0, ((WebGPUBuffer *)destination->buffer)->buffer, destination->offset, AlignUp(destination->size, 4));
    DestroyBuffer(cmd->renderer, staging); // (as the texture's above)
}

static void WEBGPU_CopyTextureToTexture(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUTextureLocation *source, const SDL_GPUTextureLocation *destination, Uint32 w, Uint32 h, Uint32 d, bool cycle)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    SDL_GPUTextureRegion from = { source->texture, source->mip_level, source->layer, source->x, source->y, source->z, w, h, d };
    SDL_GPUTextureRegion to = { destination->texture, destination->mip_level, destination->layer, destination->x, destination->y, destination->z, w, h, d };
    const WGPUTexelCopyTextureInfo src = TextureLocation(&from), dst = TextureLocation(&to);
    const WGPUExtent3D extent = BlockExtent(((WebGPUTexture *)source->texture)->common.info.format, &from);
    wgpuCommandEncoderCopyTextureToTexture(cmd->encoder, &src, &dst, &extent);
}

static void WEBGPU_CopyBufferToBuffer(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUBufferLocation *source, const SDL_GPUBufferLocation *destination, Uint32 size, bool cycle)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    wgpuCommandEncoderCopyBufferToBuffer(cmd->encoder, ((WebGPUBuffer *)source->buffer)->buffer, source->offset, ((WebGPUBuffer *)destination->buffer)->buffer, destination->offset, size);
}

static void WEBGPU_Blit(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUBlitInfo *info);

// Each size is drawn from the one before into a texture of its own and copied to its place: WebGPU does not let a pass
// sample the texture it draws into.
static void WEBGPU_GenerateMipmaps(SDL_GPUCommandBuffer *commandBuffer, SDL_GPUTexture *texture)
{
    SDL_GPUDevice *device = ((WebGPUCommandBuffer *)commandBuffer)->renderer->sdl_device;
    const SDL_GPUTextureCreateInfo info = ((WebGPUTexture *)texture)->common.info;
    const Uint32 layers = info.type == SDL_GPU_TEXTURETYPE_3D ? 1 : info.layer_count_or_depth;
    for (Uint32 level = 1; level < info.num_levels; level += 1) {
        SDL_GPUTextureCreateInfo ci;
        SDL_zero(ci);
        ci.type = SDL_GPU_TEXTURETYPE_2D;
        ci.format = info.format;
        ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        ci.width = SDL_max(info.width >> level, 1);
        ci.height = SDL_max(info.height >> level, 1);
        ci.layer_count_or_depth = ci.num_levels = 1;
        SDL_GPUTexture *half = SDL_CreateGPUTexture(device, &ci);
        if (!half) {
            return;
        }
        for (Uint32 layer = 0; layer < layers; layer += 1) {
            SDL_GPUBlitInfo blit;
            SDL_zero(blit);
            blit.source.texture = texture;
            blit.source.mip_level = level - 1;
            blit.source.layer_or_depth_plane = layer;
            blit.source.w = SDL_max(info.width >> (level - 1), 1);
            blit.source.h = SDL_max(info.height >> (level - 1), 1);
            blit.destination.texture = half;
            blit.destination.w = ci.width;
            blit.destination.h = ci.height;
            blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
            blit.filter = SDL_GPU_FILTER_LINEAR;
            WEBGPU_Blit(commandBuffer, &blit);

            WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT, to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
            from.texture = ((WebGPUTexture *)half)->texture;
            to.texture = ((WebGPUTexture *)texture)->texture;
            to.mipLevel = level;
            to.origin.z = layer;
            const WGPUExtent3D extent = { ci.width, ci.height, 1 };
            wgpuCommandEncoderCopyTextureToTexture(((WebGPUCommandBuffer *)commandBuffer)->encoder, &from, &to, &extent);
        }
        SDL_ReleaseGPUTexture(device, half);
    }
}

static void AddReadback(WebGPUTransferBuffer *tb, Readback rb)
{
    tb->readbacks = SDL_realloc(tb->readbacks, sizeof(Readback) * (tb->readback_count + 1));
    tb->readbacks[tb->readback_count++] = rb;
}

static WGPUBuffer ReadbackBuffer(WebGPURenderer *r, Uint32 size)
{
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.size = AlignUp(size, 4);
    bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    return wgpuDeviceCreateBuffer(r->device, &bd);
}

static void WEBGPU_DownloadFromTexture(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUTextureRegion *source, const SDL_GPUTextureTransferInfo *destination)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WebGPUTransferBuffer *tb = (WebGPUTransferBuffer *)destination->transfer_buffer;
    const SDL_GPUTextureFormat format = ((WebGPUTexture *)source->texture)->common.info.format;
    const CopyShape region = Shape(format, source->w, source->h);
    const Uint32 depth = source->d ? source->d : 1;
    Readback rb;
    rb.offset = destination->offset;
    rb.row_bytes = Shape(format, destination->pixels_per_row ? destination->pixels_per_row : source->w, 1).row_bytes;
    rb.padded_bytes = AlignUp(region.row_bytes, COPY_ROW_ALIGNMENT);
    rb.rows = region.rows * depth;
    rb.buffer = ReadbackBuffer(cmd->renderer, rb.padded_bytes * rb.rows);

    const WGPUTexelCopyTextureInfo from = TextureLocation(source);
    WGPUTexelCopyBufferInfo to = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    to.buffer = rb.buffer;
    to.layout.bytesPerRow = rb.padded_bytes;
    to.layout.rowsPerImage = region.rows;
    const WGPUExtent3D extent = BlockExtent(format, source);
    wgpuCommandEncoderCopyTextureToBuffer(cmd->encoder, &from, &to, &extent);
    rb.row_bytes = SDL_min(rb.row_bytes, region.row_bytes);
    AddReadback(tb, rb);
}

static void WEBGPU_DownloadFromBuffer(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUBufferRegion *source, const SDL_GPUTransferBufferLocation *destination)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WebGPUTransferBuffer *tb = (WebGPUTransferBuffer *)destination->transfer_buffer;
    Readback rb;
    rb.offset = destination->offset;
    rb.row_bytes = rb.padded_bytes = AlignUp(source->size, 4);
    rb.rows = 1;
    rb.buffer = ReadbackBuffer(cmd->renderer, rb.padded_bytes);
    wgpuCommandEncoderCopyBufferToBuffer(cmd->encoder, ((WebGPUBuffer *)source->buffer)->buffer, source->offset, rb.buffer, 0, rb.padded_bytes);
    rb.row_bytes = source->size;
    AddReadback(tb, rb);
}

static void OnMapped(WGPUMapAsyncStatus status, WGPUStringView message, void *userdata1, void *userdata2)
{
    *(int *)userdata1 = status == WGPUMapAsyncStatus_Success ? 1 : -1;
}

// Waits for the readbacks recorded into the transfer buffer and copies them into its memory. Waiting
// needs JSPI (or Asyncify): the browser maps a buffer only after the page's code returns to it.
static void FinishReadbacks(WebGPURenderer *r, WebGPUTransferBuffer *t)
{
    for (Uint32 i = 0; i < t->readback_count; i += 1) {
        Readback *rb = &t->readbacks[i];
        const Uint32 size = rb->padded_bytes * rb->rows;
        int state = 0;
        WGPUBufferMapCallbackInfo ci = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        ci.mode = WGPUCallbackMode_WaitAnyOnly;
        ci.callback = OnMapped;
        ci.userdata1 = &state;
        WGPUFutureWaitInfo wait = WGPU_FUTURE_WAIT_INFO_INIT;
        wait.future = wgpuBufferMapAsync(rb->buffer, WGPUMapMode_Read, 0, AlignUp(size, 4), ci);
        if (!r->timed_wait || wgpuInstanceWaitAny(r->instance, 1, &wait, UINT64_MAX) != WGPUWaitStatus_Success || state != 1) {
            SDL_SetError("WebGPU: reading back from the GPU failed");
        } else {
            const Uint8 *src = wgpuBufferGetConstMappedRange(rb->buffer, 0, AlignUp(size, 4));
            for (Uint32 y = 0; y < rb->rows && rb->offset + y * rb->row_bytes + rb->row_bytes <= t->size; y += 1) {
                SDL_memcpy(t->data + rb->offset + y * rb->row_bytes, src + y * rb->padded_bytes, rb->row_bytes);
            }
            wgpuBufferUnmap(rb->buffer);
        }
        wgpuBufferRelease(rb->buffer);
    }
    t->readback_count = 0;
}

static void WEBGPU_Blit(SDL_GPUCommandBuffer *commandBuffer, const SDL_GPUBlitInfo *info)
{
    WebGPURenderer *r = ((WebGPUCommandBuffer *)commandBuffer)->renderer;
    SDL_GPU_BlitCommon(commandBuffer, info, r->blit_linear, r->blit_nearest, r->blit_vertex, r->blit_2d, r->blit_2d_array, r->blit_2d, r->blit_2d, r->blit_2d,
                       &r->blit_pipelines, &r->blit_pipeline_count, &r->blit_pipeline_capacity);
}

// Windows: the canvas SDL made for the window, drawn through a WebGPU canvas context. The browser
// shows what was drawn into the current texture once the page's code returns to it.

static WebGPUWindow *FindWindow(WebGPURenderer *r, SDL_Window *window)
{
    for (Uint32 i = 0; i < r->window_count; i += 1) {
        if (r->windows[i]->window == window) {
            return r->windows[i];
        }
    }
    return NULL;
}

static void ConfigureSurface(WebGPURenderer *r, WebGPUWindow *w)
{
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(w->window, &pw, &ph);
    w->width = (Uint32)SDL_max(pw, 1);
    w->height = (Uint32)SDL_max(ph, 1);
    WGPUSurfaceConfiguration sc = WGPU_SURFACE_CONFIGURATION_INIT;
    sc.device = r->device;
    sc.format = WGPUTextureFormat_BGRA8Unorm;
    sc.usage = WGPUTextureUsage_RenderAttachment;
    sc.width = w->width;
    sc.height = w->height;
    sc.alphaMode = WGPUCompositeAlphaMode_Opaque;
    sc.presentMode = WGPUPresentMode_Fifo;
    wgpuSurfaceConfigure(w->surface, &sc);
}

static bool WEBGPU_ClaimWindow(SDL_GPURenderer *driverData, SDL_Window *window)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    const char *canvas = SDL_GetStringProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_EMSCRIPTEN_CANVAS_ID_STRING, "#canvas");
    WGPUEmscriptenSurfaceSourceCanvasHTMLSelector selector = WGPU_EMSCRIPTEN_SURFACE_SOURCE_CANVAS_HTML_SELECTOR_INIT;
    selector.selector = View(canvas);
    WGPUSurfaceDescriptor sd = WGPU_SURFACE_DESCRIPTOR_INIT;
    sd.nextInChain = &selector.chain;

    WebGPUWindow *w = SDL_calloc(1, sizeof(WebGPUWindow));
    w->window = window;
    w->surface = wgpuInstanceCreateSurface(r->instance, &sd);
    if (!w->surface) {
        SDL_free(w);
        return SDL_SetError("WebGPU: no surface for canvas %s", canvas);
    }
    ConfigureSurface(r, w);
    w->texture.common.info.type = SDL_GPU_TEXTURETYPE_2D;
    w->texture.common.info.format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
    w->texture.common.info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    w->texture.common.info.layer_count_or_depth = 1;
    w->texture.common.info.num_levels = 1;
    w->texture.format = WGPUTextureFormat_BGRA8Unorm;
    r->windows = SDL_realloc(r->windows, sizeof(WebGPUWindow *) * (r->window_count + 1));
    r->windows[r->window_count++] = w;
    return true;
}

static void WEBGPU_ReleaseWindow(SDL_GPURenderer *driverData, SDL_Window *window)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    for (Uint32 i = 0; i < r->window_count; i += 1) {
        WebGPUWindow *w = r->windows[i];
        if (w->window == window) {
            wgpuSurfaceUnconfigure(w->surface);
            wgpuSurfaceRelease(w->surface);
            SDL_free(w);
            r->windows[i] = r->windows[--r->window_count];
            return;
        }
    }
}

static bool WEBGPU_SupportsSwapchainComposition(SDL_GPURenderer *driverData, SDL_Window *window, SDL_GPUSwapchainComposition composition)
{
    return composition == SDL_GPU_SWAPCHAINCOMPOSITION_SDR;
}

static bool WEBGPU_SupportsPresentMode(SDL_GPURenderer *driverData, SDL_Window *window, SDL_GPUPresentMode mode)
{
    return mode == SDL_GPU_PRESENTMODE_VSYNC;
}

static bool WEBGPU_SetSwapchainParameters(SDL_GPURenderer *driverData, SDL_Window *window, SDL_GPUSwapchainComposition composition, SDL_GPUPresentMode mode)
{
    return composition == SDL_GPU_SWAPCHAINCOMPOSITION_SDR && mode == SDL_GPU_PRESENTMODE_VSYNC;
}

static bool WEBGPU_SetAllowedFramesInFlight(SDL_GPURenderer *driverData, Uint32 allowedFramesInFlight)
{
    return true;
}

static SDL_GPUTextureFormat WEBGPU_GetSwapchainTextureFormat(SDL_GPURenderer *driverData, SDL_Window *window)
{
    return SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM;
}

static bool WEBGPU_AcquireSwapchainTexture(SDL_GPUCommandBuffer *commandBuffer, SDL_Window *window, SDL_GPUTexture **swapchainTexture, Uint32 *width, Uint32 *height)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WebGPURenderer *r = cmd->renderer;
    WebGPUWindow *w = FindWindow(r, window);
    *swapchainTexture = NULL;
    if (!w) {
        return SDL_SetError("WebGPU: the window is not claimed");
    }
    int pw = 0, ph = 0;
    SDL_GetWindowSizeInPixels(window, &pw, &ph);
    if ((Uint32)pw != w->width || (Uint32)ph != w->height) {
        ConfigureSurface(r, w);
    }
    WGPUSurfaceTexture st = WGPU_SURFACE_TEXTURE_INIT;
    wgpuSurfaceGetCurrentTexture(w->surface, &st);
    if (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal && st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
        return true; // (no texture this frame: not an error)
    }
    cmd->swapchain_texture = st.texture;
    w->texture.texture = st.texture;
    w->texture.common.info.width = w->width;
    w->texture.common.info.height = w->height;
    *swapchainTexture = (SDL_GPUTexture *)&w->texture;
    if (width) {
        *width = w->width;
    }
    if (height) {
        *height = w->height;
    }
    return true;
}

static bool WEBGPU_WaitAndAcquireSwapchainTexture(SDL_GPUCommandBuffer *commandBuffer, SDL_Window *window, SDL_GPUTexture **swapchainTexture, Uint32 *width, Uint32 *height)
{
    return WEBGPU_AcquireSwapchainTexture(commandBuffer, window, swapchainTexture, width, height);
}

static bool WEBGPU_WaitForSwapchain(SDL_GPURenderer *driverData, SDL_Window *window)
{
    return true;
}

// Command buffers

static SDL_GPUCommandBuffer *WEBGPU_AcquireCommandBuffer(SDL_GPURenderer *driverData)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    WebGPUCommandBuffer *cmd = SDL_calloc(1, sizeof(WebGPUCommandBuffer));
    cmd->renderer = r;
    WGPUCommandEncoderDescriptor ed = WGPU_COMMAND_ENCODER_DESCRIPTOR_INIT;
    cmd->encoder = wgpuDeviceCreateCommandEncoder(r->device, &ed);
    r->open_commands += 1;
    return (SDL_GPUCommandBuffer *)cmd;
}

static void FreeCommandBuffer(WebGPUCommandBuffer *cmd)
{
    ReturnUniformBlocks(cmd);
    if (cmd->swapchain_texture) {
        wgpuTextureRelease(cmd->swapchain_texture);
    }
    SDL_free(cmd->blocks);
    CommandsClosed(cmd->renderer);
    SDL_free(cmd);
}

static bool WEBGPU_Submit(SDL_GPUCommandBuffer *commandBuffer)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    WebGPURenderer *r = cmd->renderer;
    for (Uint32 i = 0; i < cmd->block_count; i += 1) {
        UniformBlock *b = cmd->blocks[i];
        if (b->used > 0) {
            wgpuQueueWriteBuffer(r->queue, b->buffer, 0, b->data, b->used);
        }
    }
    WGPUCommandBufferDescriptor cd = WGPU_COMMAND_BUFFER_DESCRIPTOR_INIT;
    WGPUCommandBuffer commands = wgpuCommandEncoderFinish(cmd->encoder, &cd);
    wgpuQueueSubmit(r->queue, 1, &commands);
    wgpuCommandBufferRelease(commands);
    wgpuCommandEncoderRelease(cmd->encoder);
    FreeCommandBuffer(cmd);
    r->submissions += 1;
    if (r->submissions - r->tidied >= TEXTURE_GROUP_KEPT / 4 && r->open_commands == 0) {
        r->tidied = r->submissions;
        ReleaseTextureGroups(r, TEXTURE_GROUP_KEPT);
    }
    return true;
}

static SDL_GPUFence *WEBGPU_SubmitAndAcquireFence(SDL_GPUCommandBuffer *commandBuffer)
{
    if (!WEBGPU_Submit(commandBuffer)) {
        return NULL;
    }
    // Work is in queue order and readbacks wait for their own data when mapped: a fence is done when made.
    WebGPUFence *fence = SDL_calloc(1, sizeof(WebGPUFence));
    fence->done = true;
    return (SDL_GPUFence *)fence;
}

static bool WEBGPU_Cancel(SDL_GPUCommandBuffer *commandBuffer)
{
    WebGPUCommandBuffer *cmd = (WebGPUCommandBuffer *)commandBuffer;
    if (cmd->pass) {
        wgpuRenderPassEncoderEnd(cmd->pass);
        wgpuRenderPassEncoderRelease(cmd->pass);
    }
    wgpuCommandEncoderRelease(cmd->encoder);
    FreeCommandBuffer(cmd);
    return true;
}

static bool WEBGPU_Wait(SDL_GPURenderer *driverData)
{
    return true;
}

static bool WEBGPU_WaitForFences(SDL_GPURenderer *driverData, bool waitAll, SDL_GPUFence *const *fences, Uint32 numFences)
{
    return true;
}

static bool WEBGPU_QueryFence(SDL_GPURenderer *driverData, SDL_GPUFence *fence)
{
    return ((WebGPUFence *)fence)->done;
}

static void WEBGPU_ReleaseFence(SDL_GPURenderer *driverData, SDL_GPUFence *fence)
{
    SDL_free(fence);
}

static bool WEBGPU_SupportsTextureFormat(SDL_GPURenderer *driverData, SDL_GPUTextureFormat format, SDL_GPUTextureType type, SDL_GPUTextureUsageFlags usage)
{
    WebGPURenderer *r = (WebGPURenderer *)driverData;
    if (!FormatAvailable(r, format)) {
        return false;
    }
    if ((usage & (SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) && IsCompressedFormat(format)) {
        return false;
    }
    return (usage & ~(SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) == 0;
}

static bool WEBGPU_SupportsSampleCount(SDL_GPURenderer *driverData, SDL_GPUTextureFormat format, SDL_GPUSampleCount sampleCount)
{
    return sampleCount == SDL_GPU_SAMPLECOUNT_1 || sampleCount == SDL_GPU_SAMPLECOUNT_4;
}

static SDL_PropertiesID WEBGPU_GetDeviceProperties(SDL_GPUDevice *device)
{
    return ((WebGPURenderer *)device->driverData)->props;
}

static void WEBGPU_DestroyDevice(SDL_GPUDevice *device)
{
    WebGPURenderer *r = (WebGPURenderer *)device->driverData;
    SDL_ReleaseGPUSampler(device, r->blit_linear);
    SDL_ReleaseGPUSampler(device, r->blit_nearest);
    SDL_ReleaseGPUShader(device, r->blit_vertex);
    SDL_ReleaseGPUShader(device, r->blit_2d);
    SDL_ReleaseGPUShader(device, r->blit_2d_array);
    for (Uint32 i = 0; i < r->blit_pipeline_count; i += 1) {
        SDL_ReleaseGPUGraphicsPipeline(device, r->blit_pipelines[i].pipeline);
    }
    SDL_free(r->blit_pipelines);
    while (r->window_count > 0) {
        WEBGPU_ReleaseWindow((SDL_GPURenderer *)r, r->windows[0]->window);
    }
    SDL_free(r->windows);
    for (Uint32 i = 0; i < r->free_block_count; i += 1) {
        UniformBlock *b = r->free_blocks[i];
        wgpuBindGroupRelease(b->groups[0]);
        wgpuBindGroupRelease(b->groups[1]);
        wgpuBufferDestroy(b->buffer);
        wgpuBufferRelease(b->buffer);
        SDL_free(b->data);
        SDL_free(b);
    }
    SDL_free(r->free_blocks);
    SDL_free(r->released_textures);
    SDL_free(r->released_buffers);
    ReleaseTextureGroups(r, 0);
    for (Uint32 i = 0; i < r->texture_layout_count; i += 1) {
        wgpuBindGroupLayoutRelease(r->texture_layouts[i]->layout);
        SDL_free(r->texture_layouts[i]);
    }
    SDL_free(r->texture_layouts);
    wgpuBindGroupLayoutRelease(r->uniform_layouts[0]);
    wgpuBindGroupLayoutRelease(r->uniform_layouts[1]);
    wgpuQueueRelease(r->queue);
    wgpuDeviceRelease(r->device);
    wgpuInstanceRelease(r->instance);
    SDL_DestroyProperties(r->props);
    SDL_free(r);
    SDL_free(device);
}

// Blits (SDL_GPU_BlitCommon), in the same layout as every other shader.

static const char kBlitWgsl[] =
    "struct VertexOut { @builtin(position) pos: vec4f, @location(0) tex: vec2f };\n"
    "@vertex fn FullscreenVert(@builtin(vertex_index) i: u32) -> VertexOut {\n"
    "    let t = vec2f(f32((i << 1u) & 2u), f32(i & 2u));\n"
    "    return VertexOut(vec4f(t * vec2f(2.0, -2.0) + vec2f(-1.0, 1.0), 0.0, 1.0), t);\n"
    "}\n"
    "struct Region { leftTop: vec2f, dimensions: vec2f, mipLevel: u32, layerOrDepth: f32 };\n"
    "@group(3) @binding(0) var<uniform> region: Region;\n"
    "@group(2) @binding(16) var source: sampler;\n";

static const char kBlit2dWgsl[] =
    "@group(2) @binding(0) var image: texture_2d<f32>;\n"
    "@fragment fn BlitFrom2D(@location(0) tex: vec2f) -> @location(0) vec4f {\n"
    "    return textureSampleLevel(image, source, region.leftTop + region.dimensions * tex, f32(region.mipLevel));\n"
    "}\n";

static const char kBlit2dArrayWgsl[] =
    "@group(2) @binding(0) var image: texture_2d_array<f32>;\n"
    "@fragment fn BlitFrom2DArray(@location(0) tex: vec2f) -> @location(0) vec4f {\n"
    "    return textureSampleLevel(image, source, region.leftTop + region.dimensions * tex, u32(region.layerOrDepth), f32(region.mipLevel));\n"
    "}\n";

static SDL_GPUShader *BlitShader(WebGPURenderer *r, const char *fragment, const char *entry, SDL_GPUShaderStage stage)
{
    char *code = NULL;
    SDL_asprintf(&code, "%s%s", kBlitWgsl, fragment);
    SDL_GPUShaderCreateInfo info;
    SDL_zero(info);
    info.code = (const Uint8 *)code;
    info.code_size = SDL_strlen(code);
    info.entrypoint = entry;
    info.format = SDL_GPU_SHADERFORMAT_PRIVATE;
    info.stage = stage;
    if (stage == SDL_GPU_SHADERSTAGE_FRAGMENT) {
        info.num_samplers = 1;
        info.num_uniform_buffers = 1;
    }
    SDL_GPUShader *shader = WEBGPU_CreateShader((SDL_GPURenderer *)r, &info);
    SDL_free(code);
    return shader;
}

static void InitBlits(WebGPURenderer *r)
{
    r->blit_vertex = BlitShader(r, kBlit2dWgsl, "FullscreenVert", SDL_GPU_SHADERSTAGE_VERTEX);
    r->blit_2d = BlitShader(r, kBlit2dWgsl, "BlitFrom2D", SDL_GPU_SHADERSTAGE_FRAGMENT);
    r->blit_2d_array = BlitShader(r, kBlit2dArrayWgsl, "BlitFrom2DArray", SDL_GPU_SHADERSTAGE_FRAGMENT);
    SDL_GPUSamplerCreateInfo si;
    SDL_zero(si);
    si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
    si.max_lod = 1000.0f;
    r->blit_nearest = WEBGPU_CreateSampler((SDL_GPURenderer *)r, &si);
    si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
    si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
    r->blit_linear = WEBGPU_CreateSampler((SDL_GPURenderer *)r, &si);
}

// Driver

EM_JS(int, WebGPU_HasPreinitializedDevice, (void), {
    return Module['preinitializedWebGPUDevice'] ? 1 : 0;
});

static bool WEBGPU_PrepareDriver(SDL_VideoDevice *_this, SDL_PropertiesID props)
{
    return SDL_GetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_PRIVATE_BOOLEAN, false) && WebGPU_HasPreinitializedDevice();
}

static WGPUBindGroupLayout UniformLayout(WGPUDevice device, WGPUShaderStage visibility)
{
    WGPUBindGroupLayoutEntry entries[MAX_UNIFORM_BUFFERS_PER_STAGE];
    for (Uint32 i = 0; i < MAX_UNIFORM_BUFFERS_PER_STAGE; i += 1) {
        WGPUBindGroupLayoutEntry e = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
        e.binding = i;
        e.visibility = visibility;
        e.buffer.type = WGPUBufferBindingType_Uniform;
        e.buffer.hasDynamicOffset = true;
        entries[i] = e;
    }
    WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
    ld.entryCount = MAX_UNIFORM_BUFFERS_PER_STAGE;
    ld.entries = entries;
    return wgpuDeviceCreateBindGroupLayout(device, &ld);
}

static SDL_GPUDevice *WEBGPU_CreateDevice(bool debugMode, bool preferLowPower, SDL_PropertiesID props)
{
    WebGPURenderer *r = SDL_calloc(1, sizeof(WebGPURenderer));
    // (the blit cache grows by doubling its capacity, so it must not start at none: as SDL's own drivers)
    r->blit_pipeline_capacity = 2;
    r->blit_pipelines = SDL_calloc(r->blit_pipeline_capacity, sizeof(BlitPipelineCacheEntry));
    WGPUInstanceDescriptor id = WGPU_INSTANCE_DESCRIPTOR_INIT;
    const WGPUInstanceFeatureName timedWait = WGPUInstanceFeatureName_TimedWaitAny;
    r->timed_wait = wgpuHasInstanceFeature(timedWait);
    if (r->timed_wait) {
        id.requiredFeatureCount = 1;
        id.requiredFeatures = &timedWait;
    }
    r->instance = wgpuCreateInstance(&id);
    r->device = emscripten_webgpu_get_device();
    if (!r->instance || !r->device) {
        SDL_free(r);
        SDL_SetError("WebGPU: no device (Module.preinitializedWebGPUDevice)");
        return NULL;
    }
    r->queue = wgpuDeviceGetQueue(r->device);
    r->uniform_layouts[0] = UniformLayout(r->device, WGPUShaderStage_Vertex);
    r->uniform_layouts[1] = UniformLayout(r->device, WGPUShaderStage_Fragment);
    r->props = SDL_CreateProperties();
    SDL_SetStringProperty(r->props, SDL_PROP_GPU_DEVICE_NAME_STRING, "WebGPU");

    SDL_GPUDevice *result = SDL_calloc(1, sizeof(SDL_GPUDevice));
    ASSIGN_DRIVER(WEBGPU)
    result->driverData = (SDL_GPURenderer *)r;
    result->shader_formats = SDL_GPU_SHADERFORMAT_PRIVATE;
    result->debug_mode = debugMode;
    r->sdl_device = result;
    InitBlits(r);
    return result;
}

SDL_GPUBootstrap PrivateGPUDriver = {
    "webgpu",
    WEBGPU_PrepareDriver,
    WEBGPU_CreateDevice
};

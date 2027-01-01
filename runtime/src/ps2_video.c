#include "ps2_runtime.h"
#include "ps2_hle.h"
#include "ps2_statecap.h"
#include "ps2_capture.h"
#include "ps2_vk.h"
#include "ps2_settings.h"
#include "ps2_texpack.h"
#include "ps2_ui.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <errno.h>
#include <time.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include "ps2_cloud.h"
#include "ps2_camera.h"
#include "ps2_craft.h"
#include "ps2_land.h"
#include "ps2_light.h"
#include "ps2_model.h"
#include "ps2_flame.h"
#include "ps2_sea.h"
#include "ps2_sfx.h"
#include "ps2_wreck.h"

u64 ps2_kernel_vblank_count(void);
void ps2_pad_publish(int port, const ps2_pad_state *st);

#define VK_MAX_VERTS    (1u << 20)
#define VK_MAX_DRAWS    (1u << 16)
#define VK_MAX_TEXTURES 8192
#define VK_TEX_BYTES    (512u << 20)
#define WOODS_TILES     16u                     /* tiles on a side of the ground around the camera (woods_follow), and dots */
#define WOODS_SIDE      (WOODS_TILES * PS2_LAND_DOTS)

/* the uniform block of sea.glsl */
typedef struct { ps2_sea_uniform sea; ps2_craft_uniform craft; ps2_glass_uniform glass; ps2_wreck_uniform wreck; ps2_wreck_foam foam;
    ps2_light_uniform light; u32 taken[256][8]; } scene_uniform;

typedef struct {
    u32 seq;
    u16 topology;
    u16 tex;
    u32 first, count;
    u32 frag_flags;
    u32 blend;
    u32 fix;
    u32 depth;
    float tex_w, tex_h;
    u32 fogcol;
    s32 scissor[4];
    u32 fb_w, fb_h;
    u16 rt;
    u16 tex_rt;
    u16 tex_depth;
    u16 tex_self;
    u16 date;
    u32 wrap;
    u16 minu, maxu, minv, maxv;
    u16 zrt;
    u16 clut_rt;      /* CLUT read from this render target (slot + 1), at clut_xy */
    u16 clut_tex;     /* palette texture + 1 for indices read from tex_rt's alpha,
                         or the next mip level + 1 (mip bit 21) */
    u32 clut_xy;
    u32 mip;          /* ps2_vk_state.mip */
    u16 tile;         /* 1: a ground tile that its colour does not tell (ground_find) */
} vk_draw;

/* a texture's replacement from a texture pack (texture_hd) */
typedef struct {
    u64 id, key;
    u32 hash, hd;       /* hd: store index + 1 */
    u8 none;            /* no replacement (or it failed) */
} hd_ref;

typedef struct {
    u64 key;
    u32 hash;
    u32 w, h;
    u8 *rgba;
    u8 *rgba_alt;
    /* replacement textures: the picture's pack identity for generation
       hd_gen (an hd_ref); for a replacement itself, its scale over the
       original.  ext: the pixels belong to the pack (no copy, never freed). */
    hd_ref hd;
    u32 hd_gen, hd_scale;
    u64 hd_key;             /* the GS key hd_churn counts for */
    u32 hd_changed, hd_churn;
    u8 ext;
    u32 vram_base, vram_size;
    u32 generation;
    int uploaded_gen;
    float green;            /* of generation green_gen - 1 (green_in) */
    u32 green_gen, green_map;       /* green_map: for which map it has been counted */
    VkImage grown;          /* of a picture of the ground: what grows there (grown_make) */
    VkDeviceMemory grown_mem;
    VkImageView grown_view;
    VkDescriptorSet grown_set;
    u32 grown_w, grown_h;
    u64 grown_of;           /* what it was made from, 0: there is none */
    u32 rec_seq;
    u32 levels;
    VkImage image;
    VkDeviceMemory memory;
    VkImageView view;
    VkDescriptorSet set;
} vk_texture;

static ps2_vk_vertex *rec_verts;
static vk_draw       *rec_draws;
static u32 rec_nverts, rec_ndraws;
static int rec_overflow;

static vk_texture textures[VK_MAX_TEXTURES];
static u32 ntextures;

#define TEX_HASH 4096u
static s32 tex_head[TEX_HASH], tex_tail[TEX_HASH], tex_next[VK_MAX_TEXTURES];
static int tex_index_ready;

static u32 tex_bucket(u64 key) { return (u32)((key * 0x9E3779B97F4A7C15ull) >> 52); }

static s32 tex_first(u64 key) {
    if (!tex_index_ready) return -1;
    return tex_head[tex_bucket(key)];
}

static void tex_index_add(u32 i) {
    u32 b;
    if (!tex_index_ready) {
        for (u32 k = 0; k < TEX_HASH; k++) tex_head[k] = tex_tail[k] = -1;
        tex_index_ready = 1;
    }
    b = tex_bucket(textures[i].key);
    tex_next[i] = -1;
    if (tex_tail[b] >= 0) tex_next[tex_tail[b]] = (s32)i;
    else tex_head[b] = (s32)i;
    tex_tail[b] = (s32)i;
}

static void tex_index_remove(u32 i) {
    u32 b = tex_bucket(textures[i].key);
    s32 prev = -1;
    for (s32 c = tex_head[b]; c >= 0; c = tex_next[c]) {
        if ((u32)c == i) {
            if (prev < 0) tex_head[b] = tex_next[c];
            else tex_next[prev] = tex_next[c];
            if (tex_tail[b] == c) tex_tail[b] = prev;
            tex_next[c] = -1;
            return;
        }
        prev = c;
    }
}
static size_t tex_bytes;

static pthread_mutex_t list_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t gpu_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t  list_cv = PTHREAD_COND_INITIALIZER;
static int frame_requested, frame_done = 1, renderer_running;
int ps2_vk_lockstep;
static volatile int window_closed;
static volatile int swap_dirty;
static u64 stat_dropped;
static u32 stall_drops;
static SDL_ThreadID render_tid;
static int in_modal_redraw;
static volatile int window_minimised;
/* set on minimise: time spent minimised does not count towards a stuck GPU */
static volatile int gpu_fail_reset;
#define VK_WAIT_NS (100ull * 1000ull * 1000ull)
static int want_fullscreen;
static u32 present_x, present_y, present_w = 640, present_h = 448;
static u32 present_rt;
static int present_blank;
/* What the game asked to show with the published field, and with the last
   field it ended (req_*).  The renderer takes pub_* together with the field's
   draws: reading the live values instead let a field be shown with the next
   field's display buffer -- AC4 flips between two -- a stale or half-drawn
   picture for one refresh. */
static u32 pub_present_x, pub_present_y, pub_present_w = 640, pub_present_h = 448;
static u32 pub_present_rt;
static int pub_present_blank;
static u32 req_x, req_y, req_w = 640, req_h = 448, req_rt;
static u32 debug_solid;
static u64 trace_frame;

static u64 stat_frames, stat_draws, stat_verts, stat_texuploads;
static char gpu_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];   /* the GPU in use */
float ps2_vk_display_aspect = 4.0f / 3.0f;

float ps2_vk_game_aspect(void) {
    float a;
    if (!ps2_cfg.widescreen) return 4.0f / 3.0f;
    switch (ps2_cfg.aspect) {
    case PS2_ASPECT_4_3:    a = 4.0f / 3.0f; break;
    case PS2_ASPECT_CUSTOM: a = ps2_cfg.aspect_custom; break;
    case PS2_ASPECT_STRETCH: a = ps2_vk_display_aspect; break;
    default:                a = 16.0f / 9.0f; break;
    }
    return a > 4.0f / 3.0f ? a : 4.0f / 3.0f;
}

static u64 stat_selfreads;
static u64 stat_lit, stat_lit_late;   /* scenes given modern lighting, and those of them without a HUD */
static u64 vk_mono_ns(void);
static u64 speed_pipe_ns, speed_pipe_n;
static int renderer_speed_enabled(void) {
    static int enabled = -1;
    if (enabled < 0) {
        const char *e = getenv("PS2_SPEED_LOG");
        const char *csv = getenv("PS2_FRAME_TIMINGS");
        enabled = (e && atoi(e) != 0) || (csv && *csv);
    }
    return enabled;
}
enum { VS_FENCE, VS_ACQUIRE, VS_RECORD, VS_SUBMIT, VS_PRESENT, VS_TOTAL, VS_N };
/* Written only by the renderer thread. GPU rows carry the submitted host row's
   ID, not the later frame in which its fence happens to be collected. */
static FILE *speed_csv;
static int speed_csv_opened;
static u64 speed_frame_id, speed_last_begin;
static void speed_csv_row(const char *kind, u64 id, const u64 *ns,
                          u64 interval, int submitted, int shown,
                          double gpu_ms, double scene_ms, double present_ms,
                          u64 pipe_ns, u64 pipes) {
    if (!speed_csv_opened) {
        const char *path = getenv("PS2_FRAME_TIMINGS");
        speed_csv_opened = 1;
        if (path && *path) {
            speed_csv = fopen(path, "w");
            if (speed_csv) {
                setvbuf(speed_csv, NULL, _IOFBF, 262144);
                fputs("kind,frame,interval_ms,fence_ms,acquire_ms,record_ms,submit_ms,present_ms,host_ms,submitted,shown,gpu_ms,scene_ms,upscale_ms,compile_ms,new_pipelines\n", speed_csv);
            } else ps2_log("vk-speed: cannot open frame timings '%s'", path);
        }
    }
    if (!speed_csv) return;
    u64 zero[VS_N] = {0};
    if (!ns) ns = zero;
    if (fprintf(speed_csv, "%s,%llu,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%d,%d,%.6f,%.6f,%.6f,%.6f,%llu\n",
        kind, (unsigned long long)id, interval/1e6,
        ns[VS_FENCE]/1e6, ns[VS_ACQUIRE]/1e6, ns[VS_RECORD]/1e6,
        ns[VS_SUBMIT]/1e6, ns[VS_PRESENT]/1e6, ns[VS_TOTAL]/1e6,
        submitted, shown, gpu_ms, scene_ms, present_ms, pipe_ns/1e6,
        (unsigned long long)pipes) < 0) {
        ps2_log("vk-speed: frame timings write failed");
        fclose(speed_csv); speed_csv = NULL;
    }
}
static struct {
    u64 start, n, ns[VS_N], peak[VS_N], slow, failed;
    u64 draws, uploads, selfreads, pipe_ns, pipes;
} render_speed;
static void renderer_speed_sample(const u64 *ns, int submitted) {
    u64 now = vk_mono_ns();
    if (!render_speed.start) render_speed.start = now;
    render_speed.n++;
    render_speed.failed += !submitted;
    render_speed.slow += ns[VS_TOTAL] > 16683333ull;
    for (int i = 0; i < VS_N; i++) {
        render_speed.ns[i] += ns[i];
        if (ns[i] > render_speed.peak[i]) render_speed.peak[i] = ns[i];
    }
    if (now - render_speed.start < 5000000000ull) return;
    double n = (double)render_speed.n;
    ps2_log("vk-speed: dt=%.2fs attempts=%llu skipped=%llu host_over_16.68ms=%llu "
            "host_ms avg=%.3f max=%.3f draws/attempt=%.1f uploads=%llu selfread_draws=%llu",
        (now-render_speed.start)/1e9, (unsigned long long)render_speed.n,
        (unsigned long long)render_speed.failed, (unsigned long long)render_speed.slow,
        render_speed.ns[VS_TOTAL]/1e6/n, render_speed.peak[VS_TOTAL]/1e6,
        (stat_draws-render_speed.draws)/n,
        (unsigned long long)(stat_texuploads-render_speed.uploads),
        (unsigned long long)(stat_selfreads-render_speed.selfreads));
    ps2_log("vk-speed: host_ms avg/max fence=%.3f/%.3f acquire=%.3f/%.3f "
            "record=%.3f/%.3f submit=%.3f/%.3f present=%.3f/%.3f "
            "new_pipelines=%llu compile_total_ms=%.3f (included in record; not GPU time)",
        render_speed.ns[VS_FENCE]/1e6/n, render_speed.peak[VS_FENCE]/1e6,
        render_speed.ns[VS_ACQUIRE]/1e6/n, render_speed.peak[VS_ACQUIRE]/1e6,
        render_speed.ns[VS_RECORD]/1e6/n, render_speed.peak[VS_RECORD]/1e6,
        render_speed.ns[VS_SUBMIT]/1e6/n, render_speed.peak[VS_SUBMIT]/1e6,
        render_speed.ns[VS_PRESENT]/1e6/n, render_speed.peak[VS_PRESENT]/1e6,
        (unsigned long long)(speed_pipe_n-render_speed.pipes),
        (speed_pipe_ns-render_speed.pipe_ns)/1e6);
    memset(&render_speed, 0, sizeof(render_speed));
    render_speed.start = now;
    render_speed.draws = stat_draws; render_speed.uploads = stat_texuploads;
    render_speed.selfreads = stat_selfreads;
    render_speed.pipe_ns = speed_pipe_ns; render_speed.pipes = speed_pipe_n;
}

static int env_show_rt = -1, env_present_mode = -1;
static int env_flag(const char *name) {
    const char *v = getenv(name);
    return v ? (int)strtol(v, NULL, 0) : -1;
}

static u32 tex_rec_seq = 2;

static ps2_vk_vertex *rep_verts;
static vk_draw       *rep_draws;

#define LIST_SLOTS 3
static ps2_vk_vertex *slot_verts[LIST_SLOTS];
static vk_draw       *slot_draws[LIST_SLOTS];
static ps2_model_list *slot_models[LIST_SLOTS];         /* the models those draws show */
static ps2_model_list *pub_models, *rep_models;
static int            rec_slot;
static int            pub_slot = LIST_SLOTS - 1;

static ps2_vk_vertex *pub_verts;
static vk_draw       *pub_draws;
static u32            pub_nverts, pub_ndraws;
static u32 rep_nverts, rep_ndraws;
static u32 rep_number;          /* goes up with every new picture; one may be drawn more than once */

#define FRAMES_IN_FLIGHT 3
#define RT_MAX 2048u

typedef struct {
    VkCommandBuffer cmd;
    VkSemaphore acquired, rendered;
    VkFence fence;
    VkQueryPool timing_queries;
    int timing_pending;
    u64 timing_id;
    VkBuffer vbuf;
    VkDeviceMemory vmem;
    void *vptr;
    VkBuffer sbuf;
    VkDeviceMemory smem;
    void *sptr;
    size_t soff, staging_capacity;
    VkBuffer sea_buf;
    VkDeviceMemory sea_mem;
    void *sea_ptr;
    VkDescriptorSet sea_set;
    VkImageView sea_maps[6];    /* that are in this set: of the clouds, of the light on the land, what the ground is made of, what grows there, its pictures, and whether anything grows near */
    VkBuffer cloud_buf;
    VkDeviceMemory cloud_mem;
    void *cloud_ptr;
    VkDescriptorSet cloud_set;
    VkBuffer woods_buf;         /* the ground around the camera on its way to the card (woods_make) */
    VkDeviceMemory woods_mem;
    void *woods_ptr;
} vk_frame;

static SDL_Window *window;
static char window_title[128];
static VkInstance inst;
static VkPhysicalDevice phys;
static VkDevice dev;
static VkQueue queue;
static u32 qfamily;
static u32 gpu_timestamp_bits;
static double gpu_timestamp_period;
static VkSurfaceKHR surface;
static VkSwapchainKHR swapchain;
static VkFormat swap_format;
static VkExtent2D swap_extent;
static VkImage swap_images[8];
static VkImageView swap_views[8];
/* "Rendering done" for each swapchain image.  A semaphore per frame in flight
   can be signalled again while the presentation engine has not yet waited on
   it (MAILBOX, a busy GPU), and the image then reaches the screen before it is
   drawn -- showing whatever that image held from an earlier present.  An image
   cannot be acquired again before its last present has consumed the wait. */
static VkSemaphore swap_rendered[8];
static u32 swap_count;
static VkCommandPool cmdpool;
static vk_frame frames[FRAMES_IN_FLIGHT];
static vk_frame right_half[FRAMES_IN_FLIGHT];   /* the same for the second of two players: only its blocks, from sea_buf on, are its own */
static u32 frame_index;

#define RT_SLOTS 32
typedef struct {
    VkImage color, depth;
    VkDeviceMemory cmem, dmem;
    VkImageView cview, dview;
    VkDescriptorSet set;
    VkDescriptorSet dset;
    VkImage snap;
    VkDeviceMemory smem;
    VkImageView sview;
    VkDescriptorSet sset;
    VkImageLayout slayout;
    int snap_valid;
    int snap_ever;
    s32 sdx0, sdy0, sdx1, sdy1;
    int created;
    int drawn;
    int dclear;
    VkImage fimg;
    VkDeviceMemory fmem;
    VkImageView fview;
    VkDescriptorSet fset;
    VkImageLayout flayout;
    VkImageLayout layout;
    VkImageLayout dlayout;
} vk_target;
static vk_target rts[RT_SLOTS];
static u32 rt_w = 640, rt_h = 448;
#define RT_SCALE_MAX 8u
static u32 rt_scale = 1;
static u32 auto_scale_target = 1;
static u32 scale_failed;
static u32 max_image_dim = 4096;
static float max_line_width = 1.0f, max_point_size = 1.0f;
static int depth_blit_ok;
static u32 choose_scale(u32 need_w, u32 need_h);

static VkDescriptorPool despool;
static VkDescriptorSetLayout deslayout, sealayout;
static VkDescriptorPool seapool;
static VkPipelineLayout gs_layout, present_layout;
static VkShaderModule gs_vs, gs_fs, present_vs, present_fs;
static VkPipeline present_pipe;
static VkShaderModule gs_zfs, gs_town_fs, colclip_fs, contact_fs, light_fs, sea_fs, land_vs, land_fs, trees_vs, trees_fs, grow_fs, close_fs, flame_vs, flame_fs, puff_vs, puff_fs, cloud_fs, cloud_mix_fs, cloud_way_fs, zscene_fs, around_fs;
static VkPipeline colclip_pipe, contact_pipe, light_pipe, sea_pipe, land_pipe[2], trees_pipe, grow_pipe, close_pipe, flame_pipe, puff_pipe, cloud_pipe, cloud_mix_pipe, cloud_way_pipe, zscene_pipe, around_pipe;
static int zcopy_ok, colclip_ok, light_ok, land_ok, cloud_ok, effects_ok;
static vk_target *cur_zt;
static VkSampler sampler;
static VkSampler light_sampler;   /* clamped, with every level */
static VkSampler land_sampler;    /* the same, and sharp at a flat angle */
static VkSampler sampler_flat;    /* render targets: never anisotropic */
static VkSampler sampler_point;
static VkSampler sampler_mip;
static int sampler_aniso;
static float max_aniso;
static u32 max_layers;
static VkDescriptorSet blank_set;
static VkImage blank_img;
static VkDeviceMemory blank_mem;
static VkImageView blank_view, blank_layers;    /* the same as the one layer of an array */

extern u64 ps2_gs_prim_seq;
extern u64 ps2_gs_vtx_draw, ps2_gs_vtx_adc;
static u32 draw_limit;
static int draw_limit_read;

static u32 want_draw_limit(void) {
    if (!draw_limit_read) {
        const char *e = getenv("PS2_DRAW_LIMIT");
        draw_limit_read = 1;
        draw_limit = e ? (u32)strtoul(e, NULL, 0) : 0u;
        if (draw_limit) ps2_log("vk: PS2_DRAW_LIMIT=%u -- replaying only the "
                                "primitives before that index", draw_limit);
    }
    return draw_limit;
}

static VkBuffer depth_buf;
static VkDeviceMemory depth_mem;
static void *depth_ptr;
static VkDeviceSize depth_capacity;
static u32 depth_w, depth_h;
static int depth_dump_on = -1;

static int want_depth_dump(void) {
    if (depth_dump_on < 0) {
        const char *e = getenv("PS2_DUMP_DEPTH");
        depth_dump_on = (e && *e && *e != '0') ? 1 : 0;
    }
    return depth_dump_on;
}

static VkBuffer read_buf;
static VkDeviceSize read_capacity;
static VkDeviceMemory read_mem;
static void *read_ptr;
static u32 read_w, read_h, read_slot;
static VkBuffer swap_buf;
static VkDeviceMemory swap_mem;
static void *swap_ptr;
static u32 swap_w, swap_h;

static VkPhysicalDeviceMemoryProperties memprops;
static int vk_ready;
static int rendering_open;

/* The renderer asks for them, and pipe_warm_main, which builds the usual ones while the game starts. */
static pthread_mutex_t pipe_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pipe_cv = PTHREAD_COND_INITIALIZER;
typedef struct { u64 key; VkPipeline pipe; int ready; } vk_pipe_entry;
#define PIPE_MAX  2048u
#define PIPE_HASH 4096u
static vk_pipe_entry pipes[PIPE_MAX];
static u32 npipes;
static u16 pipe_slot[PIPE_HASH];

static u32 pipe_bucket(u64 key) {
    return (u32)((key * 0x9E3779B97F4A7C15ull) >> 52) & (PIPE_HASH - 1u);
}

static VkPipelineCache pipe_cache;
static u64 *pipe_warm;
static u32 pipe_warm_n;
static int pipe_warm_busy, pipe_warm_stop;
static u32 pipe_saved_n;
static u64 pipe_saved_ns;
static u64 stat_pipe_warm;

#define PUSH_MOST 112u          /* bytes; every card has 128 */
typedef struct {
    float inv_size[2];
    float tex_size[2];
    u32   flags[4];
    float fogcol[4];
    u32   clamp_uv[4];
    float img_size[2];
    float scale;
    float point_size;
    float tex_scale;
    u32   clut_xy;
    u32   mip;
} gs_push;

typedef struct { float map[4]; float bound[4]; float opts[4]; float grade[4]; } present_push;

#define VKCHK(x) do { VkResult _r = (x); if (_r != VK_SUCCESS) { \
    ps2_log("vk: %s failed (%d) at %s:%d", #x, (int)_r, __FILE__, __LINE__); \
    return -1; } } while (0)

static u32 find_mem(u32 bits, VkMemoryPropertyFlags want) {
    for (u32 i = 0; i < memprops.memoryTypeCount; i++)
        if ((bits & (1u << i)) &&
            (memprops.memoryTypes[i].propertyFlags & want) == want)
            return i;
    return 0xFFFFFFFFu;
}

static int make_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                       VkMemoryPropertyFlags props, VkBuffer *buf,
                       VkDeviceMemory *mem, void **map) {
    VkBufferCreateInfo bi;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VKCHK(vkCreateBuffer(dev, &bi, NULL, buf));
    vkGetBufferMemoryRequirements(dev, *buf, &req);
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem(req.memoryTypeBits, props);
    VKCHK(vkAllocateMemory(dev, &ai, NULL, mem));
    VKCHK(vkBindBufferMemory(dev, *buf, *mem, 0));
    if (map) VKCHK(vkMapMemory(dev, *mem, 0, size, 0, map));
    return 0;
}

/* layers: 0 for a plain image */
static int make_image_layers(u32 w, u32 h, u32 levels, u32 layers, VkFormat fmt,
                             VkImageUsageFlags usage, VkImageAspectFlags aspect,
                             VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
    VkImageCreateInfo ii;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    VkImageViewCreateInfo vi;
    VkImage li = VK_NULL_HANDLE, ti;
    VkDeviceMemory lm = VK_NULL_HANDLE, tm;
    VkImageView tv;
    VkResult r;
    *img = VK_NULL_HANDLE;
    *mem = VK_NULL_HANDLE;
    *view = VK_NULL_HANDLE;
    memset(&ii, 0, sizeof(ii));
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = fmt;
    ii.extent.width = w;
    ii.extent.height = h;
    ii.extent.depth = 1;
    ii.mipLevels = levels;
    ii.arrayLayers = layers ? layers : 1u;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = usage;
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if ((r = vkCreateImage(dev, &ii, NULL, &ti)) != VK_SUCCESS) goto fail;
    li = ti;
    vkGetImageMemoryRequirements(dev, li, &req);
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem(req.memoryTypeBits,
                                  VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if ((r = vkAllocateMemory(dev, &ai, NULL, &tm)) != VK_SUCCESS) goto fail;
    lm = tm;
    if ((r = vkBindImageMemory(dev, li, lm, 0)) != VK_SUCCESS) goto fail;
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = li;
    vi.viewType = layers ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = levels;
    vi.subresourceRange.layerCount = ii.arrayLayers;
    if ((r = vkCreateImageView(dev, &vi, NULL, &tv)) != VK_SUCCESS) goto fail;
    *img = li;
    *mem = lm;
    *view = tv;
    return 0;
fail:
    ps2_log("vk: a %ux%u image could not be created (%d)", w, h, (int)r);
    if (li) vkDestroyImage(dev, li, NULL);
    if (lm) vkFreeMemory(dev, lm, NULL);
    return -1;
}

static int make_image_levels(u32 w, u32 h, u32 levels, VkFormat fmt,
                             VkImageUsageFlags usage, VkImageAspectFlags aspect,
                             VkImage *img, VkDeviceMemory *mem, VkImageView *view) {
    return make_image_layers(w, h, levels, 0, fmt, usage, aspect, img, mem, view);
}

static int make_image(u32 w, u32 h, VkFormat fmt, VkImageUsageFlags usage,
                      VkImageAspectFlags aspect, VkImage *img,
                      VkDeviceMemory *mem, VkImageView *view) {
    return make_image_levels(w, h, 1, fmt, usage, aspect, img, mem, view);
}

static void barrier_fill(VkImageMemoryBarrier2 *b, VkImage img,
                         VkImageAspectFlags aspect,
                         VkImageLayout from, VkImageLayout to,
                         VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                         VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    memset(b, 0, sizeof(*b));
    b->sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b->srcStageMask = srcStage;
    b->srcAccessMask = srcAccess;
    b->dstStageMask = dstStage;
    b->dstAccessMask = dstAccess;
    b->oldLayout = from;
    b->newLayout = to;
    b->srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b->dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b->image = img;
    b->subresourceRange.aspectMask = aspect;
    b->subresourceRange.levelCount = 1;
    b->subresourceRange.layerCount = 1;
}

static void barrier_flush(VkCommandBuffer cmd, const VkImageMemoryBarrier2 *b,
                          u32 n) {
    VkDependencyInfo di;
    if (!n) return;
    memset(&di, 0, sizeof(di));
    di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    di.imageMemoryBarrierCount = n;
    di.pImageMemoryBarriers = b;
    vkCmdPipelineBarrier2(cmd, &di);
}

static void barrier(VkCommandBuffer cmd, VkImage img, VkImageAspectFlags aspect,
                    VkImageLayout from, VkImageLayout to,
                    VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                    VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    VkImageMemoryBarrier2 b;
    barrier_fill(&b, img, aspect, from, to, srcStage, srcAccess,
                 dstStage, dstAccess);
    barrier_flush(cmd, &b, 1);
}

static const char *shader_dir(char *buf, size_t cap) {
    static const char *cand[] = { "shaders", "build/gcc/shaders",
                                  "build/shaders", "runtime/shaders" };
    char probe[1024];
    const char *bp;
    unsigned i;
    FILE *f;
    for (i = 0; i < sizeof cand / sizeof cand[0]; i++) {
        snprintf(probe, sizeof probe, "%s/gs.vert.spv", cand[i]);
        f = fopen(probe, "rb");
        if (f) { fclose(f); snprintf(buf, cap, "%s", cand[i]); return buf; }
    }
    bp = SDL_GetBasePath();
    if (bp) {
        snprintf(probe, sizeof probe, "%sshaders/gs.vert.spv", bp);
        f = fopen(probe, "rb");
        if (f) { fclose(f); snprintf(buf, cap, "%sshaders", bp); return buf; }
    }
    snprintf(buf, cap, "shaders");
    return buf;
}

static VkShaderModule load_spv(const char *path) {
    FILE *fp = fopen(path, "rb");
    long n;
    void *buf;
    VkShaderModuleCreateInfo ci;
    VkShaderModule m = VK_NULL_HANDLE;
    if (!fp) { ps2_log("vk: cannot open shader '%s'", path); return VK_NULL_HANDLE; }
    fseek(fp, 0, SEEK_END);
    n = ftell(fp);
    fseek(fp, 0, SEEK_SET);
    buf = malloc((size_t)n);
    if (!buf || fread(buf, 1, (size_t)n, fp) != (size_t)n) {
        fclose(fp); free(buf); return VK_NULL_HANDLE;
    }
    fclose(fp);
    {
        u32 h = 2166136261u;
        long k;
        const char *base = path, *p;
        for (k = 0; k < n; k++) h = (h ^ ((const u8 *)buf)[k]) * 16777619u;
        for (p = path; *p; p++) if (*p == '/' || *p == '\\') base = p + 1;
        ps2_log("vk: shader %s  %ld bytes  fnv=%08X", base, n, h);
    }
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = (size_t)n;
    ci.pCode = (const uint32_t *)buf;
    if (vkCreateShaderModule(dev, &ci, NULL, &m) != VK_SUCCESS)
        m = VK_NULL_HANDLE;
    free(buf);
    return m;
}

static VkBlendFactor factor_of_c(u32 c, int inverse) {
    switch (c) {
    case 0: return inverse ? VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA
                           : VK_BLEND_FACTOR_SRC1_ALPHA;
    case 1: return inverse ? VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA
                           : VK_BLEND_FACTOR_DST_ALPHA;
    default: return inverse ? VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA
                            : VK_BLEND_FACTOR_CONSTANT_ALPHA;
    }
}

static void translate_blend(u32 a, u32 b, u32 c, u32 d,
                            VkBlendFactor *src, VkBlendFactor *dst,
                            VkBlendOp *op) {
    VkBlendFactor f = factor_of_c(c, 0);
    VkBlendFactor nf = factor_of_c(c, 1);
    *op = VK_BLEND_OP_ADD;

    if (a == b) {
        *src = (d == 0) ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO;
        *dst = (d == 1) ? VK_BLEND_FACTOR_ONE : VK_BLEND_FACTOR_ZERO;
        return;
    }

    switch (a * 3u + b) {
    case 0 * 3 + 1:
        if (d == 1) {
            *src = f; *dst = nf; return;
        }
        if (d == 2) {
            *src = f; *dst = f; *op = VK_BLEND_OP_SUBTRACT; return;
        }
        break;
    case 0 * 3 + 2:
        if (d == 1) { *src = f; *dst = VK_BLEND_FACTOR_ONE;  return; }
        if (d == 2) { *src = f; *dst = VK_BLEND_FACTOR_ZERO; return; }
        break;
    case 1 * 3 + 0:
        if (d == 0) {
            *src = nf; *dst = f; return;
        }
        if (d == 2) {
            *src = f; *dst = f; *op = VK_BLEND_OP_REVERSE_SUBTRACT; return;
        }
        break;
    case 1 * 3 + 2:
        if (d == 0) { *src = VK_BLEND_FACTOR_ONE;  *dst = f; return; }
        if (d == 2) { *src = VK_BLEND_FACTOR_ZERO; *dst = f; return; }
        break;
    case 2 * 3 + 0:
        if (d == 0) {
            *src = nf; *dst = VK_BLEND_FACTOR_ZERO; return;
        }
        if (d == 1) {
            *src = f; *dst = VK_BLEND_FACTOR_ONE;
            *op = VK_BLEND_OP_REVERSE_SUBTRACT; return;
        }
        *src = f; *dst = VK_BLEND_FACTOR_ZERO;
        *op = VK_BLEND_OP_REVERSE_SUBTRACT;
        return;
    case 2 * 3 + 1:
        if (d == 0) {
            *src = VK_BLEND_FACTOR_ONE; *dst = f;
            *op = VK_BLEND_OP_SUBTRACT; return;
        }
        if (d == 1) {
            *src = VK_BLEND_FACTOR_ZERO; *dst = nf; return;
        }
        *src = VK_BLEND_FACTOR_ZERO; *dst = f;
        *op = VK_BLEND_OP_REVERSE_SUBTRACT;
        return;
    default:
        break;
    }

    if (a == 0 && b == 1) {
        *src = VK_BLEND_FACTOR_ONE; *dst = f;
        *op = VK_BLEND_OP_SUBTRACT;
        return;
    }
    if (a == 0 && b == 2) {
        *src = VK_BLEND_FACTOR_ONE; *dst = VK_BLEND_FACTOR_ZERO;
        return;
    }
    if (a == 1 && b == 0) {
        *src = f; *dst = VK_BLEND_FACTOR_ONE;
        *op = VK_BLEND_OP_REVERSE_SUBTRACT;
        return;
    }
    *src = VK_BLEND_FACTOR_ZERO; *dst = VK_BLEND_FACTOR_ONE;
}

static int vk_no_ztest = -1, vk_no_fog = -1;

static int vk_env_flag(const char *name, int *cache) {
    if (*cache < 0) {
        const char *e = getenv(name);
        *cache = (e && *e && *e != '0') ? 1 : 0;
        if (*cache) ps2_log("vk: %s is set -- this is a diagnostic override", name);
    }
    return *cache;
}

static VkCompareOp compare_of_ztst(u32 z) {
    if (vk_env_flag("PS2_NO_ZTEST", &vk_no_ztest)) return VK_COMPARE_OP_ALWAYS;
    switch (z) {
    case 0:  return VK_COMPARE_OP_NEVER;
    case 1:  return VK_COMPARE_OP_ALWAYS;
    case 2:  return VK_COMPARE_OP_GREATER_OR_EQUAL;
    default: return VK_COMPARE_OP_GREATER;
    }
}

static int trace_mask_pipe_env = -1;

#define DEPTH_ONLY (1u << 12)       /* in `depth`: no picture is drawn */
/* In `blend`: what is drawn, and what is done with it.  In its program these are constants (gs.frag has KIND, HAZY, PAST and WALLS), so it only
   holds the parts that it needs. */
enum { GROUND = 1, EFFECT_SMOKE, EFFECT_TRAIL, EFFECT_FIRE, CRAFT_GLOSS, CRAFT_PLAIN, SKY_GRAIN, CRAFT_WRECK, CAPTION, FILM_STRIP, TARGET_FRAME };
#define KIND_AT 12u
#define IN_HAZE (1u << 16)
#define PAST_CLOUDS (1u << 17)
#define HAS_WALLS (1u << 18)
#define HAS_HOUSES (1u << 19)       /* another shader, which writes the depth: gs_town_fs */
_Static_assert(TARGET_FRAME < 16, "there are four bits for it");
static VkPipeline get_pipeline(u32 topology, u32 blend, u32 depth) {
    u64 key = ((u64)topology << 40) | ((u64)blend << 16) | depth;
    VkPipelineShaderStageCreateInfo stages[2];
    VkVertexInputBindingDescription bind;
    VkVertexInputAttributeDescription attrs[6];
    VkPipelineVertexInputStateCreateInfo vin;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cba;
    VkPipelineColorBlendStateCreateInfo cb;
    VkDynamicState dyn[4];
    VkPipelineDynamicStateCreateInfo dsi;
    VkPipelineRenderingCreateInfo rci;
    VkGraphicsPipelineCreateInfo gp;
    VkFormat colfmt = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipeline pipe = VK_NULL_HANDLE;
    const u32 parts[] = { blend >> KIND_AT & 15u, (blend & IN_HAZE) != 0u, (blend & PAST_CLOUDS) != 0u, (blend & HAS_WALLS) != 0u };
    const VkSpecializationMapEntry part[] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 }, { 3, 12, 4 } };
    const VkSpecializationInfo spec = { 4, part, sizeof parts, parts };
    vk_pipe_entry *own = NULL;

    pthread_mutex_lock(&pipe_lock);
    for (u32 h = pipe_bucket(key); ; h = (h + 1u) & (PIPE_HASH - 1u)) {
        u16 s = pipe_slot[h];
        if (s && pipes[s - 1u].key == key) {
            while (!pipes[s - 1u].ready) pthread_cond_wait(&pipe_cv, &pipe_lock);      /* the other thread is at it */
            pipe = pipes[s - 1u].pipe;
            break;
        }
        if (!s) {
            if (npipes < PIPE_MAX) {
                own = &pipes[npipes];
                own->key = key;
                pipe_slot[h] = (u16)++npipes;
            }
            break;
        }
    }
    pthread_mutex_unlock(&pipe_lock);
    if (!own) return pipe;

    memset(stages, 0, sizeof(stages));
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = gs_vs;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = (depth >> 10) & 1u ? gs_zfs : blend & HAS_HOUSES ? gs_town_fs : gs_fs;
    stages[1].pName = "main";
    stages[0].pSpecializationInfo = stages[1].pSpecializationInfo = &spec;

    bind.binding = 0;
    bind.stride = sizeof(ps2_vk_vertex);
    bind.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
    attrs[0].location = 0; attrs[0].binding = 0;
    attrs[0].format = VK_FORMAT_R32G32B32_SFLOAT; attrs[0].offset = 0;
    attrs[1].location = 1; attrs[1].binding = 0;
    attrs[1].format = VK_FORMAT_R32G32B32A32_SFLOAT; attrs[1].offset = 12;
    attrs[2].location = 2; attrs[2].binding = 0;
    attrs[2].format = VK_FORMAT_R32G32B32_SFLOAT; attrs[2].offset = 28;
    attrs[3].location = 3; attrs[3].binding = 0;
    attrs[3].format = VK_FORMAT_R32_SFLOAT; attrs[3].offset = 40;
    attrs[4].location = 4; attrs[4].binding = 0;
    attrs[4].format = VK_FORMAT_R32_UINT; attrs[4].offset = 44;
    attrs[5].location = 5; attrs[5].binding = 0;
    attrs[5].format = VK_FORMAT_R32G32_UINT;
    attrs[5].offset = (u32)offsetof(ps2_vk_vertex, clamp_u);

    memset(&vin, 0, sizeof(vin));
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &bind;
    vin.vertexAttributeDescriptionCount = 6;
    vin.pVertexAttributeDescriptions = attrs;

    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = topology == PS2_VK_POINTS ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST
                : topology == PS2_VK_LINES  ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                            : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount = 1;

    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;

    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    memset(&ds, 0, sizeof(ds));
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = (depth >> 2) & 1 ? VK_TRUE : VK_FALSE;
    ds.depthCompareOp = compare_of_ztst(depth & 3);
    if ((depth >> 10) & 1u) {
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
    }
    ds.maxDepthBounds = 1.0f;

    memset(&cba, 0, sizeof(cba));
    if ((depth >> 3) & 1)
        cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT
                           | VK_COLOR_COMPONENT_B_BIT;
    if ((depth >> 4) & 1)
        cba.colorWriteMask |= VK_COLOR_COMPONENT_A_BIT;
    cba.colorWriteMask &= ~((depth >> 5) & 15u);
    if (blend & 0x100u) {
        VkBlendFactor s, d;
        VkBlendOp o;
        translate_blend(blend & 3u, (blend >> 2) & 3u,
                        (blend >> 4) & 3u, (blend >> 6) & 3u, &s, &d, &o);
        cba.blendEnable = VK_TRUE;
        cba.srcColorBlendFactor = s;
        cba.dstColorBlendFactor = d;
        cba.colorBlendOp = o;
        cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        cba.alphaBlendOp = VK_BLEND_OP_ADD;
    }

    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    if (vk_env_flag("PS2_TRACE_MASK", &trace_mask_pipe_env))
        ps2_log("pipe: topo=%u blend=%03X depth=%02X -> mask=%X blendEnable=%d "
                "(rgb=%d a=%d z=%d ztst=%u)",
                topology, blend, depth, cba.colorWriteMask,
                (int)cba.blendEnable, (depth >> 3) & 1, (depth >> 4) & 1,
                (depth >> 2) & 1, depth & 3);

    dyn[0] = VK_DYNAMIC_STATE_VIEWPORT;
    dyn[1] = VK_DYNAMIC_STATE_SCISSOR;
    dyn[2] = VK_DYNAMIC_STATE_BLEND_CONSTANTS;
    dyn[3] = VK_DYNAMIC_STATE_LINE_WIDTH;
    memset(&dsi, 0, sizeof(dsi));
    dsi.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dsi.dynamicStateCount = 4;
    dsi.pDynamicStates = dyn;

    if ((depth >> 9) & 1u) colfmt = VK_FORMAT_R32G32B32A32_SFLOAT;
    memset(&rci, 0, sizeof(rci));
    rci.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rci.colorAttachmentCount = depth & DEPTH_ONLY ? 0u : 1u;
    rci.pColorAttachmentFormats = &colfmt;
    rci.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    cb.attachmentCount = rci.colorAttachmentCount;

    memset(&gp, 0, sizeof(gp));
    gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gp.pNext = &rci;
    gp.stageCount = depth & DEPTH_ONLY ? 1u : 2u;
    gp.pStages = stages;
    gp.pVertexInputState = &vin;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dsi;
    gp.layout = gs_layout;

    u64 compile_start = renderer_speed_enabled() ? vk_mono_ns() : 0;
    VkResult compile_result = vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &pipe);
    if (compile_result != VK_SUCCESS)
        pipe = VK_NULL_HANDLE;
    pthread_mutex_lock(&pipe_lock);
    if (compile_start) {
        speed_pipe_ns += vk_mono_ns() - compile_start;
        speed_pipe_n++;
    }
    own->pipe = pipe;
    own->ready = 1;
    pthread_cond_broadcast(&pipe_cv);
    pthread_mutex_unlock(&pipe_lock);
    return pipe;
}

static const char *pipe_cache_prefix(char *buf, size_t cap) {
    const char *e = getenv("PS2_PIPELINE_CACHE");
    const char *base;
    if (e && *e == '0' && !e[1]) return NULL;
    if (e && *e) { snprintf(buf, cap, "%s", e); return buf; }
    base = SDL_GetBasePath();
    snprintf(buf, cap, "%s" PS2_GAME_PREFIX "pipelines", base ? base : "");
    return buf;
}

static void *pipe_read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    long len;
    void *buf = NULL;
    *n = 0;
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && len < (64l << 20)
        && fseek(f, 0, SEEK_SET) == 0 && (buf = malloc((size_t)len)) != NULL) {
        if (fread(buf, 1, (size_t)len, f) == (size_t)len) *n = (size_t)len;
        else { free(buf); buf = NULL; }
    }
    fclose(f);
    return buf;
}

static void pipe_write_file(const char *path, const void *a, size_t na,
                            const void *b, size_t nb) {
    char tmp[1100];
    FILE *f;
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    f = fopen(tmp, "wb");
    if (!f) return;
    if ((na && fwrite(a, 1, na, f) != na) || (nb && fwrite(b, 1, nb, f) != nb)) {
        fclose(f);
        remove(tmp);
        return;
    }
    fclose(f);
    remove(path);
    rename(tmp, path);
}

/* Shared cache format signature; retain compatibility with existing caches. */
#define PIPE_KEYS_MAGIC "AC5PIPE1"

/* What everybody needs sooner or later, and in about this order.  It is built while the game starts, on a thread of its own: each program for a part of
   gs.frag takes a fifth of a second, a wreck's more than half a second, and the ground nearly two.  A first flight would stand still at its first
   explosion.  What is missing here is built when it is needed, and remembered for the next time. */
#define SHAPE_OF(shape, what, how, blend) ((u32)(shape) << 24 | (u32)(what) << KIND_AT | (how) | (blend))
#define OF(what, how, blend) SHAPE_OF(PS2_VK_TRIANGLES, what, how, blend)
#define LINES_OF(what, how, blend) SHAPE_OF(PS2_VK_LINES, what, how, blend)
#define POINTS_OF(what, how, blend) SHAPE_OF(PS2_VK_POINTS, what, how, blend)
static const struct { u32 blend, depth; } usual[] = {
    /* the opening film and the menus */
    { OF(0, 0, 0x000), 0x119 }, { OF(0, 0, 0x000), 0x01D }, { OF(0, 0, 0x164), 0x019 }, { OF(0, 0, 0x064), 0x119 }, { OF(0, 0, 0x064), 0x01D },
    { OF(0, 0, 0x168), 0x019 }, { OF(0, 0, 0x064), 0x019 }, { OF(0, 0, 0x144), 0x01F }, { OF(0, 0, 0x144), 0x11A }, { OF(0, 0, 0x044), 0x0F9 },
    { OF(0, 0, 0x158), 0x019 }, { OF(0, 0, 0x158), 0x119 }, { OF(0, 0, 0x044), 0x019 }, { OF(0, 0, 0x144), 0x019 }, { OF(0, 0, 0x142), 0x019 },
    { OF(0, 0, 0x042), 0x019 }, { OF(0, 0, 0x044), 0x119 }, { OF(0, 0, 0x144), 0x119 }, { OF(0, 0, 0x048), 0x119 }, { OF(0, 0, 0x048), 0x01D },
    { OF(0, 0, 0x048), 0x019 }, { OF(0, 0, 0x164), 0x119 }, { OF(0, 0, 0x144), 0x01A }, { OF(0, 0, 0x044), 0x0FB }, { OF(0, 0, 0x154), 0x119 },
    { OF(0, 0, 0x000), 0x1006 }, { OF(0, 0, 0x14A), 0x019 }, { OF(0, 0, 0x044), 0x419 }, { OF(0, 0, 0x168), 0x01B }, { OF(0, 0, 0x162), 0x01B },
    { OF(0, 0, 0x062), 0x019 }, { OF(0, 0, 0x062), 0x0F9 }, { OF(0, 0, 0x156), 0x019 }, { OF(0, 0, 0x14A), 0x01B }, { LINES_OF(0, 0, 0x144), 0x01B },
    { OF(CAPTION, 0, 0x109), 0x019 }, { OF(CAPTION, 0, 0x109), 0x01B }, { OF(CAPTION, 0, 0x109), 0x119 },
    /* sky and land */
    { OF(SKY_GRAIN, 0, 0x048), 0x01D }, { OF(SKY_GRAIN, 0, 0x064), 0x01D }, { OF(SKY_GRAIN, 0, 0x148), 0x119 }, { OF(SKY_GRAIN, 0, 0x044), 0x01D },
    { OF(GROUND, IN_HAZE, 0x144), 0x01F }, { OF(GROUND, IN_HAZE, 0x044), 0x01F }, { OF(GROUND, 0, 0x144), 0x01F },
    { OF(0, IN_HAZE, 0x144), 0x01A }, { OF(0, IN_HAZE, 0x144), 0x11A }, { OF(0, IN_HAZE, 0x000), 0x0FA }, { OF(0, PAST_CLOUDS, 0x144), 0x01A },
    /* what is on it, and in the air */
    { OF(0, IN_HAZE | HAS_WALLS, 0x144), 0x01E }, { OF(0, IN_HAZE | HAS_WALLS, 0x144), 0x11F }, { OF(0, IN_HAZE | HAS_WALLS, 0x048), 0x11F },
    { OF(0, IN_HAZE | HAS_WALLS, 0x064), 0x01E }, { OF(0, IN_HAZE | HAS_WALLS, 0x064), 0x11F }, { OF(0, IN_HAZE | HAS_WALLS, 0x058), 0x01E },
    { OF(0, IN_HAZE | HAS_WALLS, 0x158), 0x01E }, { OF(0, IN_HAZE | HAS_WALLS, 0x044), 0x01E }, { OF(0, IN_HAZE | HAS_WALLS, 0x000), 0x01E }, { OF(0, IN_HAZE | HAS_WALLS, 0x000), 0x01F },
    { OF(CRAFT_GLOSS, IN_HAZE | HAS_WALLS, 0x044), 0x01E }, { OF(CRAFT_GLOSS, IN_HAZE | HAS_WALLS, 0x144), 0x01E },
    { OF(CRAFT_PLAIN, IN_HAZE | HAS_WALLS, 0x000), 0x01F }, { OF(CRAFT_PLAIN, IN_HAZE | HAS_WALLS, 0x000), 0x01E }, { OF(CRAFT_PLAIN, IN_HAZE | HAS_WALLS, 0x044), 0x01E },
    { OF(CRAFT_PLAIN, IN_HAZE | HAS_WALLS, 0x144), 0x01E }, { OF(CRAFT_PLAIN, IN_HAZE | HAS_WALLS, 0x064), 0x01E }, { OF(CRAFT_PLAIN, IN_HAZE | HAS_WALLS, 0x058), 0x01E },
    { OF(CRAFT_GLOSS, 0, 0x044), 0x01E }, { OF(CRAFT_GLOSS, 0, 0x144), 0x01E },
    { OF(CRAFT_PLAIN, 0, 0x000), 0x01F }, { OF(CRAFT_PLAIN, 0, 0x044), 0x01E }, { OF(CRAFT_PLAIN, 0, 0x064), 0x01E }, { OF(CRAFT_PLAIN, 0, 0x058), 0x01E },
    /* a fight */
    { OF(EFFECT_SMOKE, 0, 0x144), 0x01B }, { OF(EFFECT_TRAIL, 0, 0x144), 0x01B }, { OF(EFFECT_FIRE, 0, 0x148), 0x01B }, { OF(EFFECT_FIRE, 0, 0x148), 0x11B },
    { OF(EFFECT_SMOKE, PAST_CLOUDS, 0x144), 0x01B }, { OF(EFFECT_TRAIL, PAST_CLOUDS, 0x144), 0x01B }, { OF(EFFECT_FIRE, PAST_CLOUDS, 0x148), 0x01B },
    { OF(TARGET_FRAME, 0, 0x144), 0x019 },
    { LINES_OF(0, PAST_CLOUDS, 0x144), 0x01B }, { LINES_OF(0, PAST_CLOUDS, 0x148), 0x01B }, { LINES_OF(0, 0, 0x048), 0x01B }, { LINES_OF(0, 0, 0x148), 0x11B },
    { POINTS_OF(0, PAST_CLOUDS, 0x144), 0x01B }, { POINTS_OF(0, PAST_CLOUDS, 0x148), 0x01B },
    { OF(CRAFT_WRECK, IN_HAZE, 0x044), 0x01E }, { OF(CRAFT_WRECK, IN_HAZE, 0x064), 0x01E }, { OF(CRAFT_WRECK, IN_HAZE, 0x000), 0x01F },
    { OF(CRAFT_WRECK, 0, 0x044), 0x01E }, { OF(CRAFT_WRECK, 0, 0x064), 0x01E }, { OF(CRAFT_WRECK, 0, 0x000), 0x01F },
    /* only some missions, or only some aircraft.  The ground with houses is the largest of all: before the others it kept the opening film waiting */
    { OF(GROUND, IN_HAZE | HAS_HOUSES, 0x144), 0x01F }, { OF(GROUND, IN_HAZE | HAS_HOUSES, 0x044), 0x01F },
    { OF(0, IN_HAZE | HAS_WALLS, 0x168), 0x01E }, { OF(0, IN_HAZE, 0x064), 0x01E }, { OF(0, 0, 0x044), 0x01D }, { OF(0, 0, 0x000), 0x019 }, { OF(0, 0, 0x058), 0x019 },
    { OF(EFFECT_TRAIL, 0, 0x144), 0x01A }, { OF(EFFECT_FIRE, 0, 0x148), 0x01A },
    { OF(CRAFT_WRECK, IN_HAZE, 0x058), 0x01E }, { OF(CRAFT_WRECK, IN_HAZE, 0x144), 0x01E }, { OF(CRAFT_WRECK, IN_HAZE, 0x000), 0x01E },
    { OF(CRAFT_WRECK, 0, 0x058), 0x01E }, { OF(CRAFT_WRECK, 0, 0x144), 0x01E }, { OF(CRAFT_WRECK, 0, 0x000), 0x01E },
};
#define USUAL ((u32)(sizeof usual / sizeof usual[0]))

static void pipe_cache_open(void) {
    VkPipelineCacheCreateInfo ci;
    VkPhysicalDeviceProperties pr;
    char prefix[1024], path[1100];
    void *data = NULL;
    size_t n = 0;
    memset(&ci, 0, sizeof ci);
    ci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    if (!pipe_cache_prefix(prefix, sizeof prefix)) {
        ps2_log("vk: pipeline cache off (PS2_PIPELINE_CACHE=0)");
        return;
    }
    vkGetPhysicalDeviceProperties(phys, &pr);
    snprintf(path, sizeof path, "%s.cache", prefix);
    data = pipe_read_file(path, &n);
    if (data && n >= 16u + VK_UUID_SIZE) {
        const u8 *p = (const u8 *)data;
        u32 hlen, hver, vendor, device;
        memcpy(&hlen, p, 4); memcpy(&hver, p + 4, 4);
        memcpy(&vendor, p + 8, 4); memcpy(&device, p + 12, 4);
        if (hlen >= 16u + VK_UUID_SIZE && hlen <= n
            && hver == (u32)VK_PIPELINE_CACHE_HEADER_VERSION_ONE
            && vendor == pr.vendorID && device == pr.deviceID
            && !memcmp(p + 16, pr.pipelineCacheUUID, VK_UUID_SIZE)) {
            ci.initialDataSize = n;
            ci.pInitialData = data;
        }
    }
    if (vkCreatePipelineCache(dev, &ci, NULL, &pipe_cache) != VK_SUCCESS) {
        ci.initialDataSize = 0;
        ci.pInitialData = NULL;
        if (vkCreatePipelineCache(dev, &ci, NULL, &pipe_cache) != VK_SUCCESS)
            pipe_cache = VK_NULL_HANDLE;
    }
    ps2_log("vk: pipeline cache %s (%zu bytes from %s)",
            ci.initialDataSize ? "loaded" : "started empty", ci.initialDataSize,
            ci.initialDataSize ? path : "nothing");
    free(data);

    u32 count = 0;
    snprintf(path, sizeof path, "%s.keys", prefix);
    data = pipe_read_file(path, &n);
    if (data && n >= 16u && !memcmp(data, PIPE_KEYS_MAGIC, 8)) memcpy(&count, (const u8 *)data + 8, 4);
    if (count > PIPE_MAX || 16u + (size_t)count * 8u > n) count = 0;
    pipe_warm = (u64 *)malloc((count + USUAL) * sizeof *pipe_warm);
    if (pipe_warm) {
        for (u32 i = 0; i < USUAL; i++) pipe_warm[i] = (u64)usual[i].blend << 16 | usual[i].depth;
        if (count) memcpy(pipe_warm + USUAL, (const u8 *)data + 16, (size_t)count * 8u);
        pipe_warm_n = count + USUAL;
        ps2_log("vk: %u pipeline states to build ahead of use, %u of them from earlier sessions", pipe_warm_n, count);
    }
    free(data);
}

static void *pipe_warm_main(void *arg) {
    (void)arg;
    for (u32 i = 0; i < pipe_warm_n && !__atomic_load_n(&pipe_warm_stop, __ATOMIC_ACQUIRE); i++) {
        const u64 k = pipe_warm[i];
        if (k >> 48) continue;   /* Legacy native mesh pipelines */
        (void)get_pipeline((u32)((k >> 40) & 0xFFu), (u32)((k >> 16) & 0xFFFFFFu),
                           (u32)(k & 0xFFFFu));
        stat_pipe_warm++;
    }
    ps2_log("vk: %llu pipeline states built in advance",
            (unsigned long long)stat_pipe_warm);
    free(pipe_warm);
    __atomic_store_n(&pipe_warm_busy, 0, __ATOMIC_RELEASE);
    return NULL;
}

static void pipe_cache_save(int with_data) {
    char prefix[1024], path[1100];
    size_t n = 0;
    void *data;
    u8 hdr[16];
    u64 *keys;
    u32 count = 0;
    if (!pipe_cache || !pipe_cache_prefix(prefix, sizeof prefix)) return;
    if (with_data && vkGetPipelineCacheData(dev, pipe_cache, &n, NULL) == VK_SUCCESS && n
        && (data = malloc(n)) != NULL) {
        if (vkGetPipelineCacheData(dev, pipe_cache, &n, data) == VK_SUCCESS) {
            snprintf(path, sizeof path, "%s.cache", prefix);
            pipe_write_file(path, data, n, NULL, 0);
        }
        free(data);
    }
    keys = (u64 *)malloc((size_t)(npipes ? npipes : 1u) * 8u);
    if (!keys) return;
    for (u32 i = 0; i < npipes; i++)
        if (pipes[i].pipe) keys[count++] = pipes[i].key;
    memcpy(hdr, PIPE_KEYS_MAGIC, 8);
    memcpy(hdr + 8, &count, 4);
    memset(hdr + 12, 0, 4);
    snprintf(path, sizeof path, "%s.keys", prefix);
    pipe_write_file(path, hdr, sizeof hdr, keys, (size_t)count * 8u);
    free(keys);
    pipe_saved_n = npipes;
    pipe_saved_ns = vk_mono_ns();
}

static VkPresentModeKHR pick_present_mode(void) {
    VkPresentModeKHR modes[16];
    u32 n = 16, i;
    VkPresentModeKHR want = VK_PRESENT_MODE_MAILBOX_KHR;
    const char *e = getenv("PS2_PRESENT_MODE");
    switch (ps2_cfg.present_mode) {
    case PS2_PRESENT_FIFO:         want = VK_PRESENT_MODE_FIFO_KHR; break;
    case PS2_PRESENT_IMMEDIATE:    want = VK_PRESENT_MODE_IMMEDIATE_KHR; break;
    case PS2_PRESENT_FIFO_RELAXED: want = VK_PRESENT_MODE_FIFO_RELAXED_KHR; break;
    default:                       break;
    }
    if (e) {
        if (!strcmp(e, "fifo"))           want = VK_PRESENT_MODE_FIFO_KHR;
        else if (!strcmp(e, "mailbox"))   want = VK_PRESENT_MODE_MAILBOX_KHR;
        else if (!strcmp(e, "immediate")) want = VK_PRESENT_MODE_IMMEDIATE_KHR;
        else if (!strcmp(e, "relaxed"))   want = VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    }
    if (want == VK_PRESENT_MODE_FIFO_KHR
        || vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &n, modes)
           != VK_SUCCESS)
        n = 0;
    for (i = 0; i < n; i++)
        if (modes[i] == want) {
            if (env_present_mode != (int)want) {
                env_present_mode = (int)want;
                ps2_log("vk: present mode %s",
                        want == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX"
                      : want == VK_PRESENT_MODE_IMMEDIATE_KHR ? "IMMEDIATE"
                      : "FIFO_RELAXED");
            }
            return want;
        }
    if (env_present_mode != (int)VK_PRESENT_MODE_FIFO_KHR) {
        env_present_mode = (int)VK_PRESENT_MODE_FIFO_KHR;
        ps2_log("vk: present mode FIFO (vsync)%s",
                want == VK_PRESENT_MODE_FIFO_KHR ? ""
                : " -- the surface does not offer the mode asked for");
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

/* VK_SUBOPTIMAL_KHR: rebuild the swapchain only when the window's size has
   really changed.  Some drivers (AMD on Windows among them) report it on
   every present while nothing changed; rebuilding each time waits for the GPU
   to go idle, which stutters the picture and starves the audio. */
static int swapchain_needs_rebuild(void) {
    static int said;
    VkSurfaceCapabilitiesKHR caps;
    VkExtent2D e;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps) != VK_SUCCESS)
        return 1;
    e = caps.currentExtent;
    if (e.width == 0xFFFFFFFFu) {
        int w = 0, h = 0;
        SDL_GetWindowSizeInPixels(window, &w, &h);
        e.width = (u32)w;
        e.height = (u32)h;
    }
    if (e.width != swap_extent.width || e.height != swap_extent.height) return 1;
    if (!said) {
        said = 1;
        ps2_log("vk: the driver calls the swapchain suboptimal at an unchanged "
                "%ux%u; keeping it", swap_extent.width, swap_extent.height);
    }
    return 0;
}

static int create_swapchain(void) {
    VkSurfaceCapabilitiesKHR caps;
    VkSwapchainCreateInfoKHR ci;
    VkSurfaceFormatKHR fmts[64];
    u32 nf = 64;
    int w = 0, h = 0;

    VKCHK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &caps));
    SDL_GetWindowSizeInPixels(window, &w, &h);
    swap_extent = caps.currentExtent;
    if (swap_extent.width == 0xFFFFFFFFu) {
        swap_extent.width = (u32)w;
        swap_extent.height = (u32)h;
    }
    if (swap_extent.width == 0 || swap_extent.height == 0) return 1;

    VKCHK(vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &nf, fmts));
    swap_format = fmts[0].format;
    for (u32 i = 0; i < nf; i++)
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM) { swap_format = fmts[i].format; break; }

    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = surface;
    ci.minImageCount = caps.minImageCount < FRAMES_IN_FLIGHT + 1u
                     ? FRAMES_IN_FLIGHT + 1u : caps.minImageCount;
    if (caps.maxImageCount && ci.minImageCount > caps.maxImageCount)
        ci.minImageCount = caps.maxImageCount;
    ci.imageFormat = swap_format;
    ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent = swap_extent;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                  | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = pick_present_mode();
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = swapchain;
    {   /* on failure the old swapchain stays usable, and in use */
        VkSwapchainKHR made = VK_NULL_HANDLE;
        VKCHK(vkCreateSwapchainKHR(dev, &ci, NULL, &made));
        swapchain = made;
    }
    if (ci.oldSwapchain) {
        static u32 rebuilds;
        for (u32 i = 0; i < swap_count; i++)
            vkDestroyImageView(dev, swap_views[i], NULL);
        vkDestroySwapchainKHR(dev, ci.oldSwapchain, NULL);
        if (++rebuilds <= 5u || rebuilds % 100u == 0u)
            ps2_log("vk: swapchain rebuilt at %ux%u (%u so far)",
                    swap_extent.width, swap_extent.height, rebuilds);
    }
    swap_count = 8;
    VKCHK(vkGetSwapchainImagesKHR(dev, swapchain, &swap_count, swap_images));
    ps2_ui_swapchain_changed(swap_count);
    for (u32 i = 0; i < swap_count; i++) {
        VkImageViewCreateInfo vi;
        memset(&vi, 0, sizeof(vi));
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = swap_images[i];
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = swap_format;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = 1;
        vi.subresourceRange.layerCount = 1;
        VKCHK(vkCreateImageView(dev, &vi, NULL, &swap_views[i]));
    }
    return 0;
}

static VkResult make_linear_sampler(VkSampler *out, int aniso) {
    VkSamplerCreateInfo sci;
    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.maxLod = 1.0f;
    if (aniso >= 2 && max_aniso >= 2.0f) {
        sci.anisotropyEnable = VK_TRUE;
        sci.maxAnisotropy = (float)aniso < max_aniso ? (float)aniso : max_aniso;
    }
    return vkCreateSampler(dev, &sci, NULL, out);
}

static VkDescriptorSet alloc_set_s(VkImageView view, VkSampler smp) {
    VkDescriptorSetAllocateInfo ai;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDescriptorImageInfo di;
    VkWriteDescriptorSet w;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = despool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &deslayout;
    if (vkAllocateDescriptorSets(dev, &ai, &set) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    memset(&di, 0, sizeof(di));
    di.sampler = smp;
    di.imageView = view;
    di.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    memset(&w, 0, sizeof(w));
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &di;
    vkUpdateDescriptorSets(dev, 1, &w, 0, NULL);
    return set;
}

static VkDescriptorSet alloc_set(VkImageView view) {
    return alloc_set_s(view, sampler);
}

static void rebind_set_s(VkDescriptorSet set, VkImageView view, VkSampler smp) {
    VkDescriptorImageInfo di;
    VkWriteDescriptorSet w;
    if (!set || !view) return;
    memset(&di, 0, sizeof(di));
    di.sampler = smp;
    di.imageView = view;
    di.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    memset(&w, 0, sizeof(w));
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &di;
    vkUpdateDescriptorSets(dev, 1, &w, 0, NULL);
}

static void rebind_set(VkDescriptorSet set, VkImageView view) {
    rebind_set_s(set, view, sampler);
}

/* Render targets (the frame, its snapshot) are shown or read back as flat
   2-D images; anisotropic filtering there only smears the picture. */
static VkDescriptorSet alloc_rt_set(VkImageView view) {
    return alloc_set_s(view, sampler_flat);
}

static void rebind_rt_set(VkDescriptorSet set, VkImageView view) {
    rebind_set_s(set, view, sampler_flat);
}

static void apply_sampler_settings(void) {
    VkSampler fresh, old = sampler;
    if (ps2_cfg.anisotropy == sampler_aniso) return;
    if (make_linear_sampler(&fresh, ps2_cfg.anisotropy) != VK_SUCCESS) return;
    vkDeviceWaitIdle(dev);
    sampler = fresh;
    sampler_aniso = ps2_cfg.anisotropy;
    rebind_set(blank_set, blank_view);
    /* replacement textures with a mip chain keep sampler_mip */
    for (u32 i = 0; i < ntextures && i < VK_MAX_TEXTURES; i++)
        if (textures[i].levels <= 1u) rebind_set(textures[i].set, textures[i].view);
    vkDestroySampler(dev, old, NULL);
    ps2_log("vk: anisotropic filtering %dx", sampler_aniso >= 2 ? sampler_aniso : 0);
}

static void destroy_target_images(vk_target *t) {
    if (t->snap) {
        vkDestroyImageView(dev, t->sview, NULL);
        vkDestroyImage(dev, t->snap, NULL);
        vkFreeMemory(dev, t->smem, NULL);
    }
    if (t->cview) vkDestroyImageView(dev, t->cview, NULL);
    if (t->color) vkDestroyImage(dev, t->color, NULL);
    if (t->cmem)  vkFreeMemory(dev, t->cmem, NULL);
    if (t->dview) vkDestroyImageView(dev, t->dview, NULL);
    if (t->depth) vkDestroyImage(dev, t->depth, NULL);
    if (t->dmem)  vkFreeMemory(dev, t->dmem, NULL);
    if (t->fview) vkDestroyImageView(dev, t->fview, NULL);
    if (t->fimg)  vkDestroyImage(dev, t->fimg, NULL);
    if (t->fmem)  vkFreeMemory(dev, t->fmem, NULL);
    t->fimg = VK_NULL_HANDLE;
    t->fmem = VK_NULL_HANDLE;
    t->fview = VK_NULL_HANDLE;
    t->flayout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->snap = t->color = t->depth = VK_NULL_HANDLE;
    t->smem = t->cmem = t->dmem = VK_NULL_HANDLE;
    t->sview = t->cview = t->dview = VK_NULL_HANDLE;
    t->created = 0;
}

static int create_target(vk_target *t) {
    u32 iw = rt_w * rt_scale, ih = rt_h * rt_scale;
    if (t->created) return 0;
    if (make_image(iw, ih, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                   | VK_IMAGE_USAGE_SAMPLED_BIT
                   | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                   | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT,
                   &t->color, &t->cmem, &t->cview) != 0) {
        destroy_target_images(t);
        return -1;
    }
    if (make_image(iw, ih, VK_FORMAT_D32_SFLOAT,
                   VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT
                   | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                   | VK_IMAGE_USAGE_TRANSFER_DST_BIT
                   | VK_IMAGE_USAGE_SAMPLED_BIT,
                   VK_IMAGE_ASPECT_DEPTH_BIT,
                   &t->depth, &t->dmem, &t->dview) != 0) {
        destroy_target_images(t);
        return -1;
    }
    if (t->set) rebind_rt_set(t->set, t->cview);
    else t->set = alloc_rt_set(t->cview);
    if (t->dset) rebind_set_s(t->dset, t->dview, sampler_point);
    else t->dset = alloc_set_s(t->dview, sampler_point);
    t->snap = VK_NULL_HANDLE;
    t->snap_valid = 0;
    t->snap_ever = 0;
    t->sdx0 = (s32)rt_w; t->sdy0 = (s32)rt_h;
    t->sdx1 = 0; t->sdy1 = 0;
    t->slayout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->created = 1;
    t->drawn = 0;
    t->dclear = 0;
    t->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->dlayout = VK_IMAGE_LAYOUT_UNDEFINED;
    return 0;
}

static void copy_target_pictures(const vk_target *old, u32 ow, u32 oh, u32 os) {
    static const VkImageSubresourceRange crange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    static const VkImageSubresourceRange drange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1 };
    VkCommandBufferAllocateInfo ai;
    VkCommandBufferBeginInfo bi;
    VkSubmitInfo si;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    u32 i;
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = cmdpool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(dev, &ai, &cmd) != VK_SUCCESS) return;
    memset(&bi, 0, sizeof bi);
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) goto done;
    for (i = 0; i < RT_SLOTS; i++) {
        const vk_target *o = &old[i];
        vk_target *t = &rts[i];
        VkImageBlit b;
        if (!o->created || !t->created || !o->drawn
            || o->layout == VK_IMAGE_LAYOUT_UNDEFINED)
            continue;
        memset(&b, 0, sizeof b);
        b.srcSubresource.layerCount = 1;
        b.srcOffsets[1].x = (s32)(ow * os);
        b.srcOffsets[1].y = (s32)(oh * os);
        b.srcOffsets[1].z = 1;
        b.dstSubresource.layerCount = 1;
        b.dstOffsets[1].x = (s32)(ow * rt_scale);
        b.dstOffsets[1].y = (s32)(oh * rt_scale);
        b.dstOffsets[1].z = 1;
        {
            VkClearColorValue black;
            memset(&black, 0, sizeof black);
            b.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
                    VK_PIPELINE_STAGE_2_CLEAR_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT);
            vkCmdClearColorImage(cmd, t->color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                 &black, 1, &crange);
            barrier(cmd, o->color, VK_IMAGE_ASPECT_COLOR_BIT,
                    o->layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            vkCmdBlitImage(cmd, o->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           t->color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &b, VK_FILTER_LINEAR);
            barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT);
            t->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            t->drawn = 1;
        }
        if (depth_blit_ok && o->dlayout != VK_IMAGE_LAYOUT_UNDEFINED) {
            VkClearDepthStencilValue far_plane;
            memset(&far_plane, 0, sizeof far_plane);
            b.srcSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            barrier(cmd, t->depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                    VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
                    VK_PIPELINE_STAGE_2_CLEAR_BIT | VK_PIPELINE_STAGE_2_BLIT_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT);
            vkCmdClearDepthStencilImage(cmd, t->depth,
                                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        &far_plane, 1, &drange);
            barrier(cmd, o->depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                    o->dlayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                    VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
            vkCmdBlitImage(cmd, o->depth, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           t->depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &b, VK_FILTER_NEAREST);
            barrier(cmd, t->depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
            t->dlayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
        } else {
            t->dclear = 1;
        }
    }
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) goto done;
    memset(&si, 0, sizeof si);
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    if (vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE) == VK_SUCCESS)
        vkQueueWaitIdle(queue);
done:
    vkFreeCommandBuffers(dev, cmdpool, 1, &cmd);
}

static int create_targets(u32 w, u32 h, u32 scale) {
    static vk_target old[RT_SLOTS];
    u32 ow = rt_w, oh = rt_h, os = rt_scale, i, k;
    if (w < 64) w = 64;
    if (h < 64) h = 64;
    if (w > RT_MAX) w = RT_MAX;
    if (h > RT_MAX) h = RT_MAX;
    if (w < rt_w) w = rt_w;
    if (h < rt_h) h = rt_h;
    if (scale < 1) scale = 1;
    if (rts[0].created && w == rt_w && h == rt_h && scale == rt_scale) return 0;
    if (!rts[0].created) {
        rt_w = w;
        rt_h = h;
        rt_scale = scale;
        if (create_target(&rts[0]) == 0) return 0;
        rt_scale = os;
        scale_failed = scale;
        return -1;
    }
    vkDeviceWaitIdle(dev);
    memcpy(old, rts, sizeof old);
    for (i = 0; i < RT_SLOTS; i++) {
        memset(&rts[i], 0, sizeof rts[i]);
        rts[i].set = old[i].set;
        rts[i].dset = old[i].dset;
        rts[i].sset = old[i].sset;
        rts[i].fset = old[i].fset;
    }
    rt_w = w;
    rt_h = h;
    rt_scale = scale;
    for (i = 0; i < RT_SLOTS; i++)
        if (old[i].created && create_target(&rts[i]) != 0) break;
    if (i < RT_SLOTS) {
        for (k = 0; k < RT_SLOTS; k++) destroy_target_images(&rts[k]);
        memcpy(rts, old, sizeof rts);
        rt_w = ow;
        rt_h = oh;
        rt_scale = os;
        for (k = 0; k < RT_SLOTS; k++) {
            if (!rts[k].created) continue;
            rebind_rt_set(rts[k].set, rts[k].cview);
            rebind_set_s(rts[k].dset, rts[k].dview, sampler_point);
            if (rts[k].snap) rebind_rt_set(rts[k].sset, rts[k].sview);
            if (rts[k].fimg) rebind_set_s(rts[k].fset, rts[k].fview, sampler_point);
        }
        scale_failed = scale;
        ps2_log("vk: render targets of %ux%u at %ux do not fit; staying at %ux",
                w, h, scale, os);
        return -1;
    }
    copy_target_pictures(old, ow, oh, os);
    for (i = 0; i < RT_SLOTS; i++) destroy_target_images(&old[i]);
    ps2_log("vk: render targets %ux%u at %ux internal resolution (%ux%u images)",
            rt_w, rt_h, rt_scale, rt_w * rt_scale, rt_h * rt_scale);
    return 0;
}

/* The driver version the way its vendor prints it, for bug reports. */
static const char *driver_version_text(const VkPhysicalDeviceProperties *pr) {
    static char buf[48];
    u32 v = pr->driverVersion;
    if (pr->vendorID == 0x10DE)        /* NVIDIA: 10.8.8.6 */
        snprintf(buf, sizeof buf, "%u.%u", v >> 22, (v >> 14) & 0xFFu);
    else if (pr->vendorID == 0x8086)   /* Intel on Windows: 18.14 */
        snprintf(buf, sizeof buf, "%u.%u", v >> 14, v & 0x3FFFu);
    else
        snprintf(buf, sizeof buf, "%u.%u.%u", VK_VERSION_MAJOR(v),
                 VK_VERSION_MINOR(v), VK_VERSION_PATCH(v));
    return buf;
}

/* NULL when the device can run the renderer, else the reason it cannot. */
static const char *device_unusable(VkPhysicalDevice d, const VkPhysicalDeviceProperties *pr) {
    VkPhysicalDeviceVulkan13Features f13;
    VkPhysicalDeviceFeatures2 f2;
    VkQueueFamilyProperties qp[16];
    VkExtensionProperties ext[256];
    u32 nq = 16, ne = 256, i;
    int present = 0, swap = 0;
    if (pr->apiVersion < VK_API_VERSION_1_3) return "driver offers Vulkan below 1.3";
    memset(&f13, 0, sizeof f13);
    f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    memset(&f2, 0, sizeof f2);
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f2.pNext = &f13;
    vkGetPhysicalDeviceFeatures2(d, &f2);
    if (!f13.dynamicRendering || !f13.synchronization2)
        return "no dynamic rendering or synchronization2";
    if (!f2.features.dualSrcBlend) return "no dual-source blending";
    if (vkEnumerateDeviceExtensionProperties(d, NULL, &ne, ext) < 0) ne = 0;
    for (i = 0; i < ne; i++)
        if (!strcmp(ext[i].extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME)) swap = 1;
    if (!swap) return "no swapchain support";
    vkGetPhysicalDeviceQueueFamilyProperties(d, &nq, qp);
    for (i = 0; i < nq && !present; i++) {
        VkBool32 ok = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(d, i, surface, &ok);
        present = (qp[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && ok;
    }
    if (!present) return "cannot draw to this window";
    return NULL;
}

static int vk_init(void) {
    VkApplicationInfo app;
    VkInstanceCreateInfo ici;
    VkDeviceCreateInfo dci;
    VkDeviceQueueCreateInfo qci;
    VkPhysicalDeviceVulkan13Features f13;
    VkPhysicalDeviceFeatures2 f2;
    VkPhysicalDevice devs[16];
    u32 ndev = 16, nq;
    int phys_discrete = 0, want_gpu;
    VkQueueFamilyProperties qprops[16];
    const char *const *sdl_exts;
    Uint32 nsdl = 0;
    const char *dev_exts[1] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    float prio = 1.0f;
    VkDescriptorPoolSize psz;
    VkDescriptorPoolCreateInfo pci;
    VkDescriptorSetLayoutBinding dlb;
    VkDescriptorSetLayoutCreateInfo dlc;
    VkPushConstantRange pcr;
    VkPipelineLayoutCreateInfo plc;
    VkSamplerCreateInfo sci;
    VkCommandPoolCreateInfo cpi;
    VkCommandBufferAllocateInfo cbi;
    char spv[1280];
    const char *base = getenv("PS2_SHADER_DIR");
    char basebuf[1024];
    if (!base) base = shader_dir(basebuf, sizeof basebuf);

    memset(&app, 0, sizeof(app));
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "ps2recomp";
    app.apiVersion = VK_API_VERSION_1_3;

    sdl_exts = SDL_Vulkan_GetInstanceExtensions(&nsdl);
    if (!sdl_exts) { ps2_log("vk: SDL has no Vulkan extensions"); return -1; }

    memset(&ici, 0, sizeof(ici));
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = nsdl;
    ici.ppEnabledExtensionNames = sdl_exts;
    VKCHK(vkCreateInstance(&ici, NULL, &inst));

    if (!SDL_Vulkan_CreateSurface(window, inst, NULL, &surface)) {
        ps2_log("vk: SDL_Vulkan_CreateSurface: %s", SDL_GetError());
        return -1;
    }

    VKCHK(vkEnumeratePhysicalDevices(inst, &ndev, devs));
    /* Take a discrete GPU that meets every requirement, else any other that
       does.  A laptop's discrete GPU may lack Vulkan 1.3 or be unable to
       present to the window; the integrated one must then be used rather
       than giving up. */
    phys = VK_NULL_HANDLE;
    {   const char *e = getenv("PS2_GPU");   /* force GPU n of the list below */
        want_gpu = e && *e ? atoi(e) : -1; }
    for (u32 i = 0; i < ndev; i++) {
        VkPhysicalDeviceProperties pr;
        const char *why;
        int discrete;
        vkGetPhysicalDeviceProperties(devs[i], &pr);
        why = device_unusable(devs[i], &pr);
        discrete = pr.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
        ps2_log("vk: GPU %u: %s (API %u.%u, %s)%s%s", i, pr.deviceName,
                VK_VERSION_MAJOR(pr.apiVersion), VK_VERSION_MINOR(pr.apiVersion),
                discrete ? "discrete" : "not discrete",
                why ? " -- unusable: " : "", why ? why : "");
        if (why) continue;
        if (want_gpu >= 0 && (int)i != want_gpu) continue;
        if (phys == VK_NULL_HANDLE || (discrete && !phys_discrete)) {
            phys = devs[i];
            phys_discrete = discrete;
        }
    }
    if (!phys) {
        ps2_log("vk: no GPU meets the requirements (Vulkan 1.3, dynamic rendering, "
                "synchronization2, dual-source blending, a queue that can draw to "
                "the window); update the graphics driver");
        return -1;
    }
    {
        VkPhysicalDeviceProperties pr;
        vkGetPhysicalDeviceProperties(phys, &pr);
        gpu_timestamp_period = pr.limits.timestampPeriod;
        max_aniso = pr.limits.maxSamplerAnisotropy;
        max_layers = pr.limits.maxImageArrayLayers;
        max_image_dim = pr.limits.maxImageDimension2D;
        max_line_width = pr.limits.lineWidthRange[1];
        max_point_size = pr.limits.pointSizeRange[1];
        snprintf(gpu_name, sizeof gpu_name, "%s", pr.deviceName);
        ps2_log("vk: %s (API %u.%u.%u, vendor %04X device %04X, driver %s)",
                pr.deviceName,
                VK_VERSION_MAJOR(pr.apiVersion), VK_VERSION_MINOR(pr.apiVersion),
                VK_VERSION_PATCH(pr.apiVersion), pr.vendorID, pr.deviceID,
                driver_version_text(&pr));
    }
    vkGetPhysicalDeviceMemoryProperties(phys, &memprops);

    nq = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(phys, &nq, qprops);
    qfamily = 0xFFFFFFFFu;
    for (u32 i = 0; i < nq; i++) {
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(phys, i, surface, &present);
        if ((qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
            qfamily = i;
            break;
        }
    }
    if (qfamily == 0xFFFFFFFFu) { ps2_log("vk: no graphics+present queue"); return -1; }

    gpu_timestamp_bits = qprops[qfamily].timestampValidBits;
    if (renderer_speed_enabled())
        ps2_log("gpu-speed: timestamps %s, valid_bits=%u period_ns=%.6f; queried after existing frame fences",
            gpu_timestamp_bits ? "enabled" : "unsupported", gpu_timestamp_bits, gpu_timestamp_period);
    memset(&f13, 0, sizeof(f13));
    f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    f13.dynamicRendering = VK_TRUE;
    f13.synchronization2 = VK_TRUE;
    memset(&f2, 0, sizeof(f2));
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f2.pNext = &f13;
    {
        VkPhysicalDeviceFeatures supported;
        vkGetPhysicalDeviceFeatures(phys, &supported);
        if (!supported.dualSrcBlend) {
            ps2_log("vk: dual-source blending is required for GS framebuffer alpha");
            return -1;
        }
        f2.features.dualSrcBlend = VK_TRUE;
        if (supported.samplerAnisotropy) f2.features.samplerAnisotropy = VK_TRUE;
        else max_aniso = 0.0f;
        if (supported.wideLines) f2.features.wideLines = VK_TRUE;
        else max_line_width = 1.0f;
        if (supported.largePoints) f2.features.largePoints = VK_TRUE;
        else max_point_size = 1.0f;
        if (max_line_width < 1.0f) max_line_width = 1.0f;
        if (max_point_size < 1.0f) max_point_size = 1.0f;
    }
    {
        VkFormatProperties fp;
        VkFormatFeatureFlags need = VK_FORMAT_FEATURE_BLIT_SRC_BIT
                                  | VK_FORMAT_FEATURE_BLIT_DST_BIT;
        vkGetPhysicalDeviceFormatProperties(phys, VK_FORMAT_D32_SFLOAT, &fp);
        depth_blit_ok = (fp.optimalTilingFeatures & need) == need;
        ps2_log("vk: internal resolution: images up to %u px, lines up to %.1f px "
                "wide, points up to %.1f px, depth %s on a rebuild",
                max_image_dim, (double)max_line_width, (double)max_point_size,
                depth_blit_ok ? "kept" : "cleared");
    }

    memset(&qci, 0, sizeof(qci));
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = qfamily;
    qci.queueCount = 1;
    qci.pQueuePriorities = &prio;

    memset(&dci, 0, sizeof(dci));
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &f2;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = 1;
    dci.ppEnabledExtensionNames = dev_exts;
    VKCHK(vkCreateDevice(phys, &dci, NULL, &dev));
    vkGetDeviceQueue(dev, qfamily, 0, &queue);
    pipe_cache_open();

    if (create_swapchain() < 0) return -1;

    memset(&cpi, 0, sizeof(cpi));
    cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpi.queueFamilyIndex = qfamily;
    VKCHK(vkCreateCommandPool(dev, &cpi, NULL, &cmdpool));

    psz.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    psz.descriptorCount = 2u * VK_MAX_TEXTURES + RT_SLOTS * 3u + 32u;
    {
        memset(&pci, 0, sizeof(pci));
        pci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        pci.maxSets = 2u * VK_MAX_TEXTURES + RT_SLOTS * 3u + 32u;
        pci.poolSizeCount = 1;
        pci.pPoolSizes = &psz;
        VKCHK(vkCreateDescriptorPool(dev, &pci, NULL, &despool));
    }

    memset(&dlb, 0, sizeof(dlb));
    dlb.binding = 0;
    dlb.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    dlb.descriptorCount = 1;
    dlb.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    memset(&dlc, 0, sizeof(dlc));
    dlc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dlc.bindingCount = 1;
    dlc.pBindings = &dlb;
    VKCHK(vkCreateDescriptorSetLayout(dev, &dlc, NULL, &deslayout));
    {   VkDescriptorSetLayoutBinding all[7];        /* the values of the scene, two maps (sea.glsl), the ground from close by, and three of the woods around the camera (ground.glsl) */
        VkDescriptorPoolSize room[2];
        for (u32 k = 0; k < 7u; k++) {
            all[k] = dlb;
            all[k].binding = k;
        }
        all[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        dlc.bindingCount = 7;
        dlc.pBindings = all;
        VKCHK(vkCreateDescriptorSetLayout(dev, &dlc, NULL, &sealayout));
        room[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        room[0].descriptorCount = 4 * FRAMES_IN_FLIGHT;
        room[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        room[1].descriptorCount = 24 * FRAMES_IN_FLIGHT;
        pci.maxSets = 4 * FRAMES_IN_FLIGHT;
        pci.poolSizeCount = 2;
        pci.pPoolSizes = room;
        VKCHK(vkCreateDescriptorPool(dev, &pci, NULL, &seapool));
    }

    pcr.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcr.offset = 0;
    pcr.size = PUSH_MOST;
    memset(&plc, 0, sizeof(plc));
    plc.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    {   VkDescriptorSetLayout sl[6];
        sl[0] = deslayout; sl[1] = deslayout;
        sl[2] = sealayout;   /* the modern sea (sea.glsl) */
        sl[3] = deslayout;   /* render target holding a CLUT (gs.frag clutrt) */
        sl[4] = deslayout;   /* the clouds, or how bright it is around each place (around.frag) */
        sl[5] = deslayout;   /* the sky without meteors (cloud.frag) */
        plc.setLayoutCount = 6;
        plc.pSetLayouts = sl;
        plc.pushConstantRangeCount = 1;
        plc.pPushConstantRanges = &pcr;
        VKCHK(vkCreatePipelineLayout(dev, &plc, NULL, &gs_layout));
    }
    plc.setLayoutCount = 1;
    plc.pSetLayouts = &deslayout;
    pcr.size = sizeof(present_push);
    pcr.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VKCHK(vkCreatePipelineLayout(dev, &plc, NULL, &present_layout));

    memset(&sci, 0, sizeof(sci));
    sci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sci.magFilter = VK_FILTER_LINEAR;
    sci.minFilter = VK_FILTER_LINEAR;
    sci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sci.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sci.maxLod = 1.0f;
    sci.magFilter = VK_FILTER_NEAREST;
    sci.minFilter = VK_FILTER_NEAREST;
    VKCHK(vkCreateSampler(dev, &sci, NULL, &sampler_point));
    VKCHK(make_linear_sampler(&sampler, ps2_cfg.anisotropy));
    sampler_aniso = ps2_cfg.anisotropy;
    VKCHK(make_linear_sampler(&sampler_flat, 0));
    {   VkSamplerCreateInfo ms;
        memset(&ms, 0, sizeof(ms));
        ms.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        ms.magFilter = VK_FILTER_LINEAR;
        ms.minFilter = VK_FILTER_LINEAR;
        ms.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        ms.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ms.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ms.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        ms.maxLod = VK_LOD_CLAMP_NONE;
        if (max_aniso >= 2.0f) {
            float want = ps2_cfg.anisotropy >= 2 ? (float)ps2_cfg.anisotropy : 16.0f;
            ms.anisotropyEnable = VK_TRUE;
            ms.maxAnisotropy = want < max_aniso ? want : max_aniso;
        }
        VKCHK(vkCreateSampler(dev, &ms, NULL, &sampler_mip));
        ms.addressModeU = ms.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        VKCHK(vkCreateSampler(dev, &ms, NULL, &land_sampler));
        ms.anisotropyEnable = VK_FALSE;
        VKCHK(vkCreateSampler(dev, &ms, NULL, &light_sampler));
    }

    snprintf(spv, sizeof(spv), "%s/gs.vert.spv", base);
    gs_vs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/gs.frag.spv", base);
    gs_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/present.vert.spv", base);
    present_vs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/present.frag.spv", base);
    present_fs = load_spv(spv);
    if (!gs_vs || !gs_fs || !present_vs || !present_fs) {
        ps2_log("vk: shader modules missing (looked in '%s')", base);
        return -1;
    }
    snprintf(spv, sizeof(spv), "%s/gs_zcopy.frag.spv", base);
    gs_zfs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/gs_town.frag.spv", base);
    gs_town_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/colclip.frag.spv", base);
    colclip_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/light.frag.spv", base);
    light_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/around.frag.spv", base);
    around_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/contact.frag.spv", base);
    contact_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/sea.frag.spv", base);
    sea_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/land.vert.spv", base);
    land_vs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/land.frag.spv", base);
    land_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/trees.vert.spv", base);
    trees_vs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/trees.frag.spv", base);
    trees_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/grow.frag.spv", base);
    grow_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/close.frag.spv", base);
    close_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/flame.vert.spv", base);
    flame_vs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/flame.frag.spv", base);
    flame_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/puff.vert.spv", base);
    puff_vs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/puff.frag.spv", base);
    puff_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/cloud.frag.spv", base);
    cloud_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/cloud_mix.frag.spv", base);
    cloud_mix_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/cloud_way.frag.spv", base);
    cloud_way_fs = load_spv(spv);
    snprintf(spv, sizeof(spv), "%s/scene_depth.frag.spv", base);
    zscene_fs = load_spv(spv);
    zcopy_ok = gs_zfs != VK_NULL_HANDLE;
    {   VkFormatProperties fp;
        VkFormatFeatureFlags need = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT
                                  | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT
                                  | VK_FORMAT_FEATURE_BLIT_DST_BIT
                                  | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        vkGetPhysicalDeviceFormatProperties(phys, VK_FORMAT_R32G32B32A32_SFLOAT, &fp);
        colclip_ok = colclip_fs != VK_NULL_HANDLE
                  && (fp.optimalTilingFeatures & need) == need;
        if (!colclip_ok)
            ps2_log("vk: wrapping blends will clamp -- %s",
                    colclip_fs ? "the device cannot blend into RGBA32F"
                               : "colclip.frag.spv is missing");
    }

    memset(&cbi, 0, sizeof(cbi));
    cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbi.commandPool = cmdpool;
    cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbi.commandBufferCount = 1;
    for (u32 i = 0; i < FRAMES_IN_FLIGHT; i++) {
        VkSemaphoreCreateInfo si;
        VkFenceCreateInfo fi;
        VKCHK(vkAllocateCommandBuffers(dev, &cbi, &frames[i].cmd));
        memset(&si, 0, sizeof(si));
        si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VKCHK(vkCreateSemaphore(dev, &si, NULL, &frames[i].acquired));
        VKCHK(vkCreateSemaphore(dev, &si, NULL, &frames[i].rendered));
        if (i == 0)
            for (u32 k = 0; k < 8u; k++)
                VKCHK(vkCreateSemaphore(dev, &si, NULL, &swap_rendered[k]));
        memset(&fi, 0, sizeof(fi));
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        VKCHK(vkCreateFence(dev, &fi, NULL, &frames[i].fence));
        if (renderer_speed_enabled() && gpu_timestamp_bits) {
            VkQueryPoolCreateInfo qi = {0};
            qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
            qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qi.queryCount = 3;
            if (vkCreateQueryPool(dev, &qi, NULL, &frames[i].timing_queries) != VK_SUCCESS)
                ps2_log("gpu-speed: timestamp query allocation failed; host timing remains available");
        }

        if (make_buffer((VkDeviceSize)VK_MAX_VERTS * sizeof(ps2_vk_vertex),
                        VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                        | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                        &frames[i].vbuf, &frames[i].vmem, &frames[i].vptr) != 0)
            return -1;
        if (make_buffer(16u << 20, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                        | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                        &frames[i].sbuf, &frames[i].smem, &frames[i].sptr) != 0)
            return -1;
        frames[i].staging_capacity = 16u << 20;
        for (u32 k = 0; k < 2u; k++) {
            vk_frame *fr = k ? &right_half[i] : &frames[i];
            VkDescriptorSetAllocateInfo ai;
            VkDescriptorBufferInfo bi;
            VkWriteDescriptorSet w;
            if (make_buffer(sizeof(scene_uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                            | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &fr->sea_buf, &fr->sea_mem, &fr->sea_ptr) != 0)
                return -1;
            memset(fr->sea_ptr, 0, sizeof(scene_uniform));
            memset(&ai, 0, sizeof ai);
            ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            ai.descriptorPool = seapool;
            ai.descriptorSetCount = 1;
            ai.pSetLayouts = &sealayout;
            VKCHK(vkAllocateDescriptorSets(dev, &ai, &fr->sea_set));
            memset(&bi, 0, sizeof bi);
            bi.buffer = fr->sea_buf;
            bi.range = sizeof(scene_uniform);
            memset(&w, 0, sizeof w);
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = fr->sea_set;
            w.descriptorCount = 1;
            w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w.pBufferInfo = &bi;
            vkUpdateDescriptorSets(dev, 1, &w, 0, NULL);
            if (make_buffer(sizeof(ps2_cloud_uniform), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                            | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &fr->cloud_buf, &fr->cloud_mem, &fr->cloud_ptr) != 0)
                return -1;
            VKCHK(vkAllocateDescriptorSets(dev, &ai, &fr->cloud_set));
            bi.buffer = fr->cloud_buf;
            bi.range = sizeof(ps2_cloud_uniform);
            w.dstSet = fr->cloud_set;
            vkUpdateDescriptorSets(dev, 1, &w, 0, NULL);
            if (make_buffer(WOODS_SIDE * WOODS_SIDE * 4u, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &fr->woods_buf, &fr->woods_mem, &fr->woods_ptr) != 0)
                return -1;
        }
    }

    if (make_image(1, 1, VK_FORMAT_R8G8B8A8_UNORM,
                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT,
                   &blank_img, &blank_mem, &blank_view) != 0) return -1;
    blank_set = alloc_set(blank_view);
    {   VkImageViewCreateInfo vi;
        memset(&vi, 0, sizeof vi);
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = blank_img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        vi.format = VK_FORMAT_R8G8B8A8_UNORM;
        vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        vi.subresourceRange.levelCount = vi.subresourceRange.layerCount = 1;
        VKCHK(vkCreateImageView(dev, &vi, NULL, &blank_layers));
    }

    {
        u32 s;
        auto_scale_target = (swap_extent.height + 447u) / 448u;
        s = choose_scale(rt_w, rt_h);
        if (create_targets(rt_w, rt_h, s) != 0
            && (s == 1u || create_targets(rt_w, rt_h, 1u) != 0))
            return -1;
    }
    depth_capacity = (VkDeviceSize)4096 * 4096 * 4;
    if (want_depth_dump()
        && make_buffer(depth_capacity,
                       VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                       | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                       &depth_buf, &depth_mem, &depth_ptr) != 0) return -1;
    if (make_buffer((VkDeviceSize)4096 * 4096 * 4,
                    VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                    | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &swap_buf, &swap_mem, &swap_ptr) != 0) return -1;

    {
        VkPipelineShaderStageCreateInfo st[2];
        VkPipelineVertexInputStateCreateInfo vin;
        VkPipelineInputAssemblyStateCreateInfo ia;
        VkPipelineViewportStateCreateInfo vp;
        VkPipelineRasterizationStateCreateInfo rs;
        VkPipelineMultisampleStateCreateInfo ms;
        VkPipelineColorBlendAttachmentState cba;
        VkPipelineColorBlendStateCreateInfo cb;
        VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT,
                                  VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dsi;
        VkPipelineRenderingCreateInfo rci;
        VkGraphicsPipelineCreateInfo gp;

        memset(st, 0, sizeof(st));
        st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        st[0].module = present_vs;
        st[0].pName = "main";
        st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        st[1].module = present_fs;
        st[1].pName = "main";
        memset(&vin, 0, sizeof(vin));
        vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        memset(&ia, 0, sizeof(ia));
        ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        memset(&vp, 0, sizeof(vp));
        vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vp.viewportCount = 1;
        vp.scissorCount = 1;
        memset(&rs, 0, sizeof(rs));
        rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1.0f;
        memset(&ms, 0, sizeof(ms));
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        memset(&cba, 0, sizeof(cba));
        cba.colorWriteMask = 0xF;
        memset(&cb, 0, sizeof(cb));
        cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;
        memset(&dsi, 0, sizeof(dsi));
        dsi.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dsi.dynamicStateCount = 2;
        dsi.pDynamicStates = dyn;
        memset(&rci, 0, sizeof(rci));
        rci.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        rci.colorAttachmentCount = 1;
        rci.pColorAttachmentFormats = &swap_format;
        memset(&gp, 0, sizeof(gp));
        gp.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gp.pNext = &rci;
        gp.stageCount = 2;
        gp.pStages = st;
        gp.pVertexInputState = &vin;
        gp.pInputAssemblyState = &ia;
        gp.pViewportState = &vp;
        gp.pRasterizationState = &rs;
        gp.pMultisampleState = &ms;
        gp.pColorBlendState = &cb;
        gp.pDynamicState = &dsi;
        gp.layout = present_layout;
        VKCHK(vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                        &present_pipe));

        if (colclip_ok) {
            VkPipelineDepthStencilStateCreateInfo ds;
            VkFormat rgba8 = VK_FORMAT_R8G8B8A8_UNORM;
            memset(&ds, 0, sizeof(ds));
            ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            ds.maxDepthBounds = 1.0f;
            st[1].module = colclip_fs;
            rci.pColorAttachmentFormats = &rgba8;
            rci.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
            gp.pDepthStencilState = &ds;
            if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                          &colclip_pipe) != VK_SUCCESS) {
                colclip_ok = 0;
                ps2_log("vk: wrapping blends will clamp -- resolve pipeline failed");
            }
        }
        if (light_fs && around_fs && sea_fs) {
            VkPipelineDepthStencilStateCreateInfo ds;
            VkFormat rgba8 = VK_FORMAT_R8G8B8A8_UNORM, half = VK_FORMAT_R16G16B16A16_SFLOAT, whole = VK_FORMAT_R32G32B32A32_SFLOAT;
            st[1].module = light_fs;
            rci.pColorAttachmentFormats = &rgba8;
            rci.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
            gp.pDepthStencilState = NULL;
            gp.layout = gs_layout;
            light_ok = vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                                 &light_pipe) == VK_SUCCESS;
            st[1].module = around_fs;
            rci.pColorAttachmentFormats = &half;
            if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                          &around_pipe) != VK_SUCCESS) light_ok = 0;
            rci.pColorAttachmentFormats = &rgba8;
            memset(&ds, 0, sizeof(ds));
            ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
            ds.maxDepthBounds = 1.0f;
            ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
            ds.depthCompareOp = VK_COMPARE_OP_ALWAYS;
            st[1].module = sea_fs;
            rci.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
            gp.pDepthStencilState = &ds;
            cba.blendEnable = VK_TRUE;
            cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
            cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
            cba.colorBlendOp = VK_BLEND_OP_ADD;
            cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
            cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
            cba.alphaBlendOp = VK_BLEND_OP_ADD;
            cba.colorWriteMask = 0x7;
            if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                          &sea_pipe) != VK_SUCCESS) light_ok = 0;
            if (light_ok && flame_vs && flame_fs) {     /* it looks at the depth by itself */
                ds.depthTestEnable = ds.depthWriteEnable = VK_FALSE;
                st[0].module = flame_vs;
                st[1].module = flame_fs;
                if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &flame_pipe) != VK_SUCCESS) flame_pipe = VK_NULL_HANDLE;
                st[0].module = present_vs;
            }
            if (light_ok && puff_vs && puff_fs) {       /* the same, for many at once; its colours count as they are */
                VkVertexInputBindingDescription bind = { 0, sizeof(ps2_wreck_puff), VK_VERTEX_INPUT_RATE_INSTANCE };
                VkVertexInputAttributeDescription attr[5] = {
                    { 0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ps2_wreck_puff, a) },
                    { 1, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ps2_wreck_puff, b) },
                    { 2, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(ps2_wreck_puff, ra) },
                    { 3, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(ps2_wreck_puff, heat) },
                    { 4, 0, VK_FORMAT_R32G32_UINT, offsetof(ps2_wreck_puff, seed) },
                };
                vin.vertexBindingDescriptionCount = 1;
                vin.pVertexBindingDescriptions = &bind;
                vin.vertexAttributeDescriptionCount = 5;
                vin.pVertexAttributeDescriptions = attr;
                ds.depthTestEnable = ds.depthWriteEnable = VK_FALSE;
                st[0].module = puff_vs;
                st[1].module = puff_fs;
                cba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
                cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC1_COLOR;     /* the light of sparks is added to what is behind them */
                if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &puff_pipe) != VK_SUCCESS) puff_pipe = VK_NULL_HANDLE;
                cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                memset(&vin, 0, sizeof vin);
                vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
                st[0].module = present_vs;
            }
            if (light_ok && land_vs && land_fs) {       /* first how near the nearest is, then its colour */
                VkVertexInputBindingDescription bind = { 0, sizeof(ps2_land_tile), VK_VERTEX_INPUT_RATE_INSTANCE };
                VkVertexInputAttributeDescription attr[3] = {
                    { 0, 0, VK_FORMAT_R16G16_SINT, offsetof(ps2_land_tile, x) },
                    { 1, 0, VK_FORMAT_R8G8B8A8_UINT, offsetof(ps2_land_tile, high) },
                    { 2, 0, VK_FORMAT_R16G16_UINT, offsetof(ps2_land_tile, layer) },
                };
                vin.vertexBindingDescriptionCount = 1;
                vin.pVertexBindingDescriptions = &bind;
                vin.vertexAttributeDescriptionCount = 3;
                vin.pVertexAttributeDescriptions = attr;
                st[0].module = land_vs;
                st[1].module = land_fs;
                ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
                ds.depthCompareOp = VK_COMPARE_OP_GREATER;
                cba.colorWriteMask = 0;
                gp.stageCount = 1;
                land_ok = vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &land_pipe[0]) == VK_SUCCESS;
                ds.depthWriteEnable = VK_FALSE;
                ds.depthCompareOp = VK_COMPARE_OP_EQUAL;
                cba.colorWriteMask = 0x7;
                gp.stageCount = 2;
                if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &land_pipe[1]) != VK_SUCCESS) land_ok = 0;
                memset(&vin, 0, sizeof vin);
                vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
                st[0].module = present_vs;
            }
            if (light_ok && trees_vs && trees_fs) {     /* each says itself how near its tree is */
                VkVertexInputBindingDescription bind = { 0, 3u * sizeof(ps2_vk_vertex), VK_VERTEX_INPUT_RATE_INSTANCE };     /* a triangle */
                VkVertexInputAttributeDescription attr[9];
                u32 k;
                for (k = 0; k < 9u; k++) {
                    attr[k].location = k;
                    attr[k].binding = 0;
                    attr[k].format = k / 3u == 1u ? VK_FORMAT_R32G32B32A32_SFLOAT : VK_FORMAT_R32G32B32_SFLOAT;
                    attr[k].offset = (u32)(k % 3u * sizeof(ps2_vk_vertex) + (k < 3u ? offsetof(ps2_vk_vertex, x) : k < 6u ? offsetof(ps2_vk_vertex, r) : offsetof(ps2_vk_vertex, s)));
                }
                vin.vertexBindingDescriptionCount = 1;
                vin.pVertexBindingDescriptions = &bind;
                vin.vertexAttributeDescriptionCount = 9;
                vin.pVertexAttributeDescriptions = attr;
                st[0].module = trees_vs;
                st[1].module = trees_fs;
                ds.depthTestEnable = ds.depthWriteEnable = VK_TRUE;
                ds.depthCompareOp = VK_COMPARE_OP_GREATER;
                cba.blendEnable = VK_FALSE;
                if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &trees_pipe) != VK_SUCCESS) trees_pipe = VK_NULL_HANDLE;
                cba.blendEnable = VK_TRUE;
                memset(&vin, 0, sizeof vin);
                vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
                st[0].module = present_vs;
            }
            if (light_ok && contact_fs) {
                rci.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
                gp.pDepthStencilState = NULL;
                cba.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
                cba.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
                st[1].module = contact_fs;
                if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &contact_pipe) != VK_SUCCESS) contact_pipe = VK_NULL_HANDLE;
            }
            if (light_ok && cloud_fs && cloud_mix_fs && cloud_way_fs) {
                rci.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
                gp.pDepthStencilState = NULL;
                /* light, and in alpha what still shows through */
                cba.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
                cba.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                st[1].module = cloud_mix_fs;
                cloud_ok = vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                                     &cloud_mix_pipe) == VK_SUCCESS;
                cba.blendEnable = VK_FALSE;
                cba.colorWriteMask = 0xF;
                rci.pColorAttachmentFormats = &half;
                st[1].module = cloud_fs;
                if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                              &cloud_pipe) != VK_SUCCESS) cloud_ok = 0;
                rci.pColorAttachmentFormats = &whole;
                st[1].module = cloud_way_fs;
                if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                              &cloud_way_pipe) != VK_SUCCESS) cloud_ok = 0;
            }
            if (light_ok && grow_fs) {
                rci.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
                gp.pDepthStencilState = NULL;
                cba.blendEnable = VK_FALSE;
                cba.colorWriteMask = 0xF;
                rci.pColorAttachmentFormats = &rgba8;
                st[1].module = grow_fs;
                if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &grow_pipe) != VK_SUCCESS) grow_pipe = VK_NULL_HANDLE;
                if (close_fs) {
                    st[1].module = close_fs;
                    if (vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL, &close_pipe) != VK_SUCCESS) close_pipe = VK_NULL_HANDLE;
                }
            }
            if (light_ok && zscene_fs) {
                VkFormat one = VK_FORMAT_R32_SFLOAT;
                rci.depthAttachmentFormat = VK_FORMAT_UNDEFINED;
                gp.pDepthStencilState = NULL;
                cba.blendEnable = VK_FALSE;
                cba.colorWriteMask = 0xF;
                rci.pColorAttachmentFormats = &one;
                st[1].module = zscene_fs;
                effects_ok = vkCreateGraphicsPipelines(dev, pipe_cache, 1, &gp, NULL,
                                                       &zscene_pipe) == VK_SUCCESS;
            }
        }
        if (!light_ok) ps2_log("vk: modern lighting is not available");
    }
    return 0;
}

#define TEXMEM_BLOCK      (64ull << 20)
#define TEXMEM_MAX_BLOCKS 64u
static struct { VkDeviceMemory mem; VkDeviceSize used; u32 type; } texmem[TEXMEM_MAX_BLOCKS];
static u32 ntexmem;
static u64 stat_texmem_own;

static int texmem_bind(VkImage img, VkDeviceMemory *mem) {
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    u32 type, i;
    vkGetImageMemoryRequirements(dev, img, &req);
    type = find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == 0xFFFFFFFFu) return -1;
    if (req.size <= TEXMEM_BLOCK / 4u) {
        VkDeviceSize a = req.alignment ? req.alignment : 1u;
        for (i = ntexmem; i-- > 0;) {
            VkDeviceSize off = (texmem[i].used + a - 1u) / a * a;
            if (texmem[i].type != type || off + req.size > TEXMEM_BLOCK) continue;
            if (vkBindImageMemory(dev, img, texmem[i].mem, off) != VK_SUCCESS) return -1;
            texmem[i].used = off + req.size;
            *mem = texmem[i].mem;
            return 0;
        }
        if (ntexmem < TEXMEM_MAX_BLOCKS) {
            memset(&ai, 0, sizeof ai);
            ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            ai.allocationSize = TEXMEM_BLOCK;
            ai.memoryTypeIndex = type;
            if (vkAllocateMemory(dev, &ai, NULL, &texmem[ntexmem].mem) == VK_SUCCESS) {
                i = ntexmem++;
                texmem[i].type = type;
                texmem[i].used = 0;
                if (vkBindImageMemory(dev, img, texmem[i].mem, 0) != VK_SUCCESS) return -1;
                texmem[i].used = req.size;
                *mem = texmem[i].mem;
                return 0;
            }
        }
    }
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (vkAllocateMemory(dev, &ai, NULL, mem) != VK_SUCCESS) return -1;
    if (vkBindImageMemory(dev, img, *mem, 0) != VK_SUCCESS) {
        vkFreeMemory(dev, *mem, NULL);
        *mem = VK_NULL_HANDLE;
        return -1;
    }
    stat_texmem_own++;
    return 0;
}

static int make_tex_image(vk_texture *t, u32 levels) {
    VkImageCreateInfo ii;
    VkImageViewCreateInfo vi;
    memset(&ii, 0, sizeof(ii));
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent.width = t->w;
    ii.extent.height = t->h;
    ii.extent.depth = 1;
    ii.mipLevels = levels;
    ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT
             | (levels > 1u ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0u);
    ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(dev, &ii, NULL, &t->image) != VK_SUCCESS) {
        t->image = VK_NULL_HANDLE;
        return -1;
    }
    if (texmem_bind(t->image, &t->memory) != 0) {
        vkDestroyImage(dev, t->image, NULL);
        t->image = VK_NULL_HANDLE;
        t->memory = VK_NULL_HANDLE;
        return -1;
    }
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = t->image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = levels;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(dev, &vi, NULL, &t->view) != VK_SUCCESS) {
        vkDestroyImage(dev, t->image, NULL);
        t->image = VK_NULL_HANDLE;
        t->view = VK_NULL_HANDLE;
        return -1;
    }
    return 0;
}

typedef struct {
    u32 index, w, h, generation;
    s32 uploaded_gen;
    u32 rec_seq, hash, bytes;
    u64 key;
} vk_tex_rec;

void ps2_vk_state_save(ps2_state_put put, void *ud) {
    u32 n = ntextures > VK_MAX_TEXTURES ? VK_MAX_TEXTURES : ntextures;
    vk_tex_rec *rec = (vk_tex_rec *)calloc(n ? n : 1u, sizeof *rec);
    u32 i;
    {
        u32 pool[6];
        pool[0] = ntextures;
        pool[1] = (u32)tex_bytes;
        pool[2] = tex_rec_seq;
        pool[3] = (u32)stat_frames;
        pool[4] = rep_ndraws;
        pool[5] = rec_ndraws;
        put(ud, "vk_pool", pool, sizeof pool);
    }
    if (rec) {
        for (i = 0; i < n; i++) {
            rec[i].index = i;
            rec[i].w = textures[i].w;
            rec[i].h = textures[i].h;
            rec[i].generation = textures[i].generation;
            rec[i].uploaded_gen = textures[i].uploaded_gen;
            rec[i].rec_seq = textures[i].rec_seq;
            rec[i].hash = textures[i].hash;
            rec[i].bytes = textures[i].rgba
                         ? textures[i].w * textures[i].h * 4u : 0u;
            rec[i].key = textures[i].key;
        }
        put(ud, "vk_tex", rec, (u64)n * sizeof *rec);
        free(rec);
    }
    if (rep_draws && rep_ndraws)
        put(ud, "vk_draws", rep_draws, (u64)rep_ndraws * sizeof(vk_draw));
    else if (rec_draws && rec_ndraws)
        put(ud, "vk_draws", rec_draws, (u64)rec_ndraws * sizeof(vk_draw));
    {
        u64 budget = 48u << 20, used = 0;
        u32 pass;
        for (pass = 0; pass < 2; pass++) {
            for (i = 0; i < n; i++) {
                u32 bytes = textures[i].rgba
                          ? textures[i].w * textures[i].h * 4u : 0u;
                char tag[16];
                int big = textures[i].w >= 256u && textures[i].h >= 256u;
                if (!bytes || (pass == 0) != (big != 0)) continue;
                if (used + bytes > budget) continue;
                snprintf(tag, sizeof tag, "vk_px%u", i);
                put(ud, tag, textures[i].rgba, bytes);
                used += bytes;
            }
        }
    }
}

static void barrier_levels(VkCommandBuffer cmd, VkImage img, u32 base, u32 count,
                           VkImageLayout from, VkImageLayout to,
                           VkPipelineStageFlags2 srcStage, VkAccessFlags2 srcAccess,
                           VkPipelineStageFlags2 dstStage, VkAccessFlags2 dstAccess) {
    VkImageMemoryBarrier2 b;
    barrier_fill(&b, img, VK_IMAGE_ASPECT_COLOR_BIT, from, to, srcStage, srcAccess,
                 dstStage, dstAccess);
    b.subresourceRange.baseMipLevel = base;
    b.subresourceRange.levelCount = count;
    barrier_flush(cmd, &b, 1);
}

/* Fills the smaller levels of an image, each from the one before it.  All can be copied into, and the first is
   filled.  Leaves them readable. */
static void smaller_levels(VkCommandBuffer cmd, VkImage img, u32 w, u32 h, u32 levels) {
    s32 mw = (s32)w, mh = (s32)h;
    for (u32 lv = 1; lv < levels; lv++) {
        VkImageBlit bl;
        barrier_levels(cmd, img, lv - 1u, 1,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                       VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        memset(&bl, 0, sizeof(bl));
        bl.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        bl.srcSubresource.mipLevel = lv - 1u;
        bl.srcSubresource.layerCount = 1;
        bl.srcOffsets[1].x = mw;
        bl.srcOffsets[1].y = mh;
        bl.srcOffsets[1].z = 1;
        mw = mw > 1 ? mw / 2 : 1;
        mh = mh > 1 ? mh / 2 : 1;
        bl.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        bl.dstSubresource.mipLevel = lv;
        bl.dstSubresource.layerCount = 1;
        bl.dstOffsets[1].x = mw;
        bl.dstOffsets[1].y = mh;
        bl.dstOffsets[1].z = 1;
        vkCmdBlitImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl,
                       VK_FILTER_LINEAR);
        barrier_levels(cmd, img, lv - 1u, 1,
                       VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    }
    barrier_levels(cmd, img, levels - 1u, 1,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
}

static void upload_texture_mips(VkCommandBuffer cmd, vk_frame *fr, vk_texture *t) {
    size_t bytes = (size_t)t->w * t->h * 4u;
    u32 gen = __atomic_load_n(&t->generation, __ATOMIC_ACQUIRE);
    VkBufferImageCopy region;
    if (fr->soff + bytes > fr->staging_capacity) return;
    if (!t->image) {
        if (make_tex_image(t, t->levels) != 0) return;
        t->set = alloc_set_s(t->view, sampler_mip);
        barrier_levels(cmd, t->image, 0, t->levels,
                       VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
                       VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    } else {
        barrier_levels(cmd, t->image, 0, t->levels,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT,
                       VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    }
    memcpy((u8 *)fr->sptr + fr->soff, __atomic_load_n(&t->rgba, __ATOMIC_ACQUIRE), bytes);
    memset(&region, 0, sizeof(region));
    region.bufferOffset = fr->soff;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = t->w;
    region.imageExtent.height = t->h;
    region.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(cmd, fr->sbuf, t->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &region);
    fr->soff += (bytes + 255u) & ~(size_t)255u;
    smaller_levels(cmd, t->image, t->w, t->h, t->levels);
    if (__atomic_load_n(&t->generation, __ATOMIC_ACQUIRE) == gen)
        t->uploaded_gen = (int)gen;
    stat_texuploads++;
}

static void upload_texture(VkCommandBuffer cmd, vk_frame *fr, vk_texture *t) {
    size_t bytes = (size_t)t->w * t->h * 4u;
    VkBufferImageCopy region;
    u32 gen = __atomic_load_n(&t->generation, __ATOMIC_ACQUIRE);
    if (t->levels > 1u) { upload_texture_mips(cmd, fr, t); return; }
    if (fr->soff + bytes > fr->staging_capacity) {
        static int said;
        if (!said) {
            said = 1;
            ps2_log("vk: staging exhausted at %zu bytes -- texture %ux%u not "
                    "uploaded; draws using it will sample the previous "
                    "contents", (size_t)fr->soff, t->w, t->h);
        }
        return;
    }
    if (!t->image) {
        if (make_tex_image(t, 1u) != 0) return;
        t->set = alloc_set(t->view);
        barrier(cmd, t->image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    } else {
        barrier(cmd, t->image, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    }
    memcpy((u8 *)fr->sptr + fr->soff,
           __atomic_load_n(&t->rgba, __ATOMIC_ACQUIRE), bytes);
    memset(&region, 0, sizeof(region));
    region.bufferOffset = fr->soff;
    region.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    region.imageSubresource.layerCount = 1;
    region.imageExtent.width = t->w;
    region.imageExtent.height = t->h;
    region.imageExtent.depth = 1;
    vkCmdCopyBufferToImage(cmd, fr->sbuf, t->image,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    fr->soff += (bytes + 255u) & ~(size_t)255u;
    barrier(cmd, t->image, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    if (__atomic_load_n(&t->generation, __ATOMIC_ACQUIRE) == gen)
        t->uploaded_gen = (int)gen;
    stat_texuploads++;
}

static void begin_rendering(VkCommandBuffer cmd, vk_target *t, vk_target *zt,
                            int clear, int float_color) {
    VkRenderingAttachmentInfo col, dep;
    VkRenderingInfo ri;
    memset(&col, 0, sizeof(col));
    col.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    col.imageView = float_color ? t->fview : t->cview;
    col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    col.loadOp = clear && !float_color ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                       : VK_ATTACHMENT_LOAD_OP_LOAD;
    col.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&dep, 0, sizeof(dep));
    dep.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    dep.imageView = zt->dview;
    dep.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    dep.loadOp = (clear && zt == t) || zt->dclear ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                                  : VK_ATTACHMENT_LOAD_OP_LOAD;
    zt->dclear = 0;
    dep.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    dep.clearValue.depthStencil.depth = 0.0f;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = rt_w * rt_scale;
    ri.renderArea.extent.height = rt_h * rt_scale;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &col;
    ri.pDepthAttachment = &dep;
    vkCmdBeginRendering(cmd, &ri);
    rendering_open = 1;
}

static VkDescriptorSet target_snapshot(VkCommandBuffer cmd, vk_target *t) {
    VkImageCopy rgn;
    if (!t->created) return 0;
    if (!t->snap) {
        if (make_image(rt_w * rt_scale, rt_h * rt_scale, VK_FORMAT_R8G8B8A8_UNORM,
                       VK_IMAGE_USAGE_SAMPLED_BIT
                       | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT,
                       &t->snap, &t->smem, &t->sview) != 0) {
            t->snap = VK_NULL_HANDLE;
            return 0;
        }
        if (t->sset) rebind_rt_set(t->sset, t->sview);
        else t->sset = alloc_rt_set(t->sview);
        t->slayout = VK_IMAGE_LAYOUT_UNDEFINED;
        t->snap_valid = 0;
    }
    if (!t->sset) return 0;
    if (t->snap_valid && t->slayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        return t->sset;

    s32 cx0 = 0, cy0 = 0, cx1 = (s32)rt_w, cy1 = (s32)rt_h;
    int partial = t->snap_ever
               && t->slayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if (partial) {
        cx0 = t->sdx0 < 0 ? 0 : t->sdx0;
        cy0 = t->sdy0 < 0 ? 0 : t->sdy0;
        cx1 = t->sdx1 > (s32)rt_w ? (s32)rt_w : t->sdx1;
        cy1 = t->sdy1 > (s32)rt_h ? (s32)rt_h : t->sdy1;
        if (cx0 >= cx1 || cy0 >= cy1) {
            t->snap_valid = 1;
            t->sdx0 = (s32)rt_w; t->sdy0 = (s32)rt_h;
            t->sdx1 = 0; t->sdy1 = 0;
            return t->sset;
        }
    }

    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            t->layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier(cmd, t->snap, VK_IMAGE_ASPECT_COLOR_BIT,
            partial ? t->slayout : VK_IMAGE_LAYOUT_UNDEFINED,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&rgn, 0, sizeof(rgn));
    rgn.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    rgn.srcSubresource.layerCount = 1;
    rgn.dstSubresource = rgn.srcSubresource;
    rgn.srcOffset.x = cx0 * (s32)rt_scale;
    rgn.srcOffset.y = cy0 * (s32)rt_scale;
    rgn.dstOffset = rgn.srcOffset;
    rgn.extent.width = (u32)(cx1 - cx0) * rt_scale;
    rgn.extent.height = (u32)(cy1 - cy0) * rt_scale;
    rgn.extent.depth = 1;
    vkCmdCopyImage(cmd, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   t->snap, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rgn);
    barrier(cmd, t->snap, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            VK_ACCESS_2_SHADER_READ_BIT);
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    t->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    t->slayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    t->snap_valid = 1;
    t->snap_ever = 1;
    t->sdx0 = (s32)rt_w; t->sdy0 = (s32)rt_h;
    t->sdx1 = 0; t->sdy1 = 0;
    t->drawn = 1;
    begin_rendering(cmd, t, cur_zt ? cur_zt : t, 0, 0);
    return t->sset;
}

static void select_target(VkCommandBuffer cmd, vk_target *t, vk_target *zt) {
    u32 i;
    VkImageMemoryBarrier2 batch[RT_SLOTS * 2u + 2u];
    u32 nb = 0;
    int zundef;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    for (i = 0; i < RT_SLOTS; i++) {
        vk_target *o = &rts[i];
        if (!o->created) continue;
        if (o != t && o->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
            barrier_fill(&batch[nb++], o->color, VK_IMAGE_ASPECT_COLOR_BIT,
                    o->layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT);
            o->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        if (o != zt && o->dlayout == VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL) {
            barrier_fill(&batch[nb++], o->depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                    o->dlayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                    VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                    VK_ACCESS_2_SHADER_READ_BIT);
            o->dlayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
    }
    if (t->layout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
        barrier_fill(&batch[nb++], t->color, VK_IMAGE_ASPECT_COLOR_BIT,
                t->layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                t->layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                    ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
                    : VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
                t->layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                    ? VK_ACCESS_2_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        t->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    }
    zundef = zt->dlayout == VK_IMAGE_LAYOUT_UNDEFINED;
    if (zt->dlayout != VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL) {
        int was_read = zt->dlayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        barrier_fill(&batch[nb++], zt->depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                zt->dlayout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                was_read ? VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT
                         : VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
                was_read ? VK_ACCESS_2_SHADER_READ_BIT : 0,
                VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        zt->dlayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    }
    barrier_flush(cmd, batch, nb);
    if (zt != t && zundef) zt->dclear = 1;
    begin_rendering(cmd, t, zt, !t->drawn, 0);
    t->drawn = 1;
    cur_zt = zt;
}

static int colclip_begin(VkCommandBuffer cmd, vk_target *t, vk_target *zt) {
    u32 iw = rt_w * rt_scale, ih = rt_h * rt_scale;
    VkImageBlit b;
    if (!t->fimg) {
        if (make_image(iw, ih, VK_FORMAT_R32G32B32A32_SFLOAT,
                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                       | VK_IMAGE_USAGE_SAMPLED_BIT
                       | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT,
                       &t->fimg, &t->fmem, &t->fview) != 0)
            return -1;
        if (t->fset) rebind_set_s(t->fset, t->fview, sampler_point);
        else t->fset = alloc_set_s(t->fview, sampler_point);
        t->flayout = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    if (!t->fset) return -1;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    memset(&b, 0, sizeof b);
    b.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.srcSubresource.layerCount = 1;
    b.dstSubresource = b.srcSubresource;
    b.srcOffsets[1].x = (s32)iw;
    b.srcOffsets[1].y = (s32)ih;
    b.srcOffsets[1].z = 1;
    b.dstOffsets[1] = b.srcOffsets[1];
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            t->layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier(cmd, t->fimg, VK_IMAGE_ASPECT_COLOR_BIT,
            t->flayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdBlitImage(cmd, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   t->fimg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &b, VK_FILTER_NEAREST);
    barrier(cmd, t->fimg, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    t->flayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    t->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    begin_rendering(cmd, t, zt, 0, 1);
    return 0;
}

static void colclip_resolve(VkCommandBuffer cmd, vk_target *t, vk_target *zt) {
    VkViewport vp;
    VkRect2D sc;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    barrier(cmd, t->fimg, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    t->flayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    begin_rendering(cmd, t, zt, 0, 0);
    memset(&vp, 0, sizeof vp);
    vp.width = (float)(rt_w * rt_scale);
    vp.height = (float)(rt_h * rt_scale);
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &vp);
    memset(&sc, 0, sizeof sc);
    sc.extent.width = rt_w * rt_scale;
    sc.extent.height = rt_h * rt_scale;
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, colclip_pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                            present_layout, 0, 1, &t->fset, 0, NULL);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

static void snap_sprite_rows(ps2_vk_vertex *out) {
    for (u32 i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        if (d->topology != PS2_VK_TRIANGLES) continue;
        if (d->first > rep_nverts || d->count > rep_nverts - d->first) continue;
        for (u32 k = d->first; k + 3u <= d->first + d->count; k += 3u) {
            const ps2_vk_vertex *v = &rep_verts[k];
            float y0, y1, t0, t1, p0, p1, dt;
            if (!(v[0].round_uv & PS2_VK_RUV_SPRITE)) continue;
            y0 = y1 = v[0].y;
            t0 = t1 = v[0].t;
            for (int j = 1; j < 3; j++) {
                if (v[j].y < y0) { y0 = v[j].y; t0 = v[j].t; }
                if (v[j].y > y1) { y1 = v[j].y; t1 = v[j].t; }
            }
            p0 = ceilf(y0 - 0.5f);
            p1 = ceilf(y1 - 0.5f);
            if (!(y1 > y0) || !(p1 > p0)) continue;
            dt = (t1 - t0) / (y1 - y0);
            for (int j = 0; j < 3; j++) {
                int top = v[j].y == y0;
                out[k + j].y = top ? p0 : p1;
                out[k + j].t = top ? t0 + (p0 - y0) * dt : t1 + (p1 - y1) * dt;
            }
        }
    }
}

/* The PS2 takes a pixel at its middle, and there the game ends its view; the ground right before the camera ends up to
   3/8 of a pixel later still.  Of the finer pixels, those before that show what lies behind the cockpit and the near
   ground: a line down the left of the picture, one along the top, and one where the second view of a split screen
   begins.  So where a whole picture is copied to the screen, the first column and the first row that are surely covered
   stand for those before them.  Returns whether there is such a copy. */
static int cover_first_half(ps2_vk_vertex *out) {
    const u32 column = (14u * rt_scale + 7u) / 16u;         /* the first one with its middle 7/8 of a pixel or more from the edge */
    const s32 first = (s32)((16u * column + 8u + rt_scale - 1u) / rt_scale);        /* that middle, in sixteenths */
    s32 second = -1;            /* where the second view begins */
    int found = 0;
    for (u32 i = 0; i < rep_ndraws && second < 0; i++) {
        const vk_draw *d = &rep_draws[i];
        if ((d->depth >> 2 & 1u) && d->fb_w >= 480u && (u32)d->scissor[0] * 2u == d->fb_w && (u32)d->scissor[1] + 1u == d->fb_w) second = d->scissor[0];
    }
    for (u32 i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        if (!d->tex_rt || d->tex_self || d->tex_depth || d->topology != PS2_VK_TRIANGLES || d->fb_w < 480u
            || d->first > rep_nverts || d->count > rep_nverts - d->first) continue;
        for (u32 k = d->first; k + 6u <= d->first + d->count; k += 6u) {        /* a strip: its first and third corner lie across */
            const ps2_vk_vertex *a = &rep_verts[k], *b = a + 2;
            s32 u = (s16)a->clamp_u, v = (s16)a->clamp_v, from = (s32)a->x;
            if (!(a->round_uv & PS2_VK_RUV_CLAMP) || b->y - a->y < 0.95f * (float)(d->scissor[3] + 1)
                || fabsf(a->s - a->x) > 1.0f || fabsf(b->s - b->x) > 1.0f || fabsf(a->t - a->y) > 1.0f || fabsf(b->t - b->y) > 1.0f) continue;
            if ((from == 0 || from == second) && u < 16 * from + first) u = 16 * from + first;
            if (v < first) v = first;
            found = 1;
            for (u32 j = k; j < k + 6u; j++) {
                out[j].clamp_u = (a->clamp_u & 0xFFFF0000u) | (u32)u;
                out[j].clamp_v = (a->clamp_v & 0xFFFF0000u) | (u32)v;
            }
        }
    }
    return found;
}

/* How many of the finer columns and rows of such a picture only repeat the next one, left, above, to the right and below:
   they are not shown.  The copy lies half a pixel lower than the picture. */
static int edges_repeat;        /* the last picture has them */
static void edges_repeated(u32 scale, u32 n[4]) {
    n[0] = (14u * scale + 7u) / 16u;
    n[1] = n[0] + scale / 2u;
    n[2] = n[3] = (scale - 1u) / 2u;
}

/* A film comes in upright strips of 16 columns, each a picture of its own, so nothing smooths between two of them: at
   a finer picture that is a faint line at every strip.  Here each reaches to the middle of the first column of the
   next, which sets in over it from the middle of its last column on (gs.frag). */
static u8 film_joined[VK_MAX_DRAWS];    /* there is a strip before this one */
static int film_strip(u32 i) {
    const vk_draw *d = &rep_draws[i];
    const ps2_vk_vertex *a = &rep_verts[d->first], *b = a + 2;
    if (d->topology != PS2_VK_TRIANGLES || d->count != 6u || d->blend != 0x144u || d->tex == 0xFFFF || d->tex_rt || d->first + 6u > rep_nverts
        || (d->frag_flags >> 19 & 1u)) return 0;    /* not smoothed at all */
    return (a->round_uv & PS2_VK_RUV_CLAMP) && a->a == 128.0f && a->q == 1.0f && b->y - a->y >= 128.0f && b->x - a->x >= 8.0f && b->x - a->x <= 64.0f
        && b->s - a->s == b->x - a->x && fabsf(a->s) <= 0.5f;
}
static void join_film(ps2_vk_vertex *out) {
    memset(film_joined, 0, sizeof film_joined);
    for (u32 i = 1; i < rep_ndraws; i++) {
        const vk_draw *l = &rep_draws[i - 1], *r = l + 1;
        const ps2_vk_vertex *a = &rep_verts[l->first], *b = &rep_verts[r->first];
        float half, on;
        if (!film_strip(i - 1) || !film_strip(i) || l->tex == r->tex || l->rt != r->rt || l->frag_flags != r->frag_flags
            || a[2].x != b[0].x || a[0].y != b[0].y || a[2].y != b[2].y || a[0].s != b[0].s || a[0].t != b[0].t || a[2].t != b[2].t) continue;
        half = r->frag_flags >> 25 & 1u ? 0.5f : 0.0f;
        on = half - b[0].s;     /* from the edge to the middle of the first column */
        for (u32 k = 0; k < 6u; k++) {
            const u32 last = (u32)(s32)((a[2].x - a[0].x - 1.0f + half) * 16.0f);
            if (a[k].x == a[2].x) { out[l->first + k].x = a[k].x + on; out[l->first + k].s = a[k].s + on; }
            if (b[k].x == b[0].x) { out[r->first + k].x = b[k].x + on - 1.0f; out[r->first + k].s = b[k].s + on - 1.0f; }
            out[l->first + k].clamp_u = (a[k].clamp_u & 0xFFFFu) | last << 16;
        }
        film_joined[i] = 1;
    }
}

/* Called after this frame's fence, before any upload uses its staging buffer.
   A fixed 16 MB arena loses textures on AC4's movie/menu transitions. */
static void reserve_texture_staging(vk_frame *fr) {
    u8 seen[VK_MAX_TEXTURES] = {0};
    size_t need = 0;
    for (u32 i = 0; i < rep_ndraws * 2u; i++) {
        u32 ti = i & 1u ? (u32)rep_draws[i >> 1].clut_tex - 1u : rep_draws[i >> 1].tex;
        if (ti >= ntextures || seen[ti]) continue;
        seen[ti] = 1;
        vk_texture *t = &textures[ti];
        if (t->rgba && t->uploaded_gen != (int)t->generation)
            need += ((size_t)t->w * t->h * 4u + 255u) & ~(size_t)255u;
    }
    if (need <= fr->staging_capacity) return;
    size_t capacity = (need + (16u << 20) - 1u) & ~((size_t)(16u << 20) - 1u);
    VkBuffer buf = VK_NULL_HANDLE;
    VkDeviceMemory mem = VK_NULL_HANDLE;
    void *ptr = NULL;
    if (make_buffer(capacity, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &buf, &mem, &ptr) != 0) {
        if (buf) vkDestroyBuffer(dev, buf, NULL);
        if (mem) vkFreeMemory(dev, mem, NULL);
        ps2_log("vk: cannot grow texture staging to %zu bytes", capacity);
        return;
    }
    vkUnmapMemory(dev, fr->smem);
    vkDestroyBuffer(dev, fr->sbuf, NULL);
    vkFreeMemory(dev, fr->smem, NULL);
    fr->sbuf = buf;
    fr->smem = mem;
    fr->sptr = ptr;
    fr->staging_capacity = capacity;
    ps2_log("vk: texture staging grew to %zu MB", capacity >> 20);
}

/* ---- two players ----
   They share the picture: the game draws all of the left half, with its display, and then all of the right.  Each is taken for
   a picture of its own, with a camera, blocks and a memory of its own (view_turn), and what is drawn over a whole picture
   ends at the border between them. */
static u32 scene_view;                  /* 0: the only one or the left one, 1: the right one */
static int view_split;                  /* there are two */
static VkImageView around_first;        /* the surroundings, to draw into: the only one that is no part of the picture */
static u32 view_from, view_to = 512u, view_wide = 512u;     /* the columns this one has in the game's picture; how many there are */
static u32 view_before, view_after;     /* how many draws of the list come before those of this view, and how many after them */
static u32 view_first;                  /* the number its first one had when the picture was recorded */

/* The part of a picture that belongs to this view.  wide: how many pixels across are used of it, more: so many beyond the border. */
static void view_part(VkRect2D *sc, u32 wide, u32 more) {
    u32 from, to;
    if (!view_split) return;
    from = view_from * wide / view_wide;
    to = view_to * wide / view_wide;
    from = from > more ? from - more : 0u;
    if (to + more < sc->extent.width) sc->extent.width = to + more;
    sc->offset.x = (s32)from;
    sc->extent.width = sc->extent.width > from ? sc->extent.width - from : 0u;
}

/* Draws over all of a picture: from the pictures a and b and the block of the scene.  pipe 0: only clears it.
   far: how many metres a walk goes.  keep: it is the scene itself; else something made for it, all of which this view needs. */
static void fill_picture(VkCommandBuffer cmd, VkImageView into, u32 w, u32 h, u32 used_w, u32 used_h,
                         VkPipeline pipe, VkDescriptorSet a, VkDescriptorSet b, VkDescriptorSet block, int keep, double far) {
    VkRenderingAttachmentInfo col;
    VkRenderingInfo ri;
    VkViewport vp;
    VkRect2D sc;
    VkDescriptorSet sets[3];
    float push[4] = {0};
    memset(&col, 0, sizeof col);
    col.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    col.imageView = into;
    col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    col.loadOp = keep ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    col.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    col.clearValue.color.float32[3] = 1.0f;
    memset(&ri, 0, sizeof ri);
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = w;
    ri.renderArea.extent.height = h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &col;
    memset(&vp, 0, sizeof vp);
    vp.width = (float)w;
    vp.height = (float)h;
    vp.maxDepth = 1.0f;
    memset(&sc, 0, sizeof sc);
    sc.extent.width = used_w < w ? used_w : w;
    sc.extent.height = used_h < h ? used_h : h;
    if (into != around_first) view_part(&sc, used_w, keep ? 0u : 4u);
    sets[0] = a;
    sets[1] = b;
    sets[2] = block;
    push[0] = (float)rt_w;
    push[1] = (float)rt_h;
    push[2] = (float)far;
    push[3] = (float)(view_split ? 0.5 * (view_to - view_from) : rt_w);
    vkCmdBeginRendering(cmd, &ri);
    if (pipe) {
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 0, 3, sets, 0, NULL);
        vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof push, push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    vkCmdEndRendering(cmd);
}

static void scene_depth_readable(VkCommandBuffer cmd, vk_target *zt) {
    if (zt->dlayout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) return;
    barrier(cmd, zt->depth, VK_IMAGE_ASPECT_DEPTH_BIT,
            zt->dlayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    zt->dlayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

/* Modern lighting (light.frag): once the game has drawn its 3D scene and is
   about to draw the HUD, the scene is copied with a chain of half-size copies
   for the glow, and drawn back over itself with contact shadows from the depth
   buffer.  Leaves no target selected. */
#define LIGHT_LEVELS 8u
static VkImage light_img;
static VkDeviceMemory light_mem;
static VkImageView light_view;
static VkDescriptorSet light_set;
static u32 light_w, light_h;
/* how bright it is around each place, without what is near (around.frag): a pixel for each 8 of the game's, and again for
   each 16 and 32; one beside the other for seven distances */
#define AROUND_LEVELS 3u
#define AROUND_STEPS 7u
static VkImage around_img;
static VkDeviceMemory around_mem;
static VkImageView around_view;
static VkDescriptorSet around_set;
static u32 around_w, around_h;

static int light_prepare(void) {
    u32 w = rt_w * rt_scale, h = rt_h * rt_scale, aw = (rt_w + 31u) / 32u * 4u * AROUND_STEPS, ah = (rt_h + 31u) / 32u * 4u;
    VkImageViewCreateInfo vi;
    if (light_img && around_img && light_w == w && light_h == h && around_w == aw && around_h == ah) return 0;
    if (light_img || around_img) {
        vkDeviceWaitIdle(dev);
        vkDestroyImageView(dev, light_view, NULL);
        vkDestroyImage(dev, light_img, NULL);
        vkFreeMemory(dev, light_mem, NULL);
        vkDestroyImageView(dev, around_first, NULL);
        vkDestroyImageView(dev, around_view, NULL);
        vkDestroyImage(dev, around_img, NULL);
        vkFreeMemory(dev, around_mem, NULL);
        light_img = around_img = VK_NULL_HANDLE;
        around_first = VK_NULL_HANDLE;
    }
    if (make_image_levels(w, h, LIGHT_LEVELS, VK_FORMAT_R8G8B8A8_UNORM,
                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                          | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT,
                          &light_img, &light_mem, &light_view) != 0
        || make_image_levels(aw, ah, AROUND_LEVELS, VK_FORMAT_R16G16B16A16_SFLOAT,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT
                             | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT,
                             &around_img, &around_mem, &around_view) != 0) {
        light_ok = 0;
        return -1;
    }
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = around_img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(dev, &vi, NULL, &around_first) != VK_SUCCESS) {
        light_ok = 0;
        return -1;
    }
    around_w = aw;
    around_h = ah;
    light_w = w;
    light_h = h;
    if (light_set) rebind_set_s(light_set, light_view, light_sampler);
    else light_set = alloc_set_s(light_view, light_sampler);
    if (around_set) rebind_set_s(around_set, around_view, light_sampler);
    else around_set = alloc_set_s(around_view, light_sampler);
    return light_set && around_set ? 0 : -1;
}

static VkDescriptorSet cloud_cover;     /* what the clouds leave to be seen of this scene; 0 without clouds */

typedef struct { float area[4], clouded, left, shaded, smoked; } light_push;
static int scene_shaded;                /* the contact shadows of this scene are drawn */
static int scene_smoked;                /* and what a wreck leaves in the air */

/* The part of the target that one player sees. */
static void light_part(u32 used_w, u32 used_h, u32 from_x, u32 to_x, VkViewport *vp, VkRect2D *sc, light_push *lp) {
    const u32 w = rt_w * rt_scale, h = rt_h * rt_scale;
    memset(vp, 0, sizeof *vp);
    vp->width = (float)w;
    vp->height = (float)h;
    vp->maxDepth = 1.0f;
    memset(sc, 0, sizeof *sc);
    sc->extent.width = (used_w < rt_w ? used_w : rt_w) * rt_scale;
    sc->extent.height = (used_h < rt_h ? used_h : rt_h) * rt_scale;
    memset(lp, 0, sizeof *lp);
    lp->area[0] = (float)sc->extent.width / (float)w;
    lp->area[1] = (float)sc->extent.height / (float)h;
    /* the used part fills a screen of the game's shape */
    lp->area[2] = ps2_vk_game_aspect() * (float)sc->extent.height / (float)sc->extent.width;
    lp->area[3] = log2f((float)rt_scale);
    if (to_x - from_x < used_w && to_x <= rt_w) {   /* nothing of the other player's half may shine over */
        sc->offset.x = (s32)(from_x * rt_scale);
        sc->extent.width = (to_x - from_x) * rt_scale;
        lp->area[0] = (float)(to_x * rt_scale) / (float)w;
        lp->left = (float)(from_x * rt_scale) / (float)w;
    }
}

/* How bright it is around each place of the copied scene.  zt: its depth, readable. */
static void around_scene(VkCommandBuffer cmd, vk_target *zt, VkDescriptorSet block) {
    barrier_levels(cmd, around_img, 0, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    fill_picture(cmd, around_first, around_w, around_h, around_w, around_h, around_pipe, light_set, zt->dset, block, 0, 0.0);
    barrier_levels(cmd, around_img, 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    barrier_levels(cmd, around_img, 1, AROUND_LEVELS - 1u, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                   VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    smaller_levels(cmd, around_img, around_w, around_h, AROUND_LEVELS);
}

/* t: the scene; zt: its depth, not yet written to by the HUD.  from, to: the columns of this
   view, all of used_w unless the screen is split. */
static int light_scene(VkCommandBuffer cmd, vk_target *t, vk_target *zt,
                       u32 used_w, u32 used_h, u32 from_x, u32 to_x, VkDescriptorSet sea_set) {
    VkImageMemoryBarrier2 b[2];
    VkRenderingAttachmentInfo col;
    VkRenderingInfo ri;
    VkViewport vp;
    VkRect2D sc;
    VkDescriptorSet sets[5];
    VkImageBlit r;
    light_push lp;
    if (light_prepare() != 0) return -1;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    barrier_fill(&b[0], t->color, VK_IMAGE_ASPECT_COLOR_BIT,
                 t->layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier_fill(&b[1], light_img, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                 VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    b[1].subresourceRange.levelCount = LIGHT_LEVELS;
    barrier_flush(cmd, b, 2);
    memset(&r, 0, sizeof r);
    r.srcSubresource.aspectMask = r.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.srcSubresource.layerCount = r.dstSubresource.layerCount = 1;
    r.srcOffsets[1].x = r.dstOffsets[1].x = (s32)light_w;
    r.srcOffsets[1].y = r.dstOffsets[1].y = (s32)light_h;
    r.srcOffsets[1].z = r.dstOffsets[1].z = 1;
    vkCmdBlitImage(cmd, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   light_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r, VK_FILTER_NEAREST);
    smaller_levels(cmd, light_img, light_w, light_h, LIGHT_LEVELS);
    scene_depth_readable(cmd, zt);
    around_scene(cmd, zt, sea_set);
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    t->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    light_part(used_w, used_h, from_x, to_x, &vp, &sc, &lp);
    lp.clouded = cloud_cover ? 1.0f : 0.0f;
    lp.shaded = scene_shaded ? 1.0f : 0.0f;
    lp.smoked = scene_smoked ? 1.0f : 0.0f;

    memset(&col, 0, sizeof col);
    col.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    col.imageView = t->cview;
    col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    col.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    col.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof ri);
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = light_w;
    ri.renderArea.extent.height = light_h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &col;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, light_pipe);
    sets[0] = light_set;
    sets[1] = zt->dset;
    sets[2] = sea_set;
    sets[3] = cloud_cover ? cloud_cover : light_set;    /* not read without clouds */
    sets[4] = around_set;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 0, 5, sets, 0, NULL);
    vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof lp, &lp);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    /* the whole picture changed: the next self-read copies all of it */
    t->snap_valid = 0;
    t->sdx0 = t->sdy0 = 0;
    t->sdx1 = (s32)rt_w;
    t->sdy1 = (s32)rt_h;
    stat_lit++;
    return 0;
}

/* What a draw is to the lighting pass: LIGHT_NEW starts a scene (a clear
   or sky at the farthest depth, over everything), LIGHT_SOLID is part of it, LIGHT_HUD lies on top
   of it: a flight's display at the nearest depth, the lines of a replay at depth 0, and there too the
   black cover of a fade, which comes before those lines, a flash, and the white cloud into which the
   opening's camera dives. */
enum { LIGHT_OTHER, LIGHT_NEW, LIGHT_SOLID, LIGHT_HUD };
/* The game stores depth as z = A / distance - B, distance in its units.  A and B change with
   the lens and from mission to mission, but the vertices of solid things have 1 / distance
   too (q), so each picture tells its own. */
static double scene_depth[2] = { 5.7131, 8.65e-5 };
/* The game draws the sky where its map ends, 60000 units away in half of the missions and 35000 in the
   nearest; as 1 / distance, from here to there is taken for it */
#define LAND_USUAL 60000.0
static double land_far = LAND_USUAL;    /* where that is now */
#define SKY_LEAST (1.0344 / land_far)
#define SKY_MOST  (1.056 / land_far)
static double sky_near = 1.0344 / LAND_USUAL;
static double sky_deep;     /* its stored depth */
static double nearness(float z) { return ((double)z + scene_depth[1]) / scene_depth[0]; }
/* Whether a corner of it is less than so many metres ahead. */
static int comes_near(const vk_draw *d, double metres) {
    u32 i;
    for (i = 0; i < d->count; i++) if (nearness(rep_verts[d->first + i].z) > 1.0 / (4.92 * metres)) return 1;
    return 0;
}

static int light_kind(const vk_draw *d) {
    float z0 = 2.0f, z1 = -1.0f, x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    u32 k, test = d->depth & 3u, write = (d->depth >> 2) & 1u;
    if (d->tex_rt || d->tex_self || d->fb_w < 480u || d->rt >= RT_SLOTS || !d->count
        || d->first > rep_nverts || d->count > rep_nverts - d->first) return LIGHT_OTHER;
    for (k = d->first; k < d->first + d->count; k++) {
        const ps2_vk_vertex *v = &rep_verts[k];
        if (v->z < z0) z0 = v->z;
        if (v->z > z1) z1 = v->z;
        if (v->x < x0) x0 = v->x;
        if (v->x > x1) x1 = v->x;
        if (v->y < y0) y0 = v->y;
        if (v->y > y1) y1 = v->y;
    }
    if (test == 1u) {
        if (write && nearness(z1) < sky_near && x1 - x0 >= (float)d->fb_w - 1.0f && y1 - y0 >= 400.0f)
            return LIGHT_NEW;
        /* the sun's glint on the sea (blend 158) is as near, and part of the scene; the lines of a replay lie at depth 0 */
        if (!write && z1 <= 0.0f && (d->blend == 0x164u || d->blend == 0x168u))     /* in split screen it covers a player's half */
            return d->tex == 0xFFFF && x1 - x0 >= (float)(view_split ? view_to - view_from : d->fb_w) - 1.0f && y1 - y0 >= 400.0f ? LIGHT_HUD : LIGHT_OTHER;
        if (!write && z1 <= 0.0f && d->blend == 0x144u && d->tex != 0xFFFF) return LIGHT_HUD;       /* the opening's titles and its white cloud */
        return !write && (z0 >= 0.99999f ? d->blend != 0x158u : z1 <= 0.0f && d->blend == 0x148u) ? LIGHT_HUD : LIGHT_OTHER;
    }
    return write && z0 > 0.0f && z1 < 0.99999f ? LIGHT_SOLID : LIGHT_OTHER;
}

/* The columns of the view that this draw belongs to: half of the picture if the screen is split. */
static void light_columns(const vk_draw *d, u32 *from_x, u32 *to_x) {
    u32 wide = (u32)(d->scissor[1] - d->scissor[0] + 1);
    *from_x = 0;
    *to_x = d->fb_w;
    if (d->scissor[0] < 0 || wide * 2u != d->fb_w || (u32)d->scissor[1] >= d->fb_w) return;
    *from_x = (u32)d->scissor[0];
    *to_x = *from_x + wide;
}

/* Modern sea (ps2_sea.c, sea.glsl).  AC4 draws the ground as tiles whose
   textures are half transparent where there is water, and again with drifting
   cloud shadows, whose texture positions are positions on the map. */
static int sea_ready;       /* this frame's camera is solved */
static int scene_sky;       /* this frame has the sky of a flight */
static int scene_lit;       /* the last one was lit */
static int scene_out;       /* this frame has a sky, clouds or the ground */
static int scene_any;       /* or at least something solid; some lists of draws are only a copy of the last picture */
static int scene_halves;    /* two players share the picture, each with a camera of their own: what needs the camera
                               stays as the game draws it */
static int cloud_card(const vk_draw *d);
static int craft_solid(const vk_draw *d);
static ps2_sky_point scene_skies[2048];     /* the sky's vertices */
static u32 scene_nsky;
static float scene_haze[3] = {0.52f, 0.57f, 0.66f};     /* the fog's colour */
static float scene_air[PS2_SEA_HAZE + 1][4];    /* the haze around the horizon as in sea.glsl, and what the sky has 45 degrees up */
static float scene_reach = 18000.0f;    /* the haze's length in metres */
/* In mission 13 one searches for airships that no frame shows.  In the original's haze the mountains behind them are lost after some
   6 km, so that they stand out dark; with ours, which is thinner everywhere, they were lost before dark mountains. */
#define RAVINES 11u
#define MIST 0.4f
static int air_known;
static int light_known;     /* the light of this mission is; a picture without the sky does not change that */
static int scene_sky_draw(const vk_draw *d) {
    return d->topology == PS2_VK_TRIANGLES && d->fb_w >= 480u && (d->depth & 7u) == 5u && !d->tex_rt
        && d->tex == 0xFFFF && d->first <= rep_nverts && d->count <= rep_nverts - d->first;
}

/* The sky itself, also when it ends at the horizon. */
static int scene_sky_seen(const vk_draw *d) {
    u32 k;
    if (!scene_sky || !scene_sky_draw(d)) return 0;
    for (k = d->first; k < d->first + d->count; k++) {
        double near = nearness(rep_verts[k].z);
        if (rep_verts[k].z > 0.0f && near > 0.96 / land_far && near < SKY_MOST) return 1;
    }
    return 0;
}

static void scene_depth_find(void) {
    struct { double n, q, z, qq, qz, zz, a, b; int ok; } fit[2];     /* the world; a cockpit, or one aircraft */
    double top = 0.0;
    u32 i, k, c;
    memset(fit, 0, sizeof fit);
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        if (d->topology != PS2_VK_TRIANGLES || d->fb_w < 480u || d->first > rep_nverts || d->count > rep_nverts - d->first) continue;
        if (scene_sky_draw(d)) {
            for (k = d->first; k < d->first + d->count; k++) if (rep_verts[k].z > top) top = rep_verts[k].z;
            continue;
        }
        if ((d->depth & 0x1Eu) != 0x1Eu || d->tex == 0xFFFF || d->tex_rt) continue;
        for (k = d->first; k < d->first + d->count; k++) {
            double q = rep_verts[k].q, z = rep_verts[k].z;
            if (!(q > 1.2e-5 && q < 0.2 && z > 0.0 && z < 0.9999)) continue;
            c = q > 1.0 / 600.0;
            fit[c].n += 1.0; fit[c].q += q; fit[c].z += z;
            fit[c].qq += q * q; fit[c].qz += q * z; fit[c].zz += z * z;
        }
    }
    for (c = 0; c < 2; c++) {
        double n = fit[c].n, qq, qz, zz;
        if (n < 12.0) continue;
        qq = fit[c].qq - fit[c].q * fit[c].q / n;
        qz = fit[c].qz - fit[c].q * fit[c].z / n;
        zz = fit[c].zz - fit[c].z * fit[c].z / n;
        if (!(zz > n * 9e-12) || !(qq > 0.0)) continue;             /* all as far: no line to see */
        fit[c].a = qz / qq;
        fit[c].b = fit[c].a * fit[c].q / n - fit[c].z / n;
        /* two lenses in one picture are not one line */
        fit[c].ok = zz - qz * fit[c].a < n * 1e-13 + 1e-9 * zz && fit[c].a > 0.05 && fit[c].a < 500.0 && fit[c].b > 0.0;
    }
    for (c = 0; c < 3; c++) {       /* what fits the sky; the last picture's before a cockpit's */
        double a = c == 1 ? scene_depth[0] : fit[c / 2].a, b = c == 1 ? scene_depth[1] : fit[c / 2].b, sky;
        if (c != 1 && !fit[c / 2].ok) continue;
        sky = (top + b) / a;
        if (top > 0.0 && !(sky > 0.972 / land_far && sky < SKY_MOST)) continue;
        if (top == 0.0 && c == 1 && fit[1].ok) continue;
        scene_depth[0] = a;
        scene_depth[1] = b;
        sky_near = fmax(SKY_LEAST, sky + 1.5e-7 / a);
        sky_deep = top;
        return;
    }
}

static float scene_deep[4];                             /* the water's, if the sea is drawn */
static float scene_fog[2];                              /* the game's fog: so much for each unit, and to begin with */
static int sea_far;         /* the sea goes on beyond the tiles */
static u64 stat_sea, stat_sea_lost, stat_sea_own;
static float land_tint[3] = {90.0f, 89.0f, 90.0f};      /* the colour of the ground's corners: in most missions of all, else their mean */

/* A ground tile.  Those near the aircraft clamp their texture (5), the others show a part of it
   (10).  In most missions the game lays the shadow of the clouds over each, with the same corners.
   Where it does not, the near ones have the colour of the others, but for missions 13 and 17 (ground_find). */
static int like_ground(const vk_draw *d) {
    return d->topology == PS2_VK_TRIANGLES && (d->wrap == 10u || d->wrap == 5u) && (d->blend | 0x100u) == 0x144u
        && (d->depth & 7u) == 7u && d->tex != 0xFFFF && !d->tex_rt && d->fb_w >= 480u && d->count >= 3u;
}
static int sea_ground(const vk_draw *d) {
    const vk_draw *shadow = d + 1;
    const ps2_vk_vertex *v = &rep_verts[d->first];
    if (!like_ground(d)) return 0;
    if (d->wrap == 10u || d->tile || (v->r == land_tint[0] && v->g == land_tint[1] && v->b == land_tint[2])) return 1;
    return d->blend == 0x144u && shadow < rep_draws + rep_ndraws && shadow->tex_rt && !shadow->tex_self
        && shadow->wrap == 15u && shadow->blend == 0x144u && shadow->count == d->count;
}

/* The clouds' shadow on a tile. */
static int sea_shadow(const vk_draw *d) {
    return d->topology == PS2_VK_TRIANGLES && d->fb_w >= 480u && d->tex_rt && !d->tex_self
        && d->wrap == 15u && d->blend == 0x144u && (d->depth & 7u) == 2u;
}

/* The game's fog grows in a straight line with distance; the line is fitted to
   the vertices of the scene, whose fog and 1/distance (q) are both known. */
static struct { double n, d, f, dd, df; u32 color; } light_fog;

static void light_fog_add(const vk_draw *d) {
    const ps2_vk_vertex *v = &rep_verts[d->first];
    double dist, f = 1.0 - v->fog;
    if (!(f > 0.02 && f < 0.98) || !(v->q > 0.0f) || !(v->z > 0.0f)) return;
    dist = 1.0 / nearness(v->z);
    light_fog.n += 1.0;
    light_fog.d += dist;
    light_fog.f += f;
    light_fog.dd += dist * dist;
    light_fog.df += dist * f;
    light_fog.color = d->fogcol;
}

/* The game's glitter on the water: added where the ground tiles left the
   alpha of water. */
static int sea_sparkle(const vk_draw *d) {
    return d->date && d->blend == 0x158u && d->tex != 0xFFFF && !d->tex_rt && d->wrap == 0u && d->fb_w >= 480u;
}

/* The sun's reflection on the water: a round glow, added where the ground tiles left the alpha of water. */
static int sea_sun(const vk_draw *d) {
    return d->date && d->blend == 0x158u && d->tex < ntextures && !d->tex_rt && d->wrap == 5u
        && d->fb_w >= 480u && d->tex_w == 1024.0f && d->count >= 6u;
}

/* The game's haze curtain: flat sheets in the horizon's colours that hide where
   the ground tiles end: eight, 520 units one behind the other. */
static int sea_curtain(const vk_draw *d) {
    const ps2_vk_vertex *v = &rep_verts[d->first];
    return d->blend == 0x164u && d->tex == 0xFFFF && !d->tex_rt && d->fb_w >= 480u
        && d->count >= 3u && v[0].z == v[d->count - 1u].z && nearness(v[0].z) > 0.993 / land_far && nearness(v[0].z) < 1.0 / (land_far - 6500.0);
}

/* 1 if the first triangle of a ground tile shows water in its middle, 0 if
   land, -1 if unknown.  The tile's texture has half the alpha of land there.
   `sum`: the colours of the water are added up in it. */
static int sea_tile_water(const vk_draw *d, double sum[3]) {
    const ps2_vk_vertex *v = &rep_verts[d->first];
    const vk_texture *t = d->tex < ntextures ? &textures[d->tex] : NULL;
    float q = v[0].q + v[1].q + v[2].q;
    const u8 *texel;
    s32 x, y;
    if (!t || !t->rgba || !(q > 0.0f)) return -1;
    x = (s32)((v[0].s + v[1].s + v[2].s) / q * d->tex_w);
    y = (s32)((v[0].t + v[1].t + v[2].t) / q * d->tex_h);
    if (d->wrap == 10u) {
        if (x < d->minu) x = d->minu;
        if (x > d->maxu) x = d->maxu;
        if (y < d->minv) y = d->minv;
        if (y > d->maxv) y = d->maxv;
    }
    if (x < 0 || y < 0 || (u32)x >= t->w || (u32)y >= t->h) return -1;
    texel = &t->rgba[((size_t)(u32)y * t->w + (u32)x) * 4u];
    if (texel[3] <= 90u || texel[3] >= 170u) return 0;
    sum[0] += texel[0] * v->r / 128.0;
    sum[1] += texel[1] * v->g / 128.0;
    sum[2] += texel[2] * v->b / 128.0;
    return 1;
}

/* How much of a picture of the ground is clearly green, from 0 to 1, by the colours that ground.glsl takes for leaves.  In one that shows woods
   it is a fifth and more, even where most trees are bare or in the shade; in dry country less than a tenth. */
static float green_in(vk_texture *t) {
    u32 x, y, n = 0;
    float sum = 0.0f;
    if (!t->rgba) return 0.0f;
    if (t->green_gen == t->generation + 1u) return t->green;
    for (y = 2; y < t->h; y += 4) for (x = 2; x < t->w; x += 4) {
        const u8 *c = &t->rgba[((size_t)y * t->w + x) * 4u];
        const int most = c[0] > c[1] ? c[0] > c[2] ? c[0] : c[2] : c[1] > c[2] ? c[1] : c[2];
        const float red = 0.97f * c[0], g = ((float)c[1] - (red > c[2] ? red : (float)c[2])) / (float)(most ? most : 1), k = (g - 0.065f) / 0.035f, f = k < 0.0f ? 0.0f : k > 1.0f ? 1.0f : k;
        if (most < 8) continue;         /* there is nothing */
        sum += f * f * (3.0f - 2.0f * f);
        n++;
    }
    t->green = n ? sum / (float)n : 0.0f;
    t->green_gen = t->generation + 1u;
    return t->green;
}

/* ---- clouds with volume (ps2_cloud.c, cloud.frag) ----
   AC4 paints each cloud into a small target and draws that as a card facing the
   camera.  With scene_clouds on, one pass draws all of them as one layer with volume
   instead, at the place of the first card. */
static VkImage cloud_img, noise_img, map_img, lit_img;
static VkDeviceMemory cloud_mem, noise_mem, map_mem, lit_mem;
static VkImageView cloud_view, noise_view, map_view, lit_view;
static VkDescriptorSet cloud_img_set, noise_set, map_set;
static VkBuffer noise_buf, map_buf, lit_buf;
static VkDeviceMemory noise_bmem, map_bmem, lit_bmem;
static void *noise_ptr, *map_ptr, *lit_ptr;
static int noise_there, map_there, lit_there;
static int places_make(VkImage *img, VkDeviceMemory *mem, VkImageView *view, VkBuffer *buf, VkDeviceMemory *bmem, void **ptr);
static u32 cloud_w, cloud_h;
static ps2_sea_camera sea_cam;          /* this frame's, if solved */
static int cloud_seen;                  /* there are clouds in this picture */
static u32 cloud_cards;                 /* the game's cards in it */
static double cloud_near;               /* no cloud begins nearer than this, in metres ahead; 0: maybe right here */
static double cloud_far;                /* and so far ahead is the farthest thing that is drawn after them */
static int cloud_ready;                 /* the game's cards are left out */

/* It is tested against the depth but not written to it, as all that the game draws over its solid scene.  The game sets that once,
   as "only what is nearer".  But what gleams on a model of its own accord, such as the solar panels of mission 7, is drawn with
   "nearer or as near", and that then goes for all that comes after it. */
static int tested_only(const vk_draw *d) { return (d->depth & 0xFEu) == 0x1Au; }

static int cloud_card(const vk_draw *d) {
    return d->tex_rt && !d->tex_self && d->blend == 0x144u && tested_only(d) && d->wrap == 0u
        && (d->frag_flags & 0x10004u) == 4u && d->fb_w >= 480u && d->topology == PS2_VK_TRIANGLES && d->count >= 6u;
}

/* The original's weather (func_0019FFF0), all of which sinks straight down.  Some 200 small puffs, one picture of
   its sheet of particles, 20 to 250 m ahead: over Gnome Ravine they are everywhere, and it snows; in the first
   mission they are the rain under the thick clouds, which over the dark sea looks like flashing dots. */
static int falling_flakes(const vk_draw *d) {
    u32 k;
    if (d->blend != 0x144u || !tested_only(d) || d->wrap != 5u || d->topology != PS2_VK_TRIANGLES || d->fb_w < 480u
        || d->tex == 0xFFFF || d->tex_rt || d->tex_self || d->tex_w != 256.0f || d->tex_h != 256.0f
        || !d->count || d->first > rep_nverts || d->count > rep_nverts - d->first) return 0;
    for (k = d->first; k < d->first + d->count; k++) {
        const ps2_vk_vertex *v = &rep_verts[k];         /* the second picture of the second row, a little wider */
        if (v->q != 1.0f || v->s < 0.09f || v->s > 0.285f || v->t < 0.12f || v->t > 0.255f) return 0;
    }
    return 1;
}

/* Over Crowne Beach the rain is one draw of thin lines, all of them in the colour of the weather. */
#define GAME_WEATHER 0x2B854Cu          /* holds where that is: red, green, blue, strength */
static int falling_rain(const vk_draw *d) {
    u32 k, at = 0;
    if (d->blend != 0x144u || !tested_only(d) || d->wrap != 5u || d->topology != PS2_VK_LINES || d->fb_w < 480u
        || d->tex != 0xFFFF || d->tex_rt || d->tex_self || !ps2_ram
        || !d->count || d->first > rep_nverts || d->count > rep_nverts - d->first) return 0;
    memcpy(&at, ps2_ram + GAME_WEATHER, 4);
    at &= 0x1FFFFFFFu;
    if (at < 0x100000u || at > 0x1FFFFFCu) return 0;
    for (k = d->first; k < d->first + d->count; k++) {
        const ps2_vk_vertex *v = &rep_verts[k];
        if (v->r != ps2_ram[at] || v->g != ps2_ram[at + 1u] || v->b != ps2_ram[at + 2u]) return 0;
    }
    return 1;
}

/* The game's own camera and sun, from its memory (SLUS-20152).  The picture being drawn
   is a frame older than the matrix, so the last few are kept; the ground says which one
   belongs to it. */
#define GAME_VIEW 0x4D0050u
#define GAME_LENS_X 0x4D0090u
#define GAME_LENS_Y 0x4D00A4u
#define GAME_CLOCK 0x4D15E0u            /* steps of the scene, as in ps2_wreck.c */
#define GAME_SUN 0x2A2A60u
#define GAME_LIGHT 0x2A2AF0u            /* the sun's colour, a second light's, and at +0x40 what is everywhere */
#define GAME_MAP 0x29F377u              /* one byte: the number of the map with its mission, 1 to 34 */
#define GAME_CRAFT 0x4CFF90u            /* the aircraft that is flown or watched: x, y, z, 1, pitch, yaw, roll */
#define GAME_SEAT 0x4D0210u             /* the matrix of the second camera, which draws the cockpit: it leans, see ps2_camera.c */
#define GAME_PLAYER 0x440u              /* the view, the lens, the aircraft and the seat of the second player are so much further on */
static const u8 *player_ram(void) { return ps2_ram + scene_view * GAME_PLAYER; }
static double scene_craft[3][3];        /* its right, down and nose in the picture's axes */
static double craft_eye[3];             /* the camera from there, in metres along the same three */
static int craft_ahead;                 /* the camera is where the pilot's head is */

static double scene_lean[3][3];         /* the same as scene_craft for the cockpit and its glass */

/* The same for a camera of the game, just read. */
static void craft_seen(const ps2_cloud_camera *cam, double out[3][3], double lean[3][3]) {
    const float *g = (const float *)(player_ram() + GAME_CRAFT);
    double ca, sa, cb, sb, cc, sc, a[3][3], gap = 0.0;
    ps2_cloud_camera seat;
    int i, k;
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) out[i][k] = lean[i][k] = i == k;
    craft_ahead = 0;
    if (!cam->ok) return;
    for (i = 0; i < 7; i++) if (!isfinite(g[i])) return;
    /* game axes: x east, y down, z north */
    gap = fmax(gap, fabs(cam->at[0] - g[0] / 4.92));
    gap = fmax(gap, fabs(cam->at[1] - g[2] / 4.92));
    gap = fmax(gap, fabs(cam->at[2] + g[1] / 4.92));
    if (gap > 45.0) return;
    ca = cos(g[4]); sa = sin(g[4]); cb = cos(g[5]); sb = sin(g[5]); cc = cos(g[6]); sc = sin(g[6]);
    a[0][0] = cb * cc + sb * sa * sc;  a[0][2] = -ca * sc; a[0][1] = -sb * cc + cb * sa * sc;
    a[1][0] = -cb * sc + sb * sa * cc; a[1][2] = -ca * cc; a[1][1] = sb * sc + cb * sa * cc;
    a[2][0] = sb * ca;                 a[2][2] = sa;       a[2][1] = cb * ca;
    for (i = 0; i < 3; i++)
        craft_eye[i] = a[i][0] * (cam->at[0] - g[0] / 4.92) + a[i][1] * (cam->at[1] - g[2] / 4.92)
                     + a[i][2] * (cam->at[2] + g[1] / 4.92);
    craft_ahead = fabs(craft_eye[0]) < 1.0 && craft_eye[1] > -4.0 && craft_eye[1] < 0.5 && craft_eye[2] > 2.0 && craft_eye[2] < 14.0;
    for (i = 0; i < 3; i++) {
        out[i][0] = a[i][0] * cam->right[0] + a[i][1] * cam->right[1] + a[i][2] * cam->right[2];
        out[i][1] = a[i][0] * cam->down[0] + a[i][1] * cam->down[1] + a[i][2] * cam->down[2];
        out[i][2] = a[i][0] * cam->ahead[0] + a[i][1] * cam->ahead[1] + a[i][2] * cam->ahead[2];
    }
    if (!ps2_cloud_game_camera((const float *)(player_ram() + GAME_SEAT), cam->fx, cam->fy, 512.0f, 448.0f, &seat)) seat = *cam;
    for (i = 0; i < 3; i++) {
        lean[i][0] = a[i][0] * seat.right[0] + a[i][1] * seat.right[1] + a[i][2] * seat.right[2];
        lean[i][1] = a[i][0] * seat.down[0] + a[i][1] * seat.down[1] + a[i][2] * seat.down[2];
        lean[i][2] = a[i][0] * seat.ahead[0] + a[i][1] * seat.ahead[1] + a[i][2] * seat.ahead[2];
    }
}

/* What the game's memory says about its camera and its aircraft.  It is read whenever a picture is shown, and
   the game is ahead of that by then: by a step or two, or by none when it is slow and its last picture is shown
   once more.  So the last few that differ are kept. */
#define GAME_STATES 5u
typedef struct {
    ps2_cloud_camera cam;
    double craft[3][3], lean[3][3];
    ps2_wreck_world world;
    ps2_cloud_layer clouds, ice;
    ps2_flame_world flames;
    u32 clock, first;                   /* the game's steps; the first reading that said so */
} game_state;
static game_state game[GAME_STATES + 1u];       /* the newest first; the one more: from between two of them */
static u32 game_at;                     /* the one that belongs to the picture */
static u32 game_reading, game_late = 1; /* readings so far; how many of them ago it was the newest */
static u32 game_wrong;                  /* for how many pictures none has fitted */

static int same_camera(const ps2_cloud_camera *a, const ps2_cloud_camera *b) {
    return a->ok == b->ok && !memcmp(a->right, b->right, offsetof(ps2_cloud_camera, cx) - offsetof(ps2_cloud_camera, right));
}

/* All those of a map that have been seen so far tell what country it is: green_steps goes from 0, dry, to 4, with woods.  GREEN_KNOWN and more: with woods,
   but they are not green (ps2_land_wooded): 8 and 12. */
#define GREEN_KNOWN 8u
static float greens;
static u32 green_pictures, green_map, green_steps;
static void green_count(vk_texture *t) {
    float f;
    if (t->green_map == green_map) return;
    t->green_map = green_map;
    greens += green_in(t);
    green_pictures++;
    if (green_steps >= GREEN_KNOWN) return;
    f = 4.0f * (greens / (float)green_pictures - 0.11f) / 0.06f;
    f = f < 0.0f ? 0.0f : f > 4.0f ? 4.0f : f;
    if (fabsf(f - (float)green_steps) > 0.7f) green_steps = (u32)(f + 0.5f);
}

/* The card must be done with it. */
static void grown_free(vk_texture *t) {
    vkDestroyImageView(dev, t->grown_view, NULL);
    vkDestroyImage(dev, t->grown, NULL);
    vkFreeMemory(dev, t->grown_mem, NULL);
    t->grown = VK_NULL_HANDLE;
    t->grown_of = 0;
}

/* On another map all of that begins anew, and what was found for the last one is given back. */
static void green_begin(void) {
    static u32 last = ~0u;
    const u32 now = ps2_ram ? ps2_ram[GAME_MAP] : 0u;
    u32 i, n = 0;
    if (now == last) return;
    last = now;
    green_map++;
    greens = 0.0f;
    green_pictures = 0;
    green_steps = ps2_land_wooded(now) ? 4u + 4u * (u32)ps2_land_wooded(now) : 0u;
    for (i = 0; i < ntextures; i++) n += textures[i].grown != VK_NULL_HANDLE;
    if (!n) return;
    vkDeviceWaitIdle(dev);
    for (i = 0; i < ntextures; i++) {
        if (textures[i].grown) grown_free(&textures[i]);
    }
}

static void game_read(void) {
    static game_state now;
    now = game[0];
    now.cam.ok = 0;
    if (ps2_cfg.scene_wrecks) ps2_wreck_read(ps2_ram, &now.world);
    if (ps2_ram) {
        memcpy(&now.clock, ps2_ram + GAME_CLOCK, 4);
        ps2_cloud_game_camera((const float *)(player_ram() + GAME_VIEW), *(const float *)(player_ram() + GAME_LENS_X),
                              *(const float *)(player_ram() + GAME_LENS_Y), 512.0f, 448.0f, &now.cam);
        craft_seen(&now.cam, now.craft, now.lean);
    }
    ps2_cloud_layer_read(ps2_ram, &now.clouds);
    ps2_cloud_ice_read(ps2_ram, &now.ice);
    ps2_flame_read(ps2_ram, &now.flames);
    game_reading++;
    if (now.clock != game[0].clock || !same_camera(&now.cam, &game[0].cam)) {
        memmove(&game[1], &game[0], (GAME_STATES - 1u) * sizeof *game);
        now.first = game_reading;
    }
    game[0] = now;
    for (game_at = 0; game_at + 1u < GAME_STATES && game[game_at].first + game_late > game_reading; game_at++) {}
}

static void game_between(const game_state *then, const game_state *now, double t, game_state *to) {
    int i, k;
    *to = *then;
    ps2_cloud_camera_between(&then->cam, &now->cam, t, &to->cam);
    ps2_wreck_between(&then->world, &now->world, t, &to->world);
    ps2_flame_between(&then->flames, &now->flames, t, &to->flames);
    for (k = 0; k < 2; k++) {
        to->clouds.moved[k] += t * (now->clouds.moved[k] - then->clouds.moved[k]);
        to->ice.moved[k] += t * (now->ice.moved[k] - then->ice.moved[k]);
    }
    to->clouds.age += t * (now->clouds.age - then->clouds.age);
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) {
        to->craft[i][k] += t * (now->craft[i][k] - then->craft[i][k]);
        to->lean[i][k] += t * (now->lean[i][k] - then->lean[i][k]);
    }
}

/* The middle of this view, in the game's pixels; w: how many the picture has. */
static double view_middle(double w) { return view_split ? 0.5 * (view_from + view_to) : 0.5 * w; }

static u32 game_fits(const ps2_cloud_camera *cam, const ps2_sea_point *corner, u32 n, int cut) {
    return cut ? ps2_land_lies(ps2_ram, cam, corner, n) : ps2_land_fits(cam, corner, n);
}

/* Whether a draw lies on the map as one of the last cameras sees it. */
static int on_the_map(const vk_draw *d) {
    const u32 n = d->count < 24u ? d->count : 24u;
    ps2_sea_point corner[24];
    ps2_cloud_camera cam;
    u32 i, k;
    for (i = 0; i < n; i++) {
        const ps2_vk_vertex *v = &rep_verts[d->first + i];
        corner[i].x = v->x; corner[i].y = v->y; corner[i].q = v->q;
    }
    for (k = 0; k < GAME_STATES; k++) {
        if (!game[k].cam.ok || (k && same_camera(&game[k].cam, &game[k - 1u].cam))) continue;
        cam = game[k].cam;
        cam.cx = view_middle(d->fb_w) + 0.5;
        cam.cy = 0.5 * (d->scissor[3] + 1) + 0.5;
        if (ps2_land_lies(ps2_ram, &cam, corner, n) >= n - n / 8u) return 1;
    }
    return 0;
}

/* Finds the colour of the ground, and the near tiles that it does not tell.  In missions 13 and 17 every corner has a colour of its own,
   and nothing lies over the tiles.  There the near ones are known by the far ones that the game draws right before or after them; and
   with none of those in view, as in a dive, because they lie on the map.  Between two readings of the camera nothing does: then what
   looks like a tile is one, if some were there less than half a second ago. */
static void ground_find(void) {
    static u32 since = 1000u;               /* so many pictures ago some lay there */
    double sum[3] = { 0.0, 0.0, 0.0 };
    u32 i, k, to, n = 0;
    int some = 0;
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        if (!like_ground(d) || d->wrap != 10u) continue;
        for (k = d->first; k < d->first + d->count; k++, n++) {
            sum[0] += rep_verts[k].r;
            sum[1] += rep_verts[k].g;
            sum[2] += rep_verts[k].b;
        }
    }
    if (n) for (k = 0; k < 3u; k++) land_tint[k] = (float)(sum[k] / n);
    for (i = 0; i < rep_ndraws; i = to + 1u) {
        int far = 0;
        for (to = i; to < rep_ndraws && like_ground(&rep_draws[to]); to++) if (rep_draws[to].wrap == 10u) far = 1;
        for (k = i; k < to; k++) {
            vk_draw *d = &rep_draws[k];
            d->tile = 0;
            if (sea_ground(d)) continue;
            d->tile = (u16)(far || on_the_map(d));
            some |= d->tile;
        }
    }
    since = some ? 0u : since + (since < 1000u);
    if (!some && !n && since < 30u) for (i = 0; i < rep_ndraws; i++) if (like_ground(&rep_draws[i])) rep_draws[i].tile = 1;
}

/* Finds which of them belongs to the picture: the one that puts most of the ground's corners on the map.  Low
   over hills the game cuts off nearly all it draws, so that a few must do; by chance not even those would fit.
   Where it cuts off all, as straight above the water, they lie on the ground at least.  Without a view of the
   ground its aircraft tell.  While nothing moves it is as late as the one before. */
static void game_find(const ps2_sea_point *corner, u32 n, float w, float h) {
    static float usual;                 /* the part of them that fits */
    const int ground = n >= 12u;
    int cut;                            /* all of them are cut off: only a few tiles can be */
    u32 fits[GAME_STATES], most = 0, i, k, j, best = game_at;
    float all;
    for (k = 0; k < GAME_STATES; k++) { /* the game draws its picture half a pixel to the right and down */
        game[k].cam.cx = view_middle(w) + 0.5;
        game[k].cam.cy = 0.5 * h + 0.5;
        fits[k] = !ground ? rep_models && ps2_cfg.scene_wrecks ? ps2_wreck_fits(&game[k].world, rep_models, &game[k].cam) : 0u
                : k && same_camera(&game[k].cam, &game[k - 1u].cam) ? fits[k - 1u] : game_fits(&game[k].cam, corner, n, 0);
        if (fits[k] > most) most = fits[k];
    }
    cut = ground && n < 100u && most <= 2u;
    if (cut) for (k = 0; k < GAME_STATES; k++)
        fits[k] = k && same_camera(&game[k].cam, &game[k - 1u].cam) ? fits[k - 1u] : game_fits(&game[k].cam, corner, n, 1);
    for (k = 0; k < GAME_STATES; k++) if (fits[k] > fits[best] + (ground ? fits[best] / 16u + 2u : 0u)) best = k;
    if (best != game_at) {
        const u32 from = game_reading - game[best].first, to = best ? game_reading + 1u - game[best - 1u].first : 0u;
        game_late = game_late > from ? from : game_late < to ? to : game_late;
        if (game_late > 3u) game_late = 3u;
        game_at = best;
    }
    if (!ground) return;
    most = fits[best];
    all = (float)ps2_land_tested(n);
    /* It may have made two steps before it was read again, and show the one between; or its camera was read
       while that was being written. */
    if ((float)most < 0.95f * (cut ? 1.0f : usual) * all) for (i = 0; i + 1u < GAME_STATES; i++) for (k = i + 1u; k < GAME_STATES && k < i + 3u; k++) {
        const u32 steps = game[i].clock - game[k].clock, parts = steps > 2u ? steps : 2u;
        ps2_cloud_camera cam;
        if (!game[i].cam.ok || !game[k].cam.ok || parts > 4u || same_camera(&game[i].cam, &game[k].cam)) continue;
        for (j = 1; j < parts; j++) {
            u32 now;
            ps2_cloud_camera_between(&game[k].cam, &game[i].cam, (double)j / parts, &cam);
            if ((now = game_fits(&cam, corner, n, cut)) <= most + most / 16u + 2u) continue;
            most = now;
            game_between(&game[k], &game[i], (double)j / parts, &game[GAME_STATES]);
            game_at = GAME_STATES;
        }
    }
    if (!cut) usual = fmaxf((float)most / all, 0.9f * usual);
    game_wrong = (float)most > (cut ? 0.75f * all : 2.0f) ? 0 : game_wrong + 1u;
}

static int cloud_camera(float w, float h, ps2_cloud_camera *cam) {
    const game_state *g = &game[game_at];
    memcpy(scene_craft, g->craft, sizeof scene_craft);
    memcpy(scene_lean, g->lean, sizeof scene_lean);
    if (game_wrong >= 5u || !g->cam.ok) {
        if (sea_cam.ok) ps2_cloud_sea_camera(&sea_cam, cam);
        return sea_cam.ok;
    }
    *cam = g->cam;
    cam->cx = view_middle(w) + 0.5;
    cam->cy = 0.5 * h + 0.5;
    return 1;
}

/* ---- explosions, smoke and trails ----
   Sprites with clamped textures, tested against the depth but not written to it, after the
   solid scene.  gs.frag redraws them as its KIND says: lit smoke, or fire. */
#define EFFECT_NONE 0u
static float effect_sun[4];             /* direction to the sun: right, down, ahead; w: 1 when ready */

static u32 effect_kind(const vk_draw *d) {
    const ps2_vk_vertex *v;
    if (d->topology != PS2_VK_TRIANGLES || d->wrap != 5u || !tested_only(d) || d->fb_w < 480u
        || (d->frag_flags & 0x10003u) || (d->tex == 0xFFFF && !d->tex_rt) || d->tex_self || d->clut_tex
        || d->clut_rt || d->date || !d->count || d->first >= rep_nverts) return EFFECT_NONE;
    if (d->blend == 0x148u && (d->depth & 1u) == 0u && !(d->frag_flags & 4u) && !d->tex_rt) return EFFECT_NONE;     /* such a gleam */
    if (d->blend == 0x148u) return EFFECT_FIRE;
    if (d->blend != 0x144u) return EFFECT_NONE;
    v = &rep_verts[d->first];
    return v->r + v->g + v->b < 96.0f ? EFFECT_SMOKE : EFFECT_TRAIL;
}

/* The game draws its explosions nearer than they are, so that no aircraft hides its own: the stored depth of all that is
   on their sheet of pictures grows by up to a quarter, with two of its cameras by half (func_001F1678 and others).  So does
   the depth of the dust they raise; that is one picture, 32 texels wide, on a sheet with others.
   0: not such a draw, 1: by up to a quarter, 2: by half; and 4: only the dust in it. */
#define GAME_EFFECTS 0x4106B4u          /* a pointer; 0x62594 bytes on is the number of the camera */
#define ONLY_DUST 4u
static u32 drawn_nearer(const vk_draw *d) {
    const int sheet = d->tex_rt && d->tex_w == 1024.0f && d->tex_h == 1024.0f, dust = !d->tex_rt && d->tex != 0xFFFF && d->tex_w == 256.0f && d->tex_h == 256.0f && (d->frag_flags & 4u);
    u32 at, camera = 0;
    if ((!sheet && !dust) || d->wrap != 5u) return 0;
    if (ps2_ram) {
        memcpy(&at, ps2_ram + GAME_EFFECTS, 4);
        if (at < 0x1F00000u) camera = ps2_ram[at + 0x62594u];
    }
    return (camera == 3u || camera == 24u ? 2u : 1u) | (dust ? ONLY_DUST : 0u);
}

static int in_dust(const ps2_vk_vertex *v) { return v->s > 63.0f && v->s < 97.0f && v->t > 63.0f && v->t < 97.0f; }      /* 64 to 96 texels, both ways */

/* The depth it would have had: gs.frag has the same rule. */
static double depth_before(double z, u32 nearer) {
    z *= 16777215.0;
    if (nearer == 1u) z = fmin(z, fmax(0.8 * z, sqrt(1e8 + 24000.0 * z) - 1e4));
    if (nearer == 2u) z /= 1.5;
    return z / 16777215.0;
}

/* Smoke, trails and fire, which far away are only lines and points: laid over the scene or added to it, and hidden by what
   is solid.  How many metres ahead the farthest place of one is; 0: it is something else. */
static double effect_far(const vk_draw *d) {
    const u32 nearer = drawn_nearer(d);
    double z = 1.0;
    u32 k;
    if ((d->blend != 0x144u && d->blend != 0x148u) || (d->depth & 6u) != 2u || d->clut_rt || d->clut_tex || d->tex_self
        || d->count > rep_nverts - d->first) return 0.0;
    for (k = 0; k < d->count; k++) {
        const ps2_vk_vertex *v = &rep_verts[d->first + k];
        z = fmin(z, depth_before(v->z, !(nearer & ONLY_DUST) || in_dust(v) ? nearer & 3u : 0u));
    }
    return 1.0 / (4.92 * fmax(nearness((float)z), 1e-6));
}

/* The hot air behind engines: patches of the picture copied onto itself, a little shifted and lighter, through
   a mask of wavy lines.  At a higher resolution than the game's that blurs the flame, doubles the edges of
   the aircraft as far as its wings, and leaves a thin light line beside each patch, where its mask ends. */
static int hot_air(const vk_draw *d) {
    return d->tex_self && d->blend == 0x154u && d->fix == 128u && d->wrap == 5u && tested_only(d) && d->fb_w >= 480u;
}

/* ---- afterburners (ps2_flame.c, flame.frag) ----
   Where they are is in the game's memory.  Its sprites for them, a disc in the nozzle and a row of puffs behind it, each made of
   four triangles around its middle, are taken out of the picture, and the flame is drawn in the place of the disc.  The game
   leaves out every sprite whose middle is not in the picture, and with them went half of a flame that was still to be seen. */
static ps2_flame flame[PS2_FLAME_MOST];
static u32 flame_engine[PS2_FLAME_MOST], flames;    /* which of the game's engines it belongs to */
static u32 flame_after[PS2_FLAME_MOST];             /* the draw that had its disc, or as much as was there of it; or: */
#define FLAME_ALONE 0xFFFFFFFFu                     /* the game has left out all of it, and nothing that is farther away comes after the solid scene */
static int flame_alone;                             /* there is such a one, and it is still to be drawn */
static u64 stat_flames;

static ps2_cloud_camera scene_cam;      /* the picture's camera */
static float scene_sun[4];              /* direction to the sun, east, north, up; w: 1 when ready */
static ps2_light_scene scene_light;
static ps2_cloud_layer sky;             /* the game's clouds */
static ps2_cloud_flight flight;
static int flight_on;                   /* the clouds act on the aircraft flown */
static int scene_snow;                  /* they hold snow: nothing gets wet, and the game's own flakes fall */
static u8 *noise_kept, *swell_kept;     /* the values of noise_img, and what goes into every map_img; */
static u8 *ice_kept;                    /* this instead for clouds of ice */
static u8 *more_kept;                   /* where new ones come when there have to be more */
static u8 map_kept[PS2_CLOUD_MAP_BYTES];        /* the values of map_img */
static u8 lit_kept[PS2_LIGHT_BYTES];            /* and of lit_img: the light on the land of this mission */

/* It snows over Gnome Ravine (11: Safe Return, 20: for two players).  Snow and ice cover the ground of The
   Northern Eye (3) and Ice Creek (18: Breaking Arrows, 23: a trial), where the game has no clouds near enough
   to fly into. */
static int snow_map(void) {
    u32 map = ps2_ram ? ps2_ram[GAME_MAP] : 0u;
    return map == 11u || map == 20u || map == 3u || map == 18u || map == 23u;
}

static void noise_compute(void) {       /* takes a tenth of a second: done while the program starts */
    const u32 n = PS2_CLOUD_NOISE;
    if (!noise_kept && (noise_kept = malloc(4u * n * n * n))) ps2_cloud_noise(noise_kept);
    if (!swell_kept && (swell_kept = malloc((size_t)PS2_CLOUD_MAP * PS2_CLOUD_MAP))) ps2_cloud_swell(swell_kept);
    if (!ice_kept && (ice_kept = malloc((size_t)PS2_CLOUD_MAP * PS2_CLOUD_MAP))) ps2_cloud_ice(ice_kept);
    if (!more_kept && (more_kept = malloc((size_t)PS2_CLOUD_MAP * PS2_CLOUD_MAP))) ps2_cloud_more(more_kept);
}

static void cloud_prepare(vk_frame *fr) {
    static ps2_cloud_uniform u;
    static u8 map_of[65536];            /* the game's map that map_kept is made from, */
    static int few_of;                  /* and whether it has few clouds, */
    static double cover_of, ice_of;     /* how much of the sky they cover, and those of ice */
    static float ice_limit;
    static int gaps_of;                 /* how many gaps it has */
    static float w = 512.0f, h = 448.0f;
    const ps2_cloud_layer *ice;
    ps2_cloud_camera cam;
    u32 i;
    int k;
    cloud_ready = flight_on = cloud_seen = 0;
    scene_snow = snow_map();
    effect_sun[3] = scene_sun[3] = 0.0f;
    if (!ps2_cfg.scene_lighting || !light_ok || !scene_any) return;
    for (i = cloud_cards = 0; i < rep_ndraws; i++) if (cloud_card(&rep_draws[i])) {
        w = (float)rep_draws[i].fb_w;
        h = (float)(rep_draws[i].scissor[3] + 1);
        cloud_cards++;
    }
    if (!cloud_camera(w, h, &cam)) return;
    cam.depth[0] = scene_depth[0];
    cam.depth[1] = scene_depth[1];
    u.depth[0] = (float)scene_depth[0];
    u.depth[1] = (float)scene_depth[1];
    u.depth[2] = (float)(sky_near * scene_depth[0] - scene_depth[1]);
    u.sun[0] = -0.5f; u.sun[1] = -0.3f; u.sun[2] = 0.812f;
    if (ps2_ram) {
        const float *s = (const float *)(ps2_ram + GAME_SUN);
        float size = s[0] * s[0] + s[1] * s[1] + s[2] * s[2];
        if (size > 0.99f && size < 1.01f) { u.sun[0] = s[0]; u.sun[1] = s[2]; u.sun[2] = -s[1]; }
    }
    scene_cam = cam;
    memcpy(scene_sun, u.sun, 3 * sizeof(float));
    scene_sun[3] = 1.0f;
    if (trace_frame && stat_frames == trace_frame)
        ps2_log("camera: right %.5f,%.5f,%.5f down %.5f,%.5f,%.5f ahead %.5f,%.5f,%.5f lens %.2f,%.2f sun %.5f,%.5f,%.5f depth %.4f,%.3e",
                cam.right[0], cam.right[1], cam.right[2], cam.down[0], cam.down[1], cam.down[2],
                cam.ahead[0], cam.ahead[1], cam.ahead[2], cam.fx, cam.fy, u.sun[0], u.sun[1], u.sun[2], cam.depth[0], cam.depth[1]);
    if (ps2_cfg.scene_effects && effects_ok) {
        u32 k;
        memset(effect_sun, 0, sizeof effect_sun);
        for (k = 0; k < 3; k++) {
            effect_sun[0] += u.sun[k] * (float)cam.right[k];
            effect_sun[1] += u.sun[k] * (float)cam.down[k];
            effect_sun[2] += u.sun[k] * (float)cam.ahead[k];
        }
        effect_sun[3] = 1.0f;
    }
    if (scene_halves) {
        scene_sun[3] = 0.0f;
        return;
    }
    memset(&scene_light, 0, sizeof scene_light);
    if (!ps2_ram) return;
    memcpy(scene_light.way, u.sun, sizeof scene_light.way);
    for (k = 0; k < 3; k++) {
        const float *light = (const float *)(ps2_ram + GAME_LIGHT);
        scene_light.sun[k] = light[k];
        scene_light.second[k] = light[4 + k];
        scene_light.all[k] = light[16 + k];
        scene_light.horizon[k] = scene_air[PS2_SEA_HAZE_LOW + 5][k];
        scene_light.high[k] = scene_air[PS2_SEA_HAZE][k];
    }
    scene_light.sky = light_known;
    if (!ps2_cfg.scene_clouds || !cloud_ok || !fr->cloud_set) return;
    sky = game[game_wrong < 5u ? game_at : 0u].clouds;
    ice = &game[game_wrong < 5u ? game_at : 0u].ice;
    noise_compute();
    if (!noise_kept || !swell_kept || !ice_kept || !more_kept) return;
    if ((sky.any || sky.shades || ice->any)
        && (map_there == 0 || few_of != sky.few || cover_of != sky.cover || ice_of != ice->cover || gaps_of < ps2_cloud_gaps(ps2_ram, &sky, NULL)
            || memcmp(map_of, ps2_ram + sky.map, sizeof map_of))) {      /* another mission */
        memcpy(map_of, ps2_ram + sky.map, sizeof map_of);
        few_of = sky.few;
        cover_of = sky.cover;
        ice_of = ice->cover;
        ice_limit = ps2_cloud_ice_limit(ice_kept, ice_of);
        ps2_cloud_map(map_of, ice->any ? ice_kept : swell_kept, more_kept, cover_of, few_of, map_kept);
        gaps_of = ps2_cloud_gaps(ps2_ram, &sky, map_kept);
        map_there = map_img || places_make(&map_img, &map_mem, &map_view, &map_buf, &map_bmem, &map_ptr) == 0;
    }
    flight_on = ps2_cfg.scene_flight != 0;
    if (!ps2_cloud_game_light(ps2_ram, u.lit, u.shade)) return;
    u.shade[3] = 0.0f;
    if (ice->any) ps2_light_ice(&scene_light, u.lit, u.shade);
    scene_light.cover = sky.any ? (float)sky.cover : 0.0f;
    if (light_known) {
        if (!ice->any) ps2_light_clouds(&scene_light, u.lit, u.shade);
        u.shade[3] = ps2_light_through(&scene_light, u.lit, u.shade);
        ps2_light_glow(&scene_light, u.glow);
    }
    cloud_ready = 1;
    cloud_near = ps2_cloud_view(ice->any ? ice : &sky, &cam, w, h, &u);
    if (ice->any) u.right[3] = ice_limit;
    cloud_seen = cloud_near >= 0.0;
    u.ahead[3] = ps2_cfg.scene_clouds == 1 ? 20.0f : ps2_cfg.scene_clouds == 2 ? 30.0f : 44.0f;
    memcpy(u.fog, scene_haze, sizeof scene_haze);
    memcpy(u.high, air_known ? scene_air[PS2_SEA_HAZE] : scene_haze, sizeof scene_haze);
    for (i = 0; i < PS2_SEA_HAZE; i++) memcpy(u.haze[i], air_known ? scene_air[i] : scene_haze, sizeof scene_haze);
    u.fog[3] = air_known ? scene_reach : 18000.0f;
    memcpy(fr->cloud_ptr, &u, sizeof u);
}

static int noise_make(void) {
    VkImageCreateInfo ii;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    VkImageViewCreateInfo vi;
    const u32 n = PS2_CLOUD_NOISE;
    memset(&ii, 0, sizeof ii);
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_3D;
    ii.format = VK_FORMAT_R8G8B8A8_UNORM;
    ii.extent.width = ii.extent.height = ii.extent.depth = n;
    ii.mipLevels = ii.arrayLayers = 1;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(dev, &ii, NULL, &noise_img) != VK_SUCCESS) return -1;
    vkGetImageMemoryRequirements(dev, noise_img, &req);
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(dev, &ai, NULL, &noise_mem) != VK_SUCCESS
        || vkBindImageMemory(dev, noise_img, noise_mem, 0) != VK_SUCCESS) return -1;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = noise_img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_3D;
    vi.format = ii.format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(dev, &vi, NULL, &noise_view) != VK_SUCCESS) return -1;
    if (make_buffer(4u * n * n * n, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                    &noise_buf, &noise_bmem, &noise_ptr) != 0) return -1;
    noise_compute();
    if (!noise_kept) return -1;
    memcpy(noise_ptr, noise_kept, 4u * n * n * n);
    noise_set = alloc_set_s(noise_view, sampler_mip);
    return noise_set ? 0 : -1;
}

static void noise_upload(VkCommandBuffer cmd) {         /* once, outside of any rendering */
    VkBufferImageCopy r;
    if (noise_there) return;
    barrier(cmd, noise_img, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&r, 0, sizeof r);
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.imageSubresource.layerCount = 1;
    r.imageExtent.width = r.imageExtent.height = r.imageExtent.depth = PS2_CLOUD_NOISE;
    vkCmdCopyBufferToImage(cmd, noise_buf, noise_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    barrier(cmd, noise_img, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    noise_there = 1;
}

/* The map of the clouds, and that of the light on the land, with all their sizes; both have as many places.  map_there,
   lit_there: 0 not made, 1 to be handed over, 2 in the picture. */
_Static_assert(PS2_LAND_PLACES == PS2_CLOUD_MAP && PS2_LIGHT_LEVELS == PS2_CLOUD_LEVELS && PS2_LIGHT_BYTES == PS2_CLOUD_MAP_BYTES, "one size for both maps");
static int places_make(VkImage *img, VkDeviceMemory *mem, VkImageView *view, VkBuffer *buf, VkDeviceMemory *bmem, void **ptr) {
    VkImageCreateInfo ii;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    VkImageViewCreateInfo vi;
    memset(&ii, 0, sizeof ii);
    ii.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = VK_FORMAT_R8G8_UNORM;
    ii.extent.width = ii.extent.height = PS2_CLOUD_MAP;
    ii.extent.depth = ii.arrayLayers = 1;
    ii.mipLevels = PS2_CLOUD_LEVELS;
    ii.samples = VK_SAMPLE_COUNT_1_BIT;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    ii.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(dev, &ii, NULL, img) != VK_SUCCESS) return -1;
    vkGetImageMemoryRequirements(dev, *img, &req);
    memset(&ai, 0, sizeof ai);
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = find_mem(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(dev, &ai, NULL, mem) != VK_SUCCESS
        || vkBindImageMemory(dev, *img, *mem, 0) != VK_SUCCESS) return -1;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = *img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = ii.format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = PS2_CLOUD_LEVELS;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(dev, &vi, NULL, view) != VK_SUCCESS) return -1;
    return make_buffer(PS2_CLOUD_MAP_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                       VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buf, bmem, ptr);
}

static void places_upload(VkCommandBuffer cmd, VkImage img, VkBuffer buf, void *to, const u8 *from_kept) {
    VkBufferImageCopy r[PS2_CLOUD_LEVELS];
    VkImageMemoryBarrier2 b;
    VkDeviceSize from = 0;
    u32 k;
    vkDeviceWaitIdle(dev);                              /* the last pictures may still read it */
    memcpy(to, from_kept, PS2_CLOUD_MAP_BYTES);
    barrier_fill(&b, img, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    b.subresourceRange.levelCount = PS2_CLOUD_LEVELS;
    barrier_flush(cmd, &b, 1);
    memset(r, 0, sizeof r);
    for (k = 0; k < PS2_CLOUD_LEVELS; k++) {
        const u32 side = PS2_CLOUD_MAP >> k;
        r[k].bufferOffset = from;
        r[k].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r[k].imageSubresource.mipLevel = k;
        r[k].imageSubresource.layerCount = 1;
        r[k].imageExtent.width = r[k].imageExtent.height = side;
        r[k].imageExtent.depth = 1;
        from += 2u * side * side;
    }
    vkCmdCopyBufferToImage(cmd, buf, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, PS2_CLOUD_LEVELS, r);
    barrier_fill(&b, img, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    b.subresourceRange.levelCount = PS2_CLOUD_LEVELS;
    barrier_flush(cmd, &b, 1);
}

/* When a mission begins, outside of any rendering and before anything is drawn.  At the very first, the pixel that is
   bound where there is no picture: all of it 0, which also says that no cloud hides anything (cloud_way.glsl). */
static void maps_upload(VkCommandBuffer cmd) {
    static int blank_there;
    if (!blank_there) {
        static const VkImageSubresourceRange all = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        static const VkClearColorValue nothing;
        barrier(cmd, blank_img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, 0, VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdClearColorImage(cmd, blank_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &nothing, 1, &all);
        barrier(cmd, blank_img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
        blank_there = 1;
    }
    if (map_there == 1) { places_upload(cmd, map_img, map_buf, map_ptr, map_kept); map_there = 2; }
    if (lit_there == 1) { places_upload(cmd, lit_img, lit_buf, lit_ptr, lit_kept); lit_there = 2; }
}

/* How far from the middle of its view a place in the picture may be, in the game's pixels, across and down. */
static void view_reach(double reach[2]) {
    reach[0] = view_split ? 0.5 * (view_to - view_from) : scene_cam.cx - 0.5;
    reach[1] = scene_cam.cy - 0.5;
}

/* Whether all of a ball around that place is in the picture. */
static int in_view(const float at[3], double around) {
    double reach[2];
    view_reach(reach);
    return at[2] > 1.0f && scene_cam.fx * (fabs(at[0]) + around) < reach[0] * at[2] && scene_cam.fy * (fabs(at[1]) + around) < reach[1] * at[2];
}

/* The nozzles of each type of aircraft.  They open with the afterburner, so close by they are measured again in every
   picture that has all of one.  loose: how exactly that is known, 0: not at all. */
static struct { float lip, radius, high, tip; double loose; } nozzle[256];

static void flame_nozzles(const ps2_flame_world *w, const double slack) {
    static u32 part[VK_MAX_DRAWS];
    static float corner[16384][3];
    u32 i, j, k, parts = 0;
    for (i = 0; i < rep_ndraws; i++) if (craft_solid(&rep_draws[i])) part[parts++] = i;
    for (j = 0; j < flames; j++) {
        ps2_flame *f = &flame[j];
        const u32 type = w->engine[flame_engine[j]].type & 255u;
        const double loose = slack * f->at[2];
        const float end[3] = { f->at[0] + f->lip * f->along[0], f->at[1] + f->lip * f->along[1], f->at[2] + f->lip * f->along[2] };
        if (f->strength <= 0.0f && f->glow <= 0.0f) continue;
        if ((nozzle[type].loose == 0.0 || nozzle[type].loose > 1.5 * loose || loose < 0.15) && in_view(f->at, 1.5 * f->radius) && in_view(end, 1.5 * f->radius)) {
            ps2_flame seen = *f;
            u32 n = 0;
            for (i = 0; i < parts; i++) {
                const vk_draw *d = &rep_draws[part[i]];
                const ps2_vk_vertex *v = &rep_verts[d->first];
                double far = 1.0 / nearness(v->z), x = (v->x - scene_cam.cx) / scene_cam.fx * far - f->at[0],
                       y = (v->y - scene_cam.cy) / scene_cam.fy * far - f->at[1], z = far - f->at[2];
                if (x * x + y * y + z * z > (16.0 + 3.0 * loose) * (16.0 + 3.0 * loose)) continue;
                for (k = 0; k < d->count && n < 16384u; k++, v++) {
                    far = 1.0 / nearness(v->z);
                    corner[n][0] = (float)((v->x - scene_cam.cx) / scene_cam.fx * far);
                    corner[n][1] = (float)((v->y - scene_cam.cy) / scene_cam.fy * far);
                    corner[n++][2] = (float)far;
                }
            }
            if (ps2_flame_flat(&seen, (const float (*)[3])corner, n) || (!(nozzle[type].high > 0.0f) && ps2_flame_nozzle(&seen, (const float (*)[3])corner, n, slack))) {
                nozzle[type].lip = seen.lip;
                nozzle[type].radius = seen.radius;
                nozzle[type].high = seen.high;
                nozzle[type].tip = seen.tip;
                nozzle[type].loose = loose;
                memcpy(f->side, seen.side, sizeof seen.side);
            }
        }
        if (nozzle[type].loose == 0.0) continue;
        f->lip = nozzle[type].lip;
        f->radius = nozzle[type].radius;
        f->high = nozzle[type].high;
        f->tip = nozzle[type].tip;
    }
}

/* A flat nozzle in one number for flame.frag: how far its wide side is turned from the direction that the shader begins with,
   its height and how much further back its middle reaches, both by its width.  0: it is round. */
static u32 flame_shape(const ps2_flame *f) {
    const float *a = f->along, *s = f->side;
    float u[3] = { 0 }, w[3], turned;
    if (!(f->high > 0.0f)) return 0u;
    if (fabsf(a[1]) < 0.8f) u[0] = -a[2], u[2] = a[0];      /* a x (0, 1, 0), else a x (1, 0, 0) */
    else u[1] = a[2], u[2] = -a[1];
    w[0] = a[1] * u[2] - a[2] * u[1];
    w[1] = a[2] * u[0] - a[0] * u[2];
    w[2] = a[0] * u[1] - a[1] * u[0];
    turned = atan2f(s[0] * w[0] + s[1] * w[1] + s[2] * w[2], s[0] * u[0] + s[1] * u[1] + s[2] * u[2]) / 3.14159265f;
    turned -= floorf(turned);                               /* half a turn is none */
    return ((u32)(turned * 4096.0f) & 4095u) << 20 | (u32)(fminf(f->high / f->radius, 1.0f) * 1023.0f + 0.5f) << 10
         | (u32)(fminf(0.5f * f->tip / f->radius, 1.0f) * 1023.0f + 0.5f);
}

/* The game puts all of the sprites behind the nozzle there at once: here they grow, and fade.  And as it does not show the aircraft in
   every view, it is remembered whether a sprite was there when one had to be. */
static struct { float strength[PS2_FLAME_MOST]; u8 shown[PS2_FLAME_MOST], known[PS2_FLAME_MOST]; int late; u64 field; } flame_last;
static void flame_grow(const ps2_flame *seen, const int *there) {
    const u64 now = ps2_kernel_vblank_count();
    const double dt = (double)(now - flame_last.field) / 59.94;
    u32 i;
    for (i = 0; i < flames; i++) {
        const u32 k = flame_engine[i];
        if (dt <= 0.5 && flame_last.known[k])
            flame[i].strength = (float)(flame_last.strength[k] + fmax(fmin(flame[i].strength - flame_last.strength[k], dt / 0.35), -dt / 0.30));
    }
    for (i = 0; i < PS2_FLAME_MOST; i++) {      /* those that this view does not show burn on */
        flame_last.known[i] = (u8)there[i];
        flame_last.strength[i] = there[i] ? seen[i].strength : 0.0f;
    }
    for (i = 0; i < flames; i++) flame_last.strength[flame_engine[i]] = flame[i].strength;
    flame_last.field = now;
}

/* The last of the effects behind it: none if it is farther away than all that come after the solid scene. */
static u32 flame_place(const ps2_flame *f) {
    u32 i, last = FLAME_ALONE;
    for (i = 0; i < rep_ndraws; i++) {
        if (light_kind(&rep_draws[i]) == LIGHT_SOLID) last = FLAME_ALONE;
        else if (effect_kind(&rep_draws[i]) != EFFECT_NONE && effect_far(&rep_draws[i]) > f->at[2] / 4.92) last = i;
    }
    return last;
}

/* The sprites of the engines in one reading of the game's memory, or none.  first: the one nearest to the nozzle, which is 0, or -1;
   after: the draw it is in; fr: nothing is left of them there.  Returns how many there are. */
static u32 flame_sprites(const ps2_flame_world *w, const ps2_flame *seen, const int *there, int *first, u32 *after, vk_frame *fr) {
    const double slack = 1.0 / (16.0 * scene_cam.fx);
    u32 i, k, j, all = 0;
    int n;
    for (i = 0; i < PS2_FLAME_MOST; i++) {
        first[i] = -1;
        after[i] = FLAME_ALONE;
    }
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        if (d->count < 12u || effect_kind(d) == EFFECT_NONE || d->count > rep_nverts - d->first) continue;
        for (k = 0; k + 12u <= d->count; k += 3u) {
            const ps2_vk_vertex *v = &rep_verts[d->first + k];
            const int disc = d->blend == 0x144u;
            float at[3];
            double far, near = 0.0;
            u32 to = 0;
            for (j = 3; j < 12u && v[j].x == v->x && v[j].y == v->y && v[j].z == v->z; j += 3u) ;
            if (j < 12u) continue;
            if (disc ? v->t < 128.0f : v->t >= 64.0f || v->s >= 32.0f) continue;
            far = 1.0 / nearness(v->z);
            at[0] = (float)((v->x - scene_cam.cx) / scene_cam.fx * far);
            at[1] = (float)((v->y - scene_cam.cy) / scene_cam.fy * far);
            at[2] = (float)far;
            for (j = 0, n = -1; j < PS2_FLAME_MOST; j++) {      /* from far away two engines are close together: the nearer one has it */
                const int which = there[j] ? ps2_flame_sprite(&w->engine[j], &seen[j], at, disc, slack) : -1;
                double off = 0.0;
                int a;
                if (which < 0) continue;
                for (a = 0; a < 3; a++) off += fabs(at[a] - seen[j].at[a] - which * w->engine[j].step * seen[j].along[a]);
                if (n < 0 || off < near) { n = which; near = off; to = j; }
            }
            if (n < 0) continue;
            all++;
            if (first[to] < 0 || n < first[to]) first[to] = n, after[to] = i;
            for (j = 1; fr && j < 12u; j++) ((ps2_vk_vertex *)fr->vptr)[d->first + k + j] = *v;
            k += 9u;
        }
    }
    return all;
}

/* How many of their sprites have to be in the picture. */
static u32 flame_due(const ps2_flame_world *w, const ps2_flame *seen, const int *there) {
    u32 i, k, due = 0;
    for (i = 0; i < PS2_FLAME_MOST; i++) for (k = 0; there[i] && k <= w->engine[i].puffs; k++) {
        const float to = k * w->engine[i].step, at[3] = { seen[i].at[0] + to * seen[i].along[0], seen[i].at[1] + to * seen[i].along[1], seen[i].at[2] + to * seen[i].along[2] };
        due += in_view(at, 4.0 * at[2] / scene_cam.fx);
    }
    return due;
}

/* No reading fits, as after a halt in which the game has moved on: then its own discs tell how far all engines have moved, and in
   a roll how far each of them. */
static void flame_moved(const ps2_flame_world *w, ps2_flame *seen, const int *there, u32 most) {
    const double slack = 1.0 / (16.0 * scene_cam.fx);
    float disc[12][3], best[3] = {0};
    ps2_flame moved[PS2_FLAME_MOST];
    int first[PS2_FLAME_MOST];
    u32 after[PS2_FLAME_MOST], i, j, k, m, discs = 0, found = 0;
    for (i = 0; i < rep_ndraws && discs < 12u; i++) {
        const vk_draw *d = &rep_draws[i];
        if (d->blend != 0x144u || d->count < 12u || effect_kind(d) == EFFECT_NONE || d->count > rep_nverts - d->first) continue;
        for (k = 0; k + 12u <= d->count && discs < 12u; k += 3u) {
            const ps2_vk_vertex *v = &rep_verts[d->first + k];
            const double far = 1.0 / nearness(v->z);
            const float at[3] = { (float)((v->x - scene_cam.cx) / scene_cam.fx * far), (float)((v->y - scene_cam.cy) / scene_cam.fy * far), (float)far };
            for (j = 3; j < 12u && v[j].x == v->x && v[j].y == v->y && v[j].z == v->z; j += 3u) ;
            if (j < 12u || v->t < 128.0f) continue;
            for (j = 0; j < PS2_FLAME_MOST; j++) if (there[j] && hypot(hypot(at[0] - seen[j].at[0], at[1] - seen[j].at[1]), at[2] - seen[j].at[2]) < 25.0 * 4.92) break;
            if (j < PS2_FLAME_MOST) memcpy(disc[discs++], at, sizeof at);
        }
    }
    for (m = 0; m < discs; m++) for (j = 0; j < PS2_FLAME_MOST; j++) if (there[j]) {
        const float to[3] = { disc[m][0] - seen[j].at[0], disc[m][1] - seen[j].at[1], disc[m][2] - seen[j].at[2] };
        memcpy(moved, seen, sizeof moved);
        for (i = 0; i < PS2_FLAME_MOST; i++) for (k = 0; k < 3; k++) moved[i].at[k] += to[k];
        i = flame_sprites(w, moved, there, first, after, NULL);
        if (i > most) { most = found = i; memcpy(best, to, sizeof best); }
    }
    for (i = 0; found && i < PS2_FLAME_MOST; i++) for (k = 0; k < 3; k++) seen[i].at[k] += best[k];
    flame_sprites(w, seen, there, first, after, NULL);
    for (j = 0; j < PS2_FLAME_MOST; j++) if (there[j] && first[j] < 0) {
        int alone[PS2_FLAME_MOST] = {0}, none[PS2_FLAME_MOST];
        const ps2_flame was = seen[j];
        alone[j] = 1;
        for (m = 0, most = 0; m < discs; m++) {
            for (i = 0; i < PS2_FLAME_MOST; i++) if (there[i] && first[i] >= 0 && ps2_flame_sprite(&w->engine[i], &seen[i], disc[m], 1, slack) == 0) break;
            if (i < PS2_FLAME_MOST) continue;           /* it is another engine's */
            moved[j] = was;
            memcpy(moved[j].at, disc[m], sizeof disc[m]);
            i = flame_sprites(w, moved, alone, none, after, NULL);
            if (i > most) { most = i; seen[j] = moved[j]; }
        }
    }
}

static void flame_prepare(vk_frame *fr) {
    const u32 now = game_wrong < 5u ? game_at : 0u;
    const double slack = 1.0 / (16.0 * scene_cam.fx);
    const ps2_flame_world *w;
    ps2_flame seen[PS2_FLAME_MOST];
    int there[PS2_FLAME_MOST], any = 0, first[PS2_FLAME_MOST];
    u32 after[PS2_FLAME_MOST], i, k, most = 0, begin = now, best;
    flames = 0;
    flame_alone = 0;
    if (!flame_pipe || !(effect_sun[3] > 0.0f) || scene_halves) return;
    /* The memory may have been read while the game was between its camera and its aircraft: then the engines are a step off.  The
       sprites tell which reading they belong to.  If none is in the picture, it is like the last time. */
    if (now < GAME_STATES && now + (u32)flame_last.late < GAME_STATES) begin += (u32)flame_last.late;
    for (k = 0, best = begin; k <= GAME_STATES; k++) {
        const u32 which = (begin + k) % (GAME_STATES + 1u);
        if (which == GAME_STATES && now != GAME_STATES) continue;       /* that one is of an earlier picture */
        w = &game[which].flames;
        for (i = 0, any = 0; i < PS2_FLAME_MOST; i++) any += there[i] = ps2_flame_seen(&w->engine[i], &scene_cam, &seen[i]);
        i = any ? flame_sprites(w, seen, there, first, after, NULL) : 0u;
        if (i > most) { most = i; best = which; }
    }
    if (most && now < GAME_STATES && best < GAME_STATES) flame_last.late = (int)best - (int)now;
    w = &game[best].flames;
    for (i = 0, any = 0; i < PS2_FLAME_MOST; i++) any += there[i] = ps2_flame_seen(&w->engine[i], &scene_cam, &seen[i]);
    if (!any) return;
    if (most < flame_due(w, seen, there)) flame_moved(w, seen, there, most);
    flame_sprites(w, seen, there, first, after, fr);
    for (i = 0; i < PS2_FLAME_MOST; i++) {
        if (!there[i]) continue;
        if (first[i] >= 0) flame_last.shown[i] = 1;
        else for (k = 0; k <= w->engine[i].puffs && flame_last.shown[i]; k++) {
            const float to = k * w->engine[i].step, at[3] = { seen[i].at[0] + to * seen[i].along[0], seen[i].at[1] + to * seen[i].along[1], seen[i].at[2] + to * seen[i].along[2] };
            if (in_view(at, 2.0 * at[2] / scene_cam.fx)) flame_last.shown[i] = 0;
        }
        if (!flame_last.shown[i]) continue;
        flame[flames] = seen[i];
        flame_engine[flames] = i;
        flame_after[flames] = first[i] >= 0 ? after[i] : flame_place(&seen[i]);
        if (ps2_wreck_near(&scene_cam, seen[i].at, 1.0)) flame[flames].strength = flame[flames].glow = 0.0f;
        flames++;
    }
    flame_grow(seen, there);
    flame_nozzles(w, slack);
    for (i = 0; i < flames; i++) flame_alone |= flame_after[i] == FLAME_ALONE;
    stat_flames += flames;
}

/* The picture the clouds are drawn into: one, two or four pixels for each of the
   game's, whatever the internal resolution. */
static int cloud_images(void) {
    u32 fine = ps2_cfg.scene_clouds >= 3 ? 4u : (u32)ps2_cfg.scene_clouds, w, h;
    if (fine > rt_scale) fine = rt_scale;
    w = rt_w * fine;
    h = rt_h * fine;
    if ((!noise_img && noise_make() != 0) || !map_there || (!map_set && !(map_set = alloc_set_s(map_view, sampler_mip)))) return -1;
    if (cloud_img && cloud_w == w && cloud_h == h) return 0;
    if (cloud_img) {
        vkDeviceWaitIdle(dev);
        vkDestroyImageView(dev, cloud_view, NULL);
        vkDestroyImage(dev, cloud_img, NULL);
        vkFreeMemory(dev, cloud_mem, NULL);
        cloud_img = VK_NULL_HANDLE;
    }
    if (make_image(w, h, VK_FORMAT_R16G16B16A16_SFLOAT,
                   VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                   VK_IMAGE_ASPECT_COLOR_BIT, &cloud_img, &cloud_mem, &cloud_view) != 0) return -1;
    cloud_w = w;
    cloud_h = h;
    if (cloud_img_set) rebind_set_s(cloud_img_set, cloud_view, light_sampler);
    else cloud_img_set = alloc_set_s(cloud_view, light_sampler);
    return cloud_img_set ? 0 : -1;
}

/* Contact shadows on all that is solid, before anything is drawn over it.  Leaves no target selected. */
static void contact_scene(VkCommandBuffer cmd, vk_target *t, vk_target *zt, u32 used_w, u32 used_h, u32 from_x,
                          VkDescriptorSet block) {
    VkRenderingAttachmentInfo col;
    VkRenderingInfo ri;
    VkViewport vp;
    VkRect2D sc;
    VkDescriptorSet sets[3];
    light_push lp;
    if (!contact_pipe) return;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    scene_depth_readable(cmd, zt);
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT, t->layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    t->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    light_part(used_w, used_h, from_x, used_w, &vp, &sc, &lp);
    memset(&col, 0, sizeof col);
    col.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    col.imageView = t->cview;
    col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    col.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    col.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof ri);
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = rt_w * rt_scale;
    ri.renderArea.extent.height = rt_h * rt_scale;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &col;
    sets[0] = sets[1] = zt->dset;
    sets[2] = block;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, contact_pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 0, 3, sets, 0, NULL);
    vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof lp, &lp);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRendering(cmd);
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    t->snap_valid = 0;
    t->sdx0 = t->sdy0 = 0;
    t->sdx1 = (s32)rt_w;
    t->sdy1 = (s32)rt_h;
    scene_shaded = 1;
}

/* The sky of this scene without the meteors that the game draws into it: a copy from before the first.  Leaves no target selected. */
static VkImage sky_img;
static VkDeviceMemory sky_mem;
static VkImageView sky_view;
static VkDescriptorSet sky_set;
static u32 sky_w, sky_h;
static int sky_keep(VkCommandBuffer cmd, vk_target *t) {
    u32 w = rt_w * rt_scale, h = rt_h * rt_scale;
    VkImageCopy all;
    if (!sky_img || sky_w != w || sky_h != h) {
        if (sky_img) {
            vkDeviceWaitIdle(dev);
            vkDestroyImageView(dev, sky_view, NULL);
            vkDestroyImage(dev, sky_img, NULL);
            vkFreeMemory(dev, sky_mem, NULL);
            sky_img = VK_NULL_HANDLE;
        }
        if (make_image(w, h, VK_FORMAT_R8G8B8A8_UNORM,
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &sky_img, &sky_mem, &sky_view) != 0) return -1;
        sky_w = w;
        sky_h = h;
        if (sky_set) rebind_rt_set(sky_set, sky_view);
        else sky_set = alloc_rt_set(sky_view);
    }
    if (!sky_set) return -1;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT, t->layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier(cmd, sky_img, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&all, 0, sizeof all);
    all.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    all.srcSubresource.layerCount = 1;
    all.dstSubresource = all.srcSubresource;
    all.extent.width = w;
    all.extent.height = h;
    all.extent.depth = 1;
    vkCmdCopyImage(cmd, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   sky_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &all);
    barrier(cmd, sky_img, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    t->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    return 0;
}

/* Later the game draws its highest clouds and the sun, all of it exactly as far away as the sky. */
static int sky_part(const vk_draw *d) {
    u32 k;
    if (d->tex_self || !d->count || d->first > rep_nverts || d->count > rep_nverts - d->first
        || nearness(rep_verts[d->first].z) >= sky_near) return 0;
    for (k = 1; k < d->count; k++)
        if (rep_verts[d->first + k].z != rep_verts[d->first].z) return 0;
    return 1;
}

/* The draw that was just made, once more: in the sky without meteors.  All that it needs is still bound. */
static void sky_too(VkCommandBuffer cmd, const vk_draw *d, vk_target *t, vk_target *zt) {
    VkImageMemoryBarrier2 b[3];
    vk_target sky = *t;
    int k;
    sky.cview = sky_view;
    barrier_fill(&b[0], sky_img, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    b[1] = b[0];
    b[1].image = t->color;
    barrier_fill(&b[2], zt->depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                 VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT,
                 VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    for (k = 0; k < 2; k++) {
        vkCmdEndRendering(cmd);
        barrier_flush(cmd, b, 3);
        begin_rendering(cmd, k ? t : &sky, zt, 0, 0);
        if (!k) vkCmdDraw(cmd, d->count, 1, d->first, 0);
    }
}

/* t: the scene; zt: its depth; used_w, used_h: how much of it, in game pixels; meteors: there are some in the sky,
   and sky_img has it without them.  Leaves no target selected. */
static int cloud_scene(VkCommandBuffer cmd, vk_target *t, vk_target *zt, u32 used_w, u32 used_h, int meteors,
                       VkDescriptorSet block) {
    VkImageMemoryBarrier2 b[2];
    VkDescriptorSet sets[3];
    if (cloud_images() != 0) {
        ps2_log("vk: clouds with volume are not available");
        cloud_ok = 0;
        return -1;
    }
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    noise_upload(cmd);
    cloud_cover = cloud_img_set;
    sets[0] = map_set;
    sets[1] = t->set;
    sets[2] = meteors ? sky_set : t->set;
    if (meteors)
        barrier(cmd, sky_img, VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 3, 3, sets, 0, NULL);
    scene_depth_readable(cmd, zt);
    barrier_fill(&b[0], cloud_img, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    barrier_fill(&b[1], t->color, VK_IMAGE_ASPECT_COLOR_BIT,
                 t->layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    barrier_flush(cmd, b, 2);
    fill_picture(cmd, cloud_view, cloud_w, cloud_h, used_w * (cloud_w / rt_w), used_h * (cloud_h / rt_h),
                 cloud_pipe, zt->dset, noise_set, block, 0, meteors);
    barrier_fill(&b[0], cloud_img, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    barrier_fill(&b[1], t->color, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                 VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                 VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    barrier_flush(cmd, b, 2);
    t->layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    fill_picture(cmd, t->cview, rt_w * rt_scale, rt_h * rt_scale, used_w * rt_scale, used_h * rt_scale,
                 cloud_mix_pipe, cloud_img_set, zt->dset, block, 1, 0.0);
    barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    t->snap_valid = 0;
    t->sdx0 = t->sdy0 = 0;
    t->sdx1 = (s32)rt_w;
    t->sdy1 = (s32)rt_h;
    return 0;
}

/* How far one sees into the clouds of this scene, for all that is drawn after them (cloud_way.frag).  Leaves no target selected. */
static VkImage way_img;
static VkDeviceMemory way_mem;
static VkImageView way_view;
static VkDescriptorSet way_set;
static u32 way_w, way_h;
static int way_there;                   /* for this scene */
static int way_scene(VkCommandBuffer cmd, const vk_frame *fr, u32 used_w, u32 used_h) {
    if (way_there) return 0;
    if (!way_img || way_w != rt_w || way_h != rt_h) {
        if (way_img) {
            vkDeviceWaitIdle(dev);
            vkDestroyImageView(dev, way_view, NULL);
            vkDestroyImage(dev, way_img, NULL);
            vkFreeMemory(dev, way_mem, NULL);
            way_img = VK_NULL_HANDLE;
        }
        if (make_image(rt_w, rt_h, VK_FORMAT_R32G32B32A32_SFLOAT,
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &way_img, &way_mem, &way_view) != 0) return -1;
        way_w = rt_w;
        way_h = rt_h;
        if (way_set) rebind_set_s(way_set, way_view, sampler_point);
        else way_set = alloc_set_s(way_view, sampler_point);
    }
    if (!way_set) return -1;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    barrier(cmd, way_img, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    if (map_there == 2 && map_set) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 3, 1, &map_set, 0, NULL);
    /* one more to the right and below, as neighbours are mixed; empty where no cloud can be in front of anything */
    fill_picture(cmd, way_view, way_w, way_h, used_w + 1u, used_h + 1u, cloud_cover && cloud_far > cloud_near ? cloud_way_pipe : VK_NULL_HANDLE,
                 noise_set, noise_set, fr->cloud_set, 0, cloud_far);
    barrier(cmd, way_img, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    way_there = 1;
    return 0;
}

/* Copies the scene's depth for the effects, and has the way into the clouds ready.  Leaves no target selected. */
static VkImage zscene_img;
static VkDeviceMemory zscene_mem;
static VkImageView zscene_view;
static VkDescriptorSet zscene_set;
static u32 zscene_w, zscene_h;
static int depth_keep(VkCommandBuffer cmd, const vk_frame *fr, vk_target *zt, u32 used_w, u32 used_h) {
    u32 w = rt_w * rt_scale, h = rt_h * rt_scale;
    if (!zscene_img || zscene_w != w || zscene_h != h) {
        if (zscene_img) {
            vkDeviceWaitIdle(dev);
            vkDestroyImageView(dev, zscene_view, NULL);
            vkDestroyImage(dev, zscene_img, NULL);
            vkFreeMemory(dev, zscene_mem, NULL);
            zscene_img = VK_NULL_HANDLE;
        }
        if (make_image(w, h, VK_FORMAT_R32_SFLOAT,
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_COLOR_BIT, &zscene_img, &zscene_mem, &zscene_view) != 0) {
            effects_ok = 0;
            return -1;
        }
        zscene_w = w;
        zscene_h = h;
        if (zscene_set) rebind_set_s(zscene_set, zscene_view, sampler_point);
        else zscene_set = alloc_set_s(zscene_view, sampler_point);
    }
    if (!zscene_set) return -1;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    scene_depth_readable(cmd, zt);
    barrier(cmd, zscene_img, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    fill_picture(cmd, zscene_view, w, h, used_w * rt_scale, used_h * rt_scale, zscene_pipe,
                 zt->dset, zt->dset, fr->sea_set, 0, 0.0);
    barrier(cmd, zscene_img, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    return 0;
}

static int effects_scene(VkCommandBuffer cmd, const vk_frame *fr, vk_target *zt, u32 used_w, u32 used_h) {
    return way_scene(cmd, fr, used_w, used_h) == 0 ? depth_keep(cmd, fr, zt, used_w, used_h) : -1;
}

/* ---- trees above the ground (trees.vert, trees.frag) ----
   ground.glsl draws its trees on the ground itself: they end at the top of a hill, and what stands on the ground is drawn over
   them.  So when all that is solid is there, each triangle of the ground gets walls and a roof as high as the highest trees, for these
   two cases.  Where the ground is seen it has its trees, and nothing is done. */
#define TREES_HIGH 11.0         /* metres; tallest and LAST in ground.glsl */
#define TREES_LAST 3.2
#define TREES_OWN 1500.0        /* the first pass has them that far where one looks along the ground, FLAT_TO in ground.glsl */
typedef struct { float inv_size[2], tex_size[2], img_size[2], scale, high, lens[4], rise[4], depth[2], last; u32 things; float seen[4], within[4]; } trees_push;
_Static_assert(sizeof(trees_push) <= PUSH_MOST && sizeof(gs_push) <= PUSH_MOST, "the layout has room for it");
static struct { u32 first, count, things; VkDescriptorSet set, grown; float tex_size[2], img_size[2], within[4], high; } tree_tile[1024];
static u32 tree_tiles;
#define TAKEN_SIDE 256          /* squares where none grow, and how many metres each is wide (taken_prepare) */
#define TAKEN_WIDE 8.0
static int taken_some[2];       /* there is one in each view */
static float trees_lens[4], trees_rise[4], trees_depth[2], trees_seen[4];      /* this view's */
static int trees_here;          /* its ground has some green */
static int houses_here[2];      /* in each view: houses stand on some tile around the camera, */
#define HOUSES_TO 2.2           /* metres that a pixel covers where the last ones are, and the last that stand by themselves: as in in_town in ground.glsl */
#define FARMS_TO 1.1
static float built_here[PS2_LAND_BUILT * PS2_LAND_BUILT];       /* which those are, in this view */
#define TREES_LOW 0.6           /* in parts of TREES_HIGH: among houses, as in gardens in ground.glsl */

static int corner_at(const ps2_vk_vertex *v, double at[3]);

/* Up to how many metres ahead those of a tile are seen, with this lens and as many pixels.  built: what ps2_land_built says of it. */
static double houses_end(float built) {
    const double around = 0.7072 * WOODS_TILES * 2048.0 / 4.92;         /* the farthest corner of the tiles that are known */
    return fmin((built < 0.0f ? FARMS_TO : HOUSES_TO) * scene_cam.fx * (double)rt_scale, around);
}
/* What ps2_land_built says of the tile that the game draws some of its ground of.  A draw has no more than one. */
static float built_under(const vk_draw *d) {
    double at[3], sum[2] = { 0.0, 0.0 };
    u32 i, n = 0;
    s32 x, z;
    if (!houses_here[scene_view]) return 0.0f;
    for (i = 0; i < d->count; i++) if (corner_at(&rep_verts[d->first + i], at)) {
        sum[0] += at[0];
        sum[1] += at[1];
        n++;
    }
    if (!n) return 0.0f;
    x = (s32)floor(sum[0] / n * 4.92 / 2048.0);
    z = (s32)floor(sum[1] / n * 4.92 / 2048.0);
    return built_here[(u32)z % PS2_LAND_BUILT * PS2_LAND_BUILT + (u32)x % PS2_LAND_BUILT];
}

/* The part of its picture that a tile has: the first dot and the last across, and down.  A picture has 8 x 8 tiles.  Most say themselves which is theirs;
   those the game has cut at the edge of the view do not. */
static void tile_part(const vk_draw *d, u32 part[4]) {
    float most[2] = { -1e9f, -1e9f }, least[2] = { 1e9f, 1e9f };
    u32 i, k;
    for (i = 0; i < d->count; i++) {
        const ps2_vk_vertex *v = &rep_verts[d->first + i];
        const float at[2] = { v->s / v->q * d->tex_w, v->t / v->q * d->tex_h };
        if (!(v->q > 0.0f)) continue;
        for (k = 0; k < 2u; k++) {
            least[k] = fminf(least[k], at[k]);
            most[k] = fmaxf(most[k], at[k]);
        }
    }
    for (k = 0; k < 2u; k++) {
        const float all = k ? d->tex_h : d->tex_w, wide = all / 8.0f;
        const float a = fmaxf(floorf((least[k] + 0.5f) / wide), 0.0f) * wide, b = fminf(ceilf((most[k] - 0.5f) / wide), 8.0f) * wide - 1.0f;
        part[2u * k] = a < all ? (u32)a : 0u;
        part[2u * k + 1u] = b > a ? (u32)b : (u32)(a + wide - 1.0f);
    }
}

/* Draws it: what grows on the picture that is in `set`.  dots: as many as its tiles have, and the whole of it; finer: as in grow.frag, 0: whether any; d: some of the ground. */
/* only: which squares of PS2_LAND_DOTS, a bit for each, a row of them in each number; what is there in the others stays.  NULL: all of it. */
static void grow_into(VkCommandBuffer cmd, const vk_frame *fr, const vk_draw *d, VkImage img, VkImageView view, u32 w, u32 h, VkDescriptorSet set, VkDescriptorSet photo, const float dots[4], float finer,
                      const u32 *only) {
    const ps2_vk_vertex *v = &rep_verts[d->first];
    const float light = fmaxf(0.2126f * v->r + 0.7152f * v->g + 0.0722f * v->b, 1.0f);
    const float push[12] = { dots[0], dots[1], dots[2], dots[3], finer, (float)(d->frag_flags >> 17 & 1u), 0.0f, 0.0f, v->r / light, v->g / light, v->b / light, v->a / 128.0f };
    const VkDescriptorSet sets[3] = { set, photo, fr->sea_set };
    VkRenderingAttachmentInfo col;
    VkRenderingInfo ri;
    VkViewport vp;
    u32 a, b, n;
    barrier(cmd, img, VK_IMAGE_ASPECT_COLOR_BIT, only ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | (only ? VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT : 0u));
    memset(&col, 0, sizeof col);
    col.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    col.imageView = view;
    col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    col.loadOp = only ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    col.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof ri);
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = w;
    ri.renderArea.extent.height = h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &col;
    memset(&vp, 0, sizeof vp);
    vp.width = (float)w;
    vp.height = (float)h;
    vp.maxDepth = 1.0f;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, grow_pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 0, 3, sets, 0, NULL);
    vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
    if (!only) vkCmdDraw(cmd, 3, 1, 0, 0);
    else for (b = 0; b < h / PS2_LAND_DOTS; b++) for (a = 0; a < w / PS2_LAND_DOTS; a += n + 1u) {
        VkRect2D part;
        for (n = 0; a + n < w / PS2_LAND_DOTS && (only[b] >> (a + n) & 1u); n++) {}        /* so many side by side */
        if (!n) continue;
        part.offset.x = (s32)(a * PS2_LAND_DOTS);
        part.offset.y = (s32)(b * PS2_LAND_DOTS);
        part.extent.width = n * PS2_LAND_DOTS;
        part.extent.height = PS2_LAND_DOTS;
        vkCmdSetScissor(cmd, 0, 1, &part);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    vkCmdEndRendering(cmd);
    barrier(cmd, img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
}

/* Whether a tree stands somewhere takes five places of the game's picture of the ground, and each pixel asks for some ten trees.  So every
   picture gets a second one with the answers (grow.frag), made once.  They belong to a map (green_begin).  A picture from a texture pack is
   finer, and mostly of one tile alone: the answers are for the game's dots, as many as it stands for. */
static void grown_make(VkCommandBuffer cmd, const vk_frame *fr, const vk_draw *d) {
    vk_texture *t = &textures[d->tex];
    const u32 finer = t->hd_scale ? t->hd_scale : 1u;
    const u32 w = t->hd_scale ? t->w / finer : d->tex_w > 1.0f ? (u32)d->tex_w : 1u, h = t->hd_scale ? t->h / finer : d->tex_h > 1.0f ? (u32)d->tex_h : 1u;
    const u64 of = 1u | (u64)green_steps << 1 | (u64)(d->frag_flags >> 17 & 1u) << 5 | (u64)(u32)t->uploaded_gen << 8;
    const float dots[4] = { fminf(d->tex_w / 8.0f, (float)w), fminf(d->tex_h / 8.0f, (float)h), (float)(t->w / finer), (float)(t->h / finer) };
    if (!grow_pipe || !t->set || t->grown_of == of) return;
    if (t->grown && (t->grown_w != w || t->grown_h != h)) {        /* another picture has come into its place */
        vkDeviceWaitIdle(dev);
        grown_free(t);
    }
    if (!t->grown) {
        if (make_image(w, h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                       &t->grown, &t->grown_mem, &t->grown_view) != 0) {
            t->grown = VK_NULL_HANDLE;
            return;
        }
        t->grown_w = w;
        t->grown_h = h;
        if (t->grown_set) rebind_set_s(t->grown_set, t->grown_view, sampler_point);
        else t->grown_set = alloc_set_s(t->grown_view, sampler_point);
    }
    grow_into(cmd, fr, d, t->grown, t->grown_view, w, h, t->set, t->set, dots, (float)finer, NULL);
    t->grown_of = of;
}

/* The game draws a tile, where there may be trees no farther away than this. */
static void tree_tile_add(const vk_draw *d, double far) {
    const vk_texture *t = &textures[d->tex];
    double most = 0.0;
    u32 k, part[4] = { d->minu, d->maxu, d->minv, d->maxv };
    if (!trees_pipe || !trees_here || !t->grown_of || !t->set || tree_tiles >= sizeof tree_tile / sizeof tree_tile[0]) return;
    for (k = 0; k < d->count; k++) if (rep_verts[d->first + k].q > 0.0f) most = fmax(most, nearness(rep_verts[d->first + k].z));
    if (most * 4.92 * far <= 1.0) return;
    if (d->wrap != 10u) tile_part(d, part);
    trees_seen[0] = (float)d->scissor[0];
    trees_seen[1] = (float)d->scissor[2];
    trees_seen[2] = (float)(d->scissor[1] + 1);
    trees_seen[3] = (float)(d->scissor[3] + 1);
    tree_tile[tree_tiles].first = d->first;
    tree_tile[tree_tiles].count = d->count;
    tree_tile[tree_tiles].things = taken_some[scene_view] && most > 1.0 / (4.92 * TAKEN_WIDE * TAKEN_SIDE);
    tree_tile[tree_tiles].set = t->set;
    tree_tile[tree_tiles].grown = t->grown_set;
    tree_tile[tree_tiles].high = (float)(built_under(d) >= 1.0f + PS2_LAND_HOUSES ? TREES_LOW * TREES_HIGH : TREES_HIGH);
    for (k = 0; k < 4u; k++) tree_tile[tree_tiles].within[k] = (float)part[(k & 1u) << 1 | k >> 1];
    tree_tile[tree_tiles].tex_size[0] = d->tex_w;
    tree_tile[tree_tiles].tex_size[1] = d->tex_h;
    tree_tile[tree_tiles].img_size[0] = (float)t->w;
    tree_tile[tree_tiles++].img_size[1] = (float)t->h;
}

/* The triangles of them, the nearest first: most trees are behind others, and the card leaves those out. */
typedef struct { float near_by; u32 tile, at; } tree_part;
static tree_part tree_parts[8192];
static int tree_nearer(const void *a, const void *b) {
    const tree_part *x = a, *y = b;
    if (x->near_by != y->near_by) return x->near_by > y->near_by ? -1 : 1;
    return x->tile != y->tile ? (x->tile < y->tile ? -1 : 1) : (x->at > y->at) - (x->at < y->at);
}
static u32 tree_order(u32 tiles) {
    u32 i, k, n = 0;
    for (i = 0; i < tiles; i++)
        for (k = 0; k < tree_tile[i].count / 3u && n < sizeof tree_parts / sizeof tree_parts[0]; k++) {
            const ps2_vk_vertex *v = &rep_verts[tree_tile[i].first + 3u * k];
            tree_parts[n].near_by = fmaxf(v[0].z, fmaxf(v[1].z, v[2].z));
            tree_parts[n].tile = i;
            tree_parts[n++].at = k;
        }
    qsort(tree_parts, n, sizeof tree_parts[0], tree_nearer);
    return n;
}

/* All of them.  first: before the ground is drawn, those close by, so that no time is lost with the ground behind them; else when all that is solid
   is there, the rest.  Returns 0 if there was nothing to do. */
static int tree_tops(VkCommandBuffer cmd, vk_frame *fr, vk_target *t, vk_target *zt, u32 used_w, u32 used_h, int first) {
    const u32 n = tree_order(tree_tiles);
    trees_push pc;
    VkDescriptorSet sets[3];
    VkViewport vp;
    VkRect2D sc;
    u32 i, k, was = ~0u;
    tree_tiles = 0;
    if (!n || (!first && depth_keep(cmd, fr, zt, used_w, used_h) != 0)) return 0;
    select_target(cmd, t, zt);
    memset(&vp, 0, sizeof vp);
    vp.width = (float)(rt_w * rt_scale);
    vp.height = (float)(rt_h * rt_scale);
    vp.maxDepth = 1.0f;
    memset(&sc, 0, sizeof sc);
    sc.extent.width = (used_w < rt_w ? used_w : rt_w) * rt_scale;
    sc.extent.height = (used_h < rt_h ? used_h : rt_h) * rt_scale;
    view_part(&sc, sc.extent.width, 0);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, trees_pipe);
    memset(&pc, 0, sizeof pc);
    pc.inv_size[0] = 2.0f / (float)rt_w;
    pc.inv_size[1] = 2.0f / (float)rt_h;
    pc.scale = (float)rt_scale;
    pc.last = (float)TREES_LAST;
    memcpy(pc.lens, trees_lens, sizeof pc.lens);
    memcpy(pc.rise, trees_rise, sizeof pc.rise);
    memcpy(pc.depth, trees_depth, sizeof pc.depth);
    memcpy(pc.seen, trees_seen, sizeof pc.seen);
    sets[1] = first ? blank_set : zscene_set;
    sets[2] = fr->sea_set;
    for (k = 0; k < n; k++) {
        const u32 part = tree_parts[k].at;
        u32 many = 1u;
        i = tree_parts[k].tile;
        if (i != was) {
            const VkDeviceSize from = (VkDeviceSize)tree_tile[i].first * sizeof(ps2_vk_vertex);
            memcpy(pc.tex_size, tree_tile[i].tex_size, sizeof pc.tex_size);
            memcpy(pc.img_size, tree_tile[i].img_size, sizeof pc.img_size);
            memcpy(pc.within, tree_tile[i].within, sizeof pc.within);
            pc.things = first ? 2u : tree_tile[i].things;
            pc.high = tree_tile[i].high;
            sets[0] = tree_tile[i].set;
            vkCmdBindVertexBuffers(cmd, 0, 1, &fr->vbuf, &from);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 0, k ? 1u : 3u, sets, 0, NULL);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 5, 1, &tree_tile[i].grown, 0, NULL);
            vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
            was = i;
        }
        for (; k + 1u < n && tree_parts[k + 1u].tile == i && tree_parts[k + 1u].at == part + many; k++) many++;
        vkCmdDraw(cmd, pc.things ? 21u : 18u, many, 0, part);
    }
    t->snap_valid = 0;
    return 1;
}

/* The first tile of a scene, d, comes: the trees close by of all of them. */
static int trees_first(VkCommandBuffer cmd, vk_frame *fr, u32 i, vk_target *t, vk_target *zt) {
    const vk_draw *d = &rep_draws[i];
    tree_tiles = 0;
    for (; i < rep_ndraws; i++) {
        const vk_draw *o = &rep_draws[i];
        if (o->rt == d->rt && !memcmp(o->scissor, d->scissor, sizeof d->scissor) && o->tex < ntextures && (o->frag_flags >> 16 & 1u) && sea_ground(o)) tree_tile_add(o, TREES_OWN);
    }
    return tree_tops(cmd, fr, t, zt, d->fb_w, (u32)(d->scissor[3] + 1), 1);
}

/* Those of one draw.  Returns 0 if there are none. */
static int flame_draw(VkCommandBuffer cmd, u32 draw, VkDescriptorSet sea_set) {
    struct { float at[4], along[4], box[4], lens[4], burn[3]; u32 shape; float target[4]; } pc;
    double time = fmod((double)ps2_kernel_vblank_count() / 59.94, 600.0);
    u32 i, k, n = 0;
    for (i = 0; i < flames; i++) {
        ps2_flame f = flame[i];
        double thin;
        if (flame_after[i] != draw || (f.strength <= 0.0f && f.glow <= 0.0f)) continue;
        /* from afar it stays a pixel wide, but gets fainter */
        thin = fmin(f.radius * scene_cam.fx * rt_scale / fmax(f.at[2], 1.0), 1.0);
        pc.shape = flame_shape(&f);
        f.radius /= (float)fmax(thin, 1e-3);
        if (!ps2_flame_box(&f, scene_cam.fx, scene_cam.fy, scene_cam.cx, scene_cam.cy, (float)rt_w, (float)rt_h, pc.box)) continue;
        for (k = 0; k < 3u; k++) {
            pc.at[k] = f.at[k];
            pc.along[k] = f.along[k];
        }
        pc.at[3] = f.radius;
        pc.along[3] = f.lip;
        pc.lens[0] = (float)(1.0 / scene_cam.fx);
        pc.lens[1] = (float)(1.0 / scene_cam.fy);
        pc.lens[2] = (float)scene_cam.cx;
        pc.lens[3] = (float)scene_cam.cy;
        pc.burn[0] = f.strength;
        pc.burn[1] = f.glow + 2.0f * (float)flame_engine[i];
        pc.burn[2] = (float)time;
        pc.target[0] = 2.0f / (float)rt_w;
        pc.target[1] = 2.0f / (float)rt_h;
        pc.target[2] = (float)rt_scale;
        pc.target[3] = (float)(thin * thin);
        if (!n++) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, flame_pipe);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 0, 1, &zscene_set, 0, NULL);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 2, 1, &sea_set, 0, NULL);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 3, 1, way_set ? &way_set : &blank_set, 0, NULL);
        }
        vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }
    return n != 0;
}

/* ---- the land beyond the game's ground (ps2_land.c, land.vert, land.frag) ----
   The game's ground ends 12 km ahead.  From a little before that on, the same map is drawn
   here as far as it goes, and the game's tiles, with all that stands on them, thin out over it. */
#define LAND_LEVELS 5u                  /* its pictures have 16 texels on a side, 8, 4, 2 and 1 */
#define LAND_TILES (PS2_LAND_BLOCKS * PS2_LAND_BLOCK * PS2_LAND_BLOCK)
static ps2_land land;                   /* the map as it was last read */
static u64 land_sign, land_next;        /* what it was read from, and what is in the game's memory now */
static int land_known, land_new;        /* it can be drawn; its pictures are not on the GPU yet */
static int land_on;                     /* it is part of this picture */
static ps2_cloud_camera land_cam;       /* the camera of this picture */
static VkImage land_img;
static VkDeviceMemory land_mem, land_bmem;
static VkImageView land_view;
static VkDescriptorSet land_set;
static VkBuffer land_buf;               /* the tiles, then the pictures: all of one size after the other */
static void *land_ptr;
static u64 stat_land;

static u32 land_level_at(u32 level) {   /* where in the buffer the pictures of this size begin */
    u32 at = LAND_TILES * (u32)sizeof(ps2_land_tile), side = PS2_LAND_TEXELS;
    for (; level--; side /= 2u) at += 4u * side * side * PS2_LAND_LAYERS;
    return at;
}

/* Reads the map if the game has a new one in its memory. */
static void land_follow(void) {
    static u8 half[2][PS2_LAND_LAYERS * PS2_LAND_TEXELS * PS2_LAND_TEXELS];     /* a quarter of the texels, 4 bytes each */
    const u8 *from;
    u64 sign = land_ok && ps2_ram ? ps2_land_sign(ps2_ram) : 0;
    u32 i;
    if (sign != land_next) {
        land_next = sign;
        if (land_known) return;         /* the old one, until it is certain */
    }
    if (!sign || sign == land_sign) return;
    land_sign = sign;
    land_known = 0;
    if (!ps2_land_read(ps2_ram, &land)) { ps2_log("land: the map cannot be read"); return; }
    if (land_buf) vkDeviceWaitIdle(dev);
    else if (max_layers < PS2_LAND_LAYERS
             || make_buffer(land_level_at(LAND_LEVELS), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                            &land_buf, &land_bmem, &land_ptr) != 0
             || make_image_layers(PS2_LAND_TEXELS, PS2_LAND_TEXELS, LAND_LEVELS, PS2_LAND_LAYERS, VK_FORMAT_R8G8B8A8_UNORM,
                                  VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                  VK_IMAGE_ASPECT_COLOR_BIT, &land_img, &land_mem, &land_view) != 0
             || !(land_set = alloc_set_s(land_view, land_sampler))) {
        ps2_log("vk: the land beyond the game's ground is not available");
        land_ok = 0;
        return;
    }
    memcpy(land_ptr, land.tile, land.tiles * sizeof *land.tile);
    /* each size is made in ordinary memory: what the GPU reads from is a hundred times slower to read back */
    from = land.texels;
    for (i = 0; i < LAND_LEVELS; i++) {
        const u32 side = PS2_LAND_TEXELS >> i;
        memcpy((u8 *)land_ptr + land_level_at(i), from, 4u * side * side * land.layers);
        if (i + 1u == LAND_LEVELS) break;
        ps2_land_halve(from, side, land.layers, half[i & 1u]);
        from = half[i & 1u];
    }
    land_known = land_new = 1;
    ps2_log("land: %u tiles, %u pictures; the game's ground ends at %.0f", land.tiles, land.layers, ps2_land_far(ps2_ram));
}

static void land_upload(VkCommandBuffer cmd) {
    VkImageMemoryBarrier2 b;
    VkBufferImageCopy r[LAND_LEVELS];
    u32 i;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    barrier_fill(&b, land_img, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                 VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    b.subresourceRange.levelCount = LAND_LEVELS;
    b.subresourceRange.layerCount = PS2_LAND_LAYERS;
    barrier_flush(cmd, &b, 1);
    memset(r, 0, sizeof r);
    for (i = 0; i < LAND_LEVELS; i++) {
        r[i].bufferOffset = land_level_at(i);
        r[i].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r[i].imageSubresource.mipLevel = i;
        r[i].imageSubresource.layerCount = land.layers;
        r[i].imageExtent.width = r[i].imageExtent.height = PS2_LAND_TEXELS >> i;
        r[i].imageExtent.depth = 1;
    }
    if (land.layers) vkCmdCopyBufferToImage(cmd, land_buf, land_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, LAND_LEVELS, r);
    barrier_fill(&b, land_img, VK_IMAGE_ASPECT_COLOR_BIT,
                 VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                 VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                 VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    b.subresourceRange.levelCount = LAND_LEVELS;
    b.subresourceRange.layerCount = PS2_LAND_LAYERS;
    barrier_flush(cmd, &b, 1);
    land_new = 0;
}

static double land_from(void) { return 0.85 * land_far; }       /* the game's tiles thin out from here, */
static double land_to(void) { return fmin(0.95 * land_far, 0.98 / sky_near); }      /* and are gone here */

/* The corners of the ground, and of the shadows on it, where they are and not where the game rounds them to. */
static u64 stat_settled, stat_loose;
static void ground_settle(vk_frame *fr) {
    u32 i, k;
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        ps2_vk_vertex *v = (ps2_vk_vertex *)fr->vptr + d->first;
        if (d->first > rep_nverts || d->count > rep_nverts - d->first || !(sea_ground(d) || sea_shadow(d))) continue;
        for (k = 0; k < d->count; k++) {
            const ps2_vk_vertex *c = &rep_verts[d->first + k];
            float x = c->x, y = c->y;
            if (!(c->q > 0.0f && c->z > 0.0f)) continue;
            if (ps2_land_settle(&land_cam, &x, &y, c->q)) { v[k].x = x; v[k].y = y; stat_settled++; }
            else stat_loose++;
        }
    }
}

/* Whether a draw reaches as far as that. */
static int land_edge(const vk_draw *d) {
    const double near = 1.0 / land_from();
    u32 k;
    for (k = d->first; k < d->first + d->count; k++)
        if (rep_verts[k].z > 0.0f && nearness(rep_verts[k].z) < near) return 1;
    return 0;
}

/* What is drawn here lies in front of the sky and behind all else: stored depths from the sky's (0) to
   that of the last of the game's tiles (1). */
static double land_depth(double part) {
    return sky_deep + part * (sky_near * scene_depth[0] - scene_depth[1] - sky_deep);
}

/* Right over the sky and the sea. */
static void land_draw(VkCommandBuffer cmd, VkDescriptorSet sea_set) {
    static u16 list[PS2_LAND_BLOCKS];
    struct { float right[4], down[4], ahead[4], at[4], depth[4], tint[4]; } pc;
    const ps2_cloud_camera *cam = &land_cam;
    const double from = 0.98 * land_from() / 4.92;
    VkDeviceSize zero = 0;
    u32 n = ps2_land_view(&land, cam, (float)(2.0 * cam->cx), (float)(2.0 * cam->cy), from, list), i, k;
    memset(&pc, 0, sizeof pc);
    for (i = 0; i < 3u; i++) {
        pc.right[i] = (float)cam->right[i];
        pc.down[i] = (float)cam->down[i];
        pc.ahead[i] = (float)cam->ahead[i];
        pc.at[i] = (float)cam->at[i];
        pc.tint[i] = land_tint[i] / 128.0f;
    }
    pc.right[3] = (float)(cam->fx * 2.0 / rt_w);
    pc.down[3] = (float)(cam->fy * 2.0 / rt_h);
    pc.ahead[3] = (float)(cam->cx * 2.0 / rt_w - 1.0);
    pc.at[3] = (float)(cam->cy * 2.0 / rt_h - 1.0);
    pc.depth[0] = (float)land_depth(0.05);
    pc.depth[1] = (float)((land_depth(0.95) - land_depth(0.05)) * from);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 0, 1, &land_set, 0, NULL);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 2, 1, &sea_set, 0, NULL);
    vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdBindVertexBuffers(cmd, 0, 1, &land_buf, &zero);
    for (k = 0; k < 2u; k++) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, land_pipe[k]);
        for (i = 0; i < n; ) {
            u32 first = land.block[list[i]].first, count = land.block[list[i]].count;
            while (++i < n && land.block[list[i]].first == first + count) count += land.block[list[i]].count;
            vkCmdDraw(cmd, 6, count, 0, first);
        }
    }
}

/* Its colour, once it was seen on this map, and the direction to the sun. */
static float sun_glow[4];

static void sea_glow_find(void) {
    static u32 map;
    u32 i, now = ps2_ram ? ps2_ram[GAME_MAP] : 0u;
    if (now != map) { map = now; memset(sun_glow, 0, sizeof sun_glow); }
    if (sun_glow[3] > 0.0f) {
        sun_glow[3] = fminf(1.0f, sun_glow[3] + 1.0f / 30.0f);
        return;
    }
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        const vk_texture *t;
        if (!sea_sun(d)) continue;
        t = &textures[d->tex];
        if (t->rgba && t->w >= 64u && t->h >= 64u && ps2_sea_glow(t->rgba, t->w, sun_glow)) sun_glow[3] = 1.0f / 30.0f;
        return;
    }
}

/* Reads this frame's camera, sky, fog and water from its draws. */
static void sea_prepare(vk_frame *fr) {
    static ps2_sea_point points[8192], corner[4096];
    ps2_sky_point *sky = scene_skies;
    static ps2_sea_uniform uniform;
    ps2_sea_camera cam;
    u32 i, k, n = 0, ns = 0, ground = 0, corners = 0, wet = 0, known = 0;
    static float ocean = -1.0f, water[3];
    static u32 dry = 1000u;                 /* pictures without water */
    static u32 away;                        /* pictures with neither sky nor ground */
    double tint[3] = { 0.0, 0.0, 0.0 };
    const vk_draw *view = NULL;
    sea_ready = land_on = trees_here = 0;
    scene_sky = 0;
    scene_out = scene_any = 0;
    scene_nsky = 0;
    scene_deep[3] = 0.0f;
    sea_cam.ok = 0;
    memset(&light_fog, 0, sizeof light_fog);
    if (!ps2_cfg.scene_lighting || !light_ok || !fr->sea_set) return;
    game_read();
    ground_find();
    green_begin();
    {   const double far = ps2_land_far(ps2_ram);
        if (far > 0.0) land_far = far;
    }
    scene_depth_find();
    uniform.depth[0] = (float)scene_depth[0];
    uniform.depth[1] = (float)scene_depth[1];
    uniform.depth[2] = (float)(sky_near * scene_depth[0] - scene_depth[1]);
    uniform.reach[0] = 18000.0f;
    uniform.reach[1] = uniform.reach[2] = uniform.reach[3] = 0.0f;
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        if (d->first > rep_nverts || d->count > rep_nverts - d->first) continue;
        if (light_kind(d) == LIGHT_SOLID) light_fog_add(d);
        if (sea_ground(d)) {
            const ps2_vk_vertex *v = &rep_verts[d->first];
            int w = sea_tile_water(d, tint);
            if (w >= 0) { known++; wet += (u32)w; }
            ground++;
            if (d->tex < ntextures) green_count(&textures[d->tex]);
            view = d;
            for (k = 0; k < d->count && corners < 4096u; k++) {
                if (!(v[k].q > 0.0f && v[k].z > 0.0f)) continue;
                corner[corners].x = v[k].x; corner[corners].y = v[k].y;
                corner[corners++].q = v[k].q;
            }
            continue;
        }
        if (sea_shadow(d)) {
            for (k = d->first; k < d->first + d->count && n < 8192u; k++) {
                const ps2_vk_vertex *v = &rep_verts[k];
                if (!(v->q > 0.0f) || !(v->z > 0.0f)) continue;
                points[n].x = v->x; points[n].y = v->y;
                points[n].s = v->s; points[n].t = v->t; points[n].q = v->q;
                n++;
            }
        } else if (scene_sky_draw(d)) {
            if (!view) view = d;
            for (k = d->first; k < d->first + d->count && ns < 2048u; k++) {
                const ps2_vk_vertex *v = &rep_verts[k];
                if (!(v->z > 0.0f && nearness(v->z) > 0.96 / land_far && nearness(v->z) < SKY_MOST)) continue;
                sky[ns].x = v->x; sky[ns].y = v->y;
                sky[ns].r = v->r / 255.0f; sky[ns].g = v->g / 255.0f; sky[ns].b = v->b / 255.0f;
                ns++;
            }
        }
    }
    if (wet) {
        float part = dry > 30u ? 1.0f : 0.05f * fminf(1.0f, wet / 40.0f);
        for (k = 0; k < 3u; k++) water[k] += part * ((float)(tint[k] / wet / 255.0) - water[k]);
        dry = 0;
    } else if (dry < 1000u) dry++;
    scene_sky = ns > 0;
    scene_nsky = ns;
    if (view) {
        u32 from_x, to_x;
        light_columns(view, &from_x, &to_x);
        scene_halves = !view_split && to_x - from_x < view->fb_w;
        if (scene_halves) uniform.reach[3] = 1.0f;      /* the haze stays, too: it hides where the tiles end */
    }
    scene_out = ns || ground;
    scene_any = scene_out;
    for (i = 0; i < rep_ndraws; i++) {
        if (!scene_out) scene_out = cloud_card(&rep_draws[i]);
        if (!scene_any) scene_any = scene_out || craft_solid(&rep_draws[i]);
    }
    memset(uniform.fog, 0, sizeof uniform.fog);
    memset(uniform.view, 0, sizeof uniform.view);
    uniform.eye[3] = 0.0f;
    uniform.view[2] = (float)rt_scale;
    {   double spread = light_fog.n * light_fog.dd - light_fog.d * light_fog.d;
        double slope = light_fog.n >= 8.0 && spread > 1.0
                     ? (light_fog.n * light_fog.df - light_fog.d * light_fog.f) / spread : 0.0;
        if (slope > 0.0) {
            uniform.fog[0] = (float)(light_fog.color & 0xFFu) / 255.0f;
            uniform.fog[1] = (float)((light_fog.color >> 8) & 0xFFu) / 255.0f;
            uniform.fog[2] = (float)((light_fog.color >> 16) & 0xFFu) / 255.0f;
            uniform.fog[3] = 1.0f;
            memcpy(scene_haze, uniform.fog, sizeof scene_haze);
            uniform.view[0] = (float)slope;
            uniform.view[1] = (float)((light_fog.f - slope * light_fog.d) / light_fog.n);
            scene_fog[0] = uniform.view[0];
            scene_fog[1] = uniform.view[1];
        }
    }
    memcpy(fr->sea_ptr, &uniform, sizeof uniform);
    memset(&cam, 0, sizeof cam);
    away = ns || ground ? 0 : away + 1u;
    if (away > 30u) { land_known = 0; land_sign = land_next = 0; air_known = light_known = 0; }     /* the next scene may have another map */
    if (!view || (!ground && !land_known) || scene_halves) {
        ps2_sea_sky(&cam, sky, 0, &uniform);
        air_known = 0;
        if (scene_halves) light_known = 0;
        return;
    }
    if (known >= 8u) {
        float share = (float)wet / (float)known;
        ocean = ocean < 0.0f ? share : ocean + 0.03f * (share - ocean);
    }
    {   float s = (ocean - 0.3f) / 0.3f;        /* mostly land: no sea beyond the tiles */
        s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
        uniform.view[3] = s * s * (3.0f - 2.0f * s);
        sea_far = s > 0.5f;
    }
    {   const float w = (float)view->fb_w, h = (float)(view->scissor[3] + 1);
        game_find(corner, corners, w, h);
        if (game[game_at].cam.ok && game_wrong < 5u) {
            land_cam = game[game_at].cam;
            ground_settle(fr);
            if (ground) land_follow();
            if (land_known) {
                uniform.reach[0] *= (float)pow(land_far / LAND_USUAL, 1.5);     /* thicker where it hides more */
                uniform.reach[1] = (float)land_from();
                uniform.reach[2] = (float)land_to();
                uniform.reach[3] = 1.0f;
                if (ps2_ram && ps2_ram[GAME_MAP] == RAVINES) {
                    uniform.reach[0] *= MIST;
                    uniform.reach[3] = 2.0f;
                }
                memcpy(uniform.fog, scene_haze, sizeof scene_haze);
                uniform.fog[3] = 1.0f;
            }
        } else if (!view_split && ps2_sea_solve(points, n, w, h, ps2_vk_game_aspect(), &cam, &uniform)) {
            ps2_cloud_sea_camera(&cam, &land_cam);
            stat_sea_own++;
        } else {
            if (stat_sea_lost++ % 16u == 0u)
                ps2_log("sea: camera not solved from %u points of %u ground draws (field %llu)", n, ground,
                        (unsigned long long)ps2_kernel_vblank_count());
            return;
        }
    }
    ps2_cloud_to_sea(&land_cam, &cam, &uniform);
    sea_cam = cam;
    if (!ps2_sea_sky(&cam, sky, ns, &uniform)) return;
    ps2_sea_haze(&cam, sky, ns, &uniform);
    /* The sky below the horizon is black at its lowest: a sea in that colour would darken
       whenever the nose goes down.  The game's own water has one colour in all views. */
    if (dry < 1000u) memcpy(uniform.deep, water, sizeof water);
    if (ps2_ram) {
        ps2_light_scene s;
        memset(&s, 0, sizeof s);
        memcpy(s.sun, ps2_ram + GAME_LIGHT, sizeof s.sun);
        ps2_light_water(&s, uniform.deep);
    }
    sea_glow_find();
    memcpy(uniform.glow, sun_glow, sizeof sun_glow);
    if (ps2_ram) {
        const float *s = (const float *)(ps2_ram + GAME_SUN);
        float size = s[0] * s[0] + s[1] * s[1] + s[2] * s[2];
        uniform.shine[0] = s[0]; uniform.shine[1] = s[2]; uniform.shine[2] = -s[1];
        if (!(size > 0.99f && size < 1.01f)) uniform.glow[3] = 0.0f;
    } else uniform.glow[3] = 0.0f;
    trees_here = ground && (greens > 0.01f * (float)green_pictures || green_steps);
    uniform.shine[3] = green_steps / 4.0f;
    memcpy(trees_lens, uniform.ray, sizeof trees_lens);
    memcpy(trees_rise, uniform.rise, sizeof trees_rise);
    memcpy(trees_depth, uniform.depth, sizeof trees_depth);
    ps2_sea_waves((double)ps2_kernel_vblank_count() / 59.94, &uniform);
    memcpy(fr->sea_ptr, &uniform, sizeof uniform);
    if (trace_frame && stat_frames == trace_frame)
        ps2_log("sea: %u points, focal %.1f, %.0f units a map, %.0f m up at %.0f, %.0f, water %u of %u",
                n, cam.focal, cam.units, cam.height, uniform.eye[0], uniform.eye[1], wet, known);
    memcpy(scene_deep, uniform.deep, 3 * sizeof(float));
    scene_deep[3] = 1.0f;
    memcpy(scene_air, uniform.haze, sizeof uniform.haze);
    memcpy(scene_air[PS2_SEA_HAZE], uniform.high, sizeof uniform.high);
    scene_reach = uniform.reach[0];
    air_known = light_known = 1;
    stat_sea++;
    sea_ready = 1;
    land_on = uniform.reach[3] > 0.0f;
    stat_land += (u32)land_on;
}

/* ---- light on aircraft (ps2_craft.c, gs.frag) ----
   AC4's solid objects, aircraft before all, come as textured triangles lit at their
   corners.  A detailed aircraft is drawn part by part, each followed by the same triangles
   with a picture of a dim sun, added as strongly as the paint's alpha says.  gs.frag lights
   the first and the second is left out. */
enum { CRAFT_NONE, CRAFT_SKIP };    /* or CRAFT_GLOSS, CRAFT_PLAIN, CRAFT_WRECK */
#define CRAFT_MAP 2048u
static u8 craft_mark[VK_MAX_DRAWS];
static ps2_craft_vec craft_corner[3u * PS2_CRAFT_TRIS], craft_view[3u * PS2_CRAFT_TRIS],
                     craft_normal[3u * PS2_CRAFT_TRIS], craft_place[3u * PS2_CRAFT_TRIS];
static u8 craft_casts[PS2_CRAFT_TRIS];
static VkImage craft_img;
static VkDeviceMemory craft_mem;
static VkImageView craft_map_view;
static VkDescriptorSet craft_set;
static int craft_ready;                 /* there is something to light */
static u32 craft_shadow_tris;
static u64 stat_craft_tris, stat_craft_frames;

static int craft_solid(const vk_draw *d) {
    u32 way = d->frag_flags & 0xFFFFu;
    if (d->topology != PS2_VK_TRIANGLES || d->wrap || d->tex == 0xFFFF || d->tex_rt || d->clut_rt || d->date
        || d->fb_w < 480u || (d->depth & 0x118u) != 0x18u || (d->depth & 3u) != 2u + (d->depth & 1u)
        || !d->count || d->first > rep_nverts || d->count > rep_nverts - d->first) return 0;
    if (d->blend == 0u) return way == 0x4068u || way == 0u;
    /* without blending (0x100) the rest is left over from an earlier draw, and not the same in every mission */
    if (!(d->blend & 0x100u) || d->blend == 0x144u) return way == 0x68u || way == 0x4068u;
    return 0;
}

/* From the pilot's seat: solid parts very close by. */
static int seat_view(void) {
    u32 i, n = 0;
    for (i = 0; i < rep_ndraws && n < 3u; i++)
        if (craft_solid(&rep_draws[i]) && rep_verts[rep_draws[i].first].z > 0.4f
            && rep_verts[rep_draws[i].first].z < 0.9999f) n++;
    return n >= 3u;
}

/* The canopy's glass, drawn over everything seen through it. */
static int seat_glass(const vk_draw *d) {
    return d->blend == 0x144u && craft_solid(d) && rep_verts[d->first].z > 0.1f && rep_verts[d->first].z < 0.9999f;
}

static int craft_shine(const vk_draw *d, const vk_draw *base) {
    return (d->blend == 0x158u || d->blend == 0x168u) && !(d->frag_flags & 0xFFFFu) && !d->wrap
        && d->count == base->count && d->rt == base->rt && d->topology == base->topology
        && d->first <= rep_nverts && d->count <= rep_nverts - d->first
        && !memcmp(&rep_verts[d->first], &rep_verts[base->first], 3 * sizeof(float));
}

static u32 snorm2(float a, float b) {
    return ((u32)(s32)lrintf(a * 32767.0f) & 0xFFFFu) | (u32)(s32)lrintf(b * 32767.0f) << 16;
}

static int scene_seat;                  /* the picture is seen from the pilot's seat, with the cockpit */
static int scene_glass;                 /* the same, or without it */

/* ---- aircraft that are shot down (ps2_wreck.c, wreck.glsl, puff.frag) ----
   Their pieces become draws of this picture, right after the last solid thing outside of the cockpit; the
   game's own draws of the same aircraft are closed up.  Smoke, fire, oil and sparks lie under the game's
   explosions. */
#define WRECK_CORNERS (3u << 15)
#define WRECK_PUFFS 12000u
static struct { vk_draw look; u32 generation, seen; int used; } wreck_paint[PS2_WRECK_PAINTS];
static ps2_wreck_corner wreck_corners_of[2][WRECK_CORNERS], *wreck_corner = wreck_corners_of[0];        /* of each view */
static ps2_wreck_puff wreck_puffs_of[2][WRECK_PUFFS], *wreck_puff = wreck_puffs_of[0];
static ps2_wreck_uniform wreck_uniform;
static u32 wreck_corners, wreck_first, wreck_draws, wreck_puffs, wreck_done;    /* done: rep_number of the picture they belong to */
static u64 stat_wrecks;
static u32 stat_wreck_corners, stat_wreck_puffs;

static int wreck_draw(u32 i) { return i - wreck_first < wreck_draws; }

/* The number of a look: what is known by it stays the same as long as its texture does. */
static int wreck_look(u32 draw) {
    const vk_draw *d = &rep_draws[draw - 1u - view_first];
    u32 i, it = PS2_WRECK_PAINTS;
    if (draw - 1u - view_first >= rep_ndraws || !craft_solid(d) || d->tex >= ntextures || (d->blend & 0x100u)) return -1;
    for (i = 0; i < PS2_WRECK_PAINTS; i++) {
        const vk_draw *l = &wreck_paint[i].look;
        if (!wreck_paint[i].used) { if (it == PS2_WRECK_PAINTS || wreck_paint[it].used) it = i; continue; }
        if (l->tex == d->tex && wreck_paint[i].generation == textures[d->tex].generation && l->frag_flags == d->frag_flags && l->blend == d->blend
            && l->depth == d->depth && l->tex_w == d->tex_w && l->tex_h == d->tex_h && l->clut_tex == d->clut_tex && l->mip == d->mip) {
            wreck_paint[i].seen = rep_number;
            return (int)i;
        }
        if (it == PS2_WRECK_PAINTS || (wreck_paint[it].used && wreck_paint[i].seen < wreck_paint[it].seen)) it = i;
    }
    if (wreck_paint[it].used) {
        if (ps2_wreck_uses(it)) return -1;
        ps2_wreck_forget(it);
    }
    wreck_paint[it].look = *d;
    wreck_paint[it].generation = textures[d->tex].generation;
    wreck_paint[it].seen = rep_number;
    wreck_paint[it].used = 1;
    return (int)it;
}
static int wreck_fresh(int paint) {
    return wreck_paint[paint].used && textures[wreck_paint[paint].look.tex].generation == wreck_paint[paint].generation;
}

/* How bright the day is, as the game lights its models. */
static float how_bright(void) {
    const float *shine = (const float *)(ps2_ram + GAME_LIGHT), day = (shine[0] + shine[1] + shine[2]) / 2.7f;
    return day >= 0.0f && day < 1.0f ? 0.12f + 0.88f * day : 1.0f;
}

/* The ground, with the colour of what flies up from it: sand and snow are as they are drawn, below grass and trees there is
   brown earth. */
static int wreck_ground(double east, double north, ps2_land_spot *s) {
    static const float earth[3] = { 0.42f, 0.35f, 0.27f };
    float grown;
    int k;
    if (!ps2_land_at(ps2_ram, east, north, s)) return 0;
    grown = fminf(fmaxf((0.45f - (s->colour[0] + s->colour[1] + s->colour[2]) / 3.0f) / 0.25f, 0.0f), 1.0f);
    for (k = 0; k < 3; k++) {
        const float drawn = fminf(s->colour[k] * land_tint[k] / 128.0f, 1.0f);
        s->colour[k] = drawn + (earth[k] * how_bright() - drawn) * 0.7f * grown;
    }
    return 1;
}

static void wreck_prepare(vk_frame *fr) {
    static u8 hide[PS2_MODEL_MOST];
    static ps2_wreck_group group[PS2_WRECK_MOST * 4u];
    const float *light = (const float *)(ps2_ram + GAME_LIGHT);
    const vk_draw *like = NULL;
    float sun[3] = {0};
    u32 i, k, most, groups = 0, at = 0;
    if (wreck_done == rep_number && rep_number) {       /* drawn once more: its pieces are in the list already */
        if (wreck_draws && fr->sea_set) memcpy((u8 *)fr->sea_ptr + offsetof(scene_uniform, wreck), &wreck_uniform, sizeof wreck_uniform);
        return;
    }
    wreck_corners = wreck_draws = wreck_puffs = 0;
    if (!ps2_cfg.scene_wrecks || !ps2_cfg.scene_lighting || !light_ok || !puff_pipe || !fr->sea_set || !ps2_ram) {
        for (k = 0; k <= GAME_STATES; k++) game[k].world.count = 0;
        ps2_wreck_reset();
        return;
    }
    if (!rep_models || !(scene_sun[3] > 0.0f)) return;
    wreck_done = rep_number;
    ps2_wreck_view(scene_view);
    for (k = 0, i = game_at, most = ps2_wreck_fits(&game[i].world, rep_models, &scene_cam); k < GAME_STATES; k++) {
        /* the aircraft may have been read a step before that camera, or after it */
        const u32 fits = k == game_at || game[k].world.scene != game[game_at].world.scene ? 0u : ps2_wreck_fits(&game[k].world, rep_models, &scene_cam);
        if (fits > most) { most = fits; i = k; }
    }
    ps2_wreck_ground(wreck_ground);
    ps2_wreck_picture(&game[i].world, rep_models, &scene_cam, wreck_look, wreck_fresh, hide);
    {   float metres, side, size;
        int water;
        while (ps2_wreck_heard(&scene_cam, &metres, &side, &size, &water)) ps2_sfx_crash(water, size, metres, side);
    }
    for (i = 0; i < rep_models->ranges; i++) {          /* nothing is left of the game's own */
        const ps2_model_range *r = &rep_models->range[i];
        if (!hide[r->model] || r->first + r->count > rep_nverts) continue;
        for (k = r->first + 1u; k < r->first + r->count; k++) {
            rep_verts[k] = rep_verts[r->first];
            ((ps2_vk_vertex *)fr->vptr)[k] = rep_verts[r->first];
        }
    }
    if (!ps2_wreck_any()) return;
    for (i = 0; i < PS2_WRECK_PAINTS; i++)
        if (wreck_paint[i].used && ps2_wreck_uses(i)) { textures[wreck_paint[i].look.tex].rec_seq = tex_rec_seq; wreck_paint[i].seen = rep_number; }
    for (i = 0; i < rep_ndraws; i++) {                  /* where they belong */
        const vk_draw *d = &rep_draws[i];
        const float z = d->first < rep_nverts ? rep_verts[d->first].z : 0.0f;
        if (craft_solid(d) && z > 0.4f && z < 0.9999f) { if (like) break; continue; }
        if (like && (cloud_card(d) || effect_kind(d) != EFFECT_NONE || light_kind(d) == LIGHT_HUD)) break;
        if (light_kind(d) == LIGHT_SOLID && d->topology == PS2_VK_TRIANGLES) { like = d; at = i + 1u; }
    }
    wreck_puffs = ps2_wreck_puffs(&scene_cam, scene_cam.fy * rt_scale, wreck_puff, WRECK_PUFFS);
    if (wreck_puffs > stat_wreck_puffs) stat_wreck_puffs = wreck_puffs;
    stat_wrecks++;
    if (!like) return;
    wreck_corners = ps2_wreck_solid(&scene_cam, wreck_corner, WRECK_CORNERS, group, &groups, &wreck_uniform);
    memcpy((u8 *)fr->sea_ptr + offsetof(scene_uniform, wreck), &wreck_uniform, sizeof wreck_uniform);
    if (!wreck_corners || rep_nverts + wreck_corners + 3u * PS2_CRAFT_TRIS + 2u * WRECK_PUFFS > VK_MAX_VERTS
        || view_before + rep_ndraws + view_after + groups > VK_MAX_DRAWS) {
        wreck_corners = 0;
        return;
    }
    if (wreck_corners > stat_wreck_corners) stat_wreck_corners = wreck_corners;
    for (k = 0; k < 3u; k++) {
        sun[0] += scene_sun[k] * (float)scene_cam.right[k];
        sun[1] += scene_sun[k] * (float)scene_cam.down[k];
        sun[2] += scene_sun[k] * (float)scene_cam.ahead[k];
    }
    for (i = 0; i < wreck_corners; i++) {
        const ps2_wreck_corner *c = &wreck_corner[i];
        ps2_vk_vertex v;
        const double q = 1.0 / c->at[2];
        const float lit = fmaxf(c->normal[0] * sun[0] + c->normal[1] * sun[1] + c->normal[2] * sun[2], 0.0f);
        const float size = sqrtf(c->normal[0] * c->normal[0] + c->normal[1] * c->normal[1] + c->normal[2] * c->normal[2]), to = size > 1e-6f ? 1.0f / size : 0.0f;
        v.x = (float)(scene_cam.cx + scene_cam.fx * c->at[0] * q);
        v.y = (float)(scene_cam.cy + scene_cam.fy * c->at[1] * q);
        v.z = (float)(scene_depth[0] * q - scene_depth[1]);
        v.r = 128.0f * fminf(light[16] + light[0] * lit, 1.99f);        /* the game's own light, for when aircraft are not lit anew */
        v.g = 128.0f * fminf(light[17] + light[1] * lit, 1.99f);
        v.b = 128.0f * fminf(light[18] + light[2] * lit, 1.99f);
        v.a = 128.0f;
        v.s = (float)(c->s * q);
        v.t = (float)(c->t * q);
        v.q = (float)q;
        v.fog = fminf(fmaxf(1.0f - (scene_fog[0] * c->at[2] + scene_fog[1]), 0.0f), 1.0f);
        v.round_uv = c->code;
        v.clamp_u = snorm2(c->normal[0] * to, c->normal[1] * to);
        v.clamp_v = snorm2(c->normal[2] * to, ps2_cfg.scene_aircraft ? 1.0f : 0.0f);
        rep_verts[rep_nverts + i] = v;
    }
    memcpy((ps2_vk_vertex *)fr->vptr + rep_nverts, rep_verts + rep_nverts, wreck_corners * sizeof *rep_verts);
    {   const vk_draw base = *like;
        memmove(&rep_draws[at + groups], &rep_draws[at], (rep_ndraws + view_after - at) * sizeof *rep_draws);
        for (i = 0; i < groups; i++) {
            const vk_draw *l = &wreck_paint[group[i].paint].look;
            vk_draw d = *l;
            d.seq = base.seq;
            d.first = rep_nverts + group[i].first;
            d.count = group[i].count;
            d.rt = base.rt;
            d.zrt = base.zrt;
            d.fb_w = base.fb_w;
            d.fb_h = base.fb_h;
            d.fogcol = base.fogcol;
            memcpy(d.scissor, base.scissor, sizeof d.scissor);
            rep_draws[at + i] = d;
        }
        rep_ndraws += groups;
        rep_nverts += wreck_corners;
        wreck_first = at;
        wreck_draws = groups;
    }
}

/* Foam on the sea where one has fallen in, in this picture or none. */
static void wreck_foam(vk_frame *fr) {
    ps2_wreck_foam f;
    if (!fr->sea_set) return;
    if (wreck_done == rep_number && rep_number) ps2_wreck_marks(&scene_cam, &f);
    else memset(&f, 0, sizeof f);
    memcpy((u8 *)fr->sea_ptr + offsetof(scene_uniform, foam), &f, sizeof f);
}

/* All of the view may be drawn to, wherever the last draw was. */
static void view_open(VkCommandBuffer cmd, const vk_draw *d) {
    const u32 used_w = d->fb_w, used_h = (u32)(d->scissor[3] + 1);
    VkViewport vp;
    VkRect2D sc;
    memset(&vp, 0, sizeof vp);
    vp.width = (float)(rt_w * rt_scale);
    vp.height = (float)(rt_h * rt_scale);
    vp.maxDepth = 1.0f;
    memset(&sc, 0, sizeof sc);
    sc.extent.width = (used_w < rt_w ? used_w : rt_w) * rt_scale;
    sc.extent.height = (used_h < rt_h ? used_h : rt_h) * rt_scale;
    view_part(&sc, sc.extent.width, 0);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
}

/* Draws the flames that no draw of the game's stands for.  copied: the scene's depth is ready for it.  Leaves nothing bound. */
static void flames_alone(VkCommandBuffer cmd, vk_frame *fr, const vk_draw *d, vk_target *t, vk_target *zt, int copied) {
    if (!copied && effects_scene(cmd, fr, zt, d->fb_w, (u32)(d->scissor[3] + 1)) != 0) return;
    select_target(cmd, t, zt);
    view_open(cmd, d);
    if (flame_draw(cmd, FLAME_ALONE, fr->sea_set)) t->snap_valid = 0;
}

/* Draws the smoke and all that belongs to it.  copied: the scene's depth is ready for it.  Leaves nothing bound. */
static void wreck_smoke(VkCommandBuffer cmd, vk_frame *fr, const vk_draw *d, vk_target *t, vk_target *zt, int copied) {
    struct { float target[4], lens[4], right[4], down[4], ahead[4], sun[4]; } pc;
    const u32 used_w = d->fb_w, used_h = (u32)(d->scissor[3] + 1);
    VkDeviceSize where = (VkDeviceSize)(VK_MAX_VERTS - (1u + scene_view) * WRECK_PUFFS) * sizeof(ps2_vk_vertex);
    VkDescriptorSet sets[5];
    u32 k;
    if (!effects_ok || (!noise_img && noise_make() != 0)) return;
    if (!noise_there) {
        if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
        noise_upload(cmd);
    }
    if (!copied && effects_scene(cmd, fr, zt, used_w, used_h) != 0) return;
    if (way_scene(cmd, fr, used_w, used_h) != 0) return;
    memcpy((u8 *)fr->vptr + where, wreck_puff, wreck_puffs * sizeof *wreck_puff);
    select_target(cmd, t, zt);
    memset(&pc, 0, sizeof pc);
    pc.target[0] = 2.0f / (float)rt_w;
    pc.target[1] = 2.0f / (float)rt_h;
    pc.target[2] = (float)rt_scale;
    pc.lens[0] = (float)scene_cam.fx;
    pc.lens[1] = (float)scene_cam.fy;
    pc.lens[2] = (float)scene_cam.cx;
    pc.lens[3] = (float)scene_cam.cy;
    for (k = 0; k < 3u; k++) {
        pc.right[k] = (float)scene_cam.right[k];
        pc.down[k] = (float)scene_cam.down[k];
        pc.ahead[k] = (float)scene_cam.ahead[k];
        pc.sun[0] += scene_sun[k] * (float)scene_cam.right[k];
        pc.sun[1] += scene_sun[k] * (float)scene_cam.down[k];
        pc.sun[2] += scene_sun[k] * (float)scene_cam.ahead[k];
    }
    pc.sun[3] = how_bright();
    sets[0] = zscene_set;
    sets[1] = noise_set;
    sets[2] = fr->sea_set;
    sets[3] = way_set ? way_set : blank_set;
    sets[4] = cloud_cover ? cloud_cover : blank_set;
    view_open(cmd, d);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, puff_pipe);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 0, 5, sets, 0, NULL);
    vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof pc, &pc);
    vkCmdBindVertexBuffers(cmd, 0, 1, &fr->vbuf, &where);
    vkCmdDraw(cmd, 6, wreck_puffs, 0, 0);
    scene_smoked = 1;
    t->snap_valid = 0;
}

/* The picture shows the same step of the scene as the one before it: a pause, or the game is slow. */
static int scene_stands(double seconds) {
    static double before;
    static u32 last;
    static int stands;
    if (seconds != before) {
        stands = ps2_ram && game[game_at].clock == last;
        last = game[game_at].clock;
        before = seconds;
    }
    return stands;
}

/* The light on everything (ps2_light.c): the sun's, with the shadows of the clouds and of the mountains, and the sky's. */
static int shade_on;                    /* the ground gets our shadows of the clouds, not the game's */

/* What the ground is made of as one sees it from close by: a picture each of grass, soil, rock, snow and paving (close.frag), a square that goes on into
   itself.  Made once, with the program's first picture: it takes as long as several.  close_there: 0 not made, 1 there is room for them, 2 they are in it,
   -1 there is none. */
#define CLOSE_SIDE 1024u
#define CLOSE_LEVELS 11u
#define CLOSE_KINDS 5u
static VkImage close_img;
static VkDeviceMemory close_mem;
static VkImageView close_view, close_into[CLOSE_KINDS];
static int close_there;

static void close_make(void) {
    VkImageViewCreateInfo vi;
    u32 k;
    close_there = -1;
    if (!close_pipe || max_layers < CLOSE_KINDS
        || make_image_layers(CLOSE_SIDE, CLOSE_SIDE, CLOSE_LEVELS, CLOSE_KINDS, VK_FORMAT_R8G8B8A8_UNORM,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, &close_img, &close_mem, &close_view) != 0) return;
    memset(&vi, 0, sizeof vi);
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = close_img;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VK_FORMAT_R8G8B8A8_UNORM;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = vi.subresourceRange.layerCount = 1;
    for (k = 0; k < CLOSE_KINDS; k++) {
        vi.subresourceRange.baseArrayLayer = k;
        if (vkCreateImageView(dev, &vi, NULL, &close_into[k]) != VK_SUCCESS) return;
    }
    close_there = 1;
}

/* One of its sizes, all the pictures of it, goes from one use to the next. */
static void close_turn(VkCommandBuffer cmd, u32 level, u32 levels, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 after, VkAccessFlags2 wrote,
                       VkPipelineStageFlags2 before, VkAccessFlags2 reads) {
    VkImageMemoryBarrier2 b;
    barrier_fill(&b, close_img, VK_IMAGE_ASPECT_COLOR_BIT, from, to, after, wrote, before, reads);
    b.subresourceRange.baseMipLevel = level;
    b.subresourceRange.levelCount = levels;
    b.subresourceRange.layerCount = CLOSE_KINDS;
    barrier_flush(cmd, &b, 1);
}

static void close_draw(VkCommandBuffer cmd) {       /* outside of any rendering */
    VkRenderingAttachmentInfo col;
    VkRenderingInfo ri;
    VkViewport vp;
    VkImageBlit bl;
    u32 k;
    close_turn(cmd, 0, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    memset(&col, 0, sizeof col);
    col.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    col.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    col.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof ri);
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = ri.renderArea.extent.height = CLOSE_SIDE;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &col;
    memset(&vp, 0, sizeof vp);
    vp.width = vp.height = (float)CLOSE_SIDE;
    vp.maxDepth = 1.0f;
    for (k = 0; k < CLOSE_KINDS; k++) {
        const float push[2] = { (float)k, (float)CLOSE_SIDE };
        col.imageView = close_into[k];
        vkCmdBeginRendering(cmd, &ri);
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &ri.renderArea);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, close_pipe);
        vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof push, push);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        vkCmdEndRendering(cmd);
    }
    close_turn(cmd, 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    close_turn(cmd, 1, CLOSE_LEVELS - 1u, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
               VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    for (k = 1; k < CLOSE_LEVELS; k++) {
        memset(&bl, 0, sizeof bl);
        bl.srcSubresource.aspectMask = bl.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        bl.srcSubresource.layerCount = bl.dstSubresource.layerCount = CLOSE_KINDS;
        bl.srcSubresource.mipLevel = k - 1u;
        bl.dstSubresource.mipLevel = k;
        bl.srcOffsets[1].x = bl.srcOffsets[1].y = (s32)(CLOSE_SIDE >> (k - 1u));
        bl.dstOffsets[1].x = bl.dstOffsets[1].y = (s32)(CLOSE_SIDE >> k);
        bl.srcOffsets[1].z = bl.dstOffsets[1].z = 1;
        vkCmdBlitImage(cmd, close_img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, close_img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
        close_turn(cmd, k, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
                   VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    }
    close_turn(cmd, 0, CLOSE_LEVELS, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_TRANSFER_BIT,
               VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    close_there = 2;
}

/* Up to 1.4 km from the camera all tiles lie side by side in one picture, and what grows there in another: that of a tile alone says nothing about
   what is beside it, and where the next one began the shade of a tree ended as if it were cut.  The game's own pictures are read from its memory, as the
   ground close by has them.  Each tile has its place, and another one comes there after WOODS_TILES of them.  A third one tells the lines of sight over
   open country that there is no tree to look for. */
static struct {
    VkImage ground, grown, any;
    VkDeviceMemory ground_mem, grown_mem, any_mem;
    VkImageView ground_view, grown_view, any_view;
    VkDescriptorSet set, grown_set;
    s32 at[WOODS_TILES * WOODS_TILES][2];   /* which tile is in each place */
    u64 land, of;                           /* the map they are from, and what the second picture was made for */
    u32 turn;
    u32 fresh[WOODS_TILES];                 /* the places with something in them that is not on the card yet: a row in each number, a bit for each place */
    int there;                              /* it is for this picture */
    const vk_draw *by;                      /* some of the ground that the game draws in it */
} woods[2];                                 /* of each view */
static u8 woods_kept[2][WOODS_SIDE * WOODS_SIDE * 4u];

static void woods_follow(void) {
    const double tile = 2048.0 / 4.92;
    const u32 v = scene_view, row = WOODS_SIDE * 4u;
    s32 x0, z0, x, z;
    u32 i;
    woods[v].there = 0;
    if (!land_on || !land_sign || !grow_pipe || !scene_cam.ok || !ps2_ram) return;
    if (!(fabs(scene_cam.at[0]) < 1e6 && fabs(scene_cam.at[1]) < 1e6)) return;
    for (i = 0; i < rep_ndraws && !((rep_draws[i].frag_flags >> 16 & 1u) && sea_ground(&rep_draws[i])); i++) {}
    if (i == rep_ndraws) return;
    woods[v].by = &rep_draws[i];
    if (!woods[v].grown) {
        if (make_image(WOODS_SIDE, WOODS_SIDE, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                       &woods[v].ground, &woods[v].ground_mem, &woods[v].ground_view) != 0
            || make_image(WOODS_SIDE, WOODS_SIDE, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                          &woods[v].grown, &woods[v].grown_mem, &woods[v].grown_view) != 0
            || make_image(WOODS_SIDE, WOODS_SIDE, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                          &woods[v].any, &woods[v].any_mem, &woods[v].any_view) != 0) {
            woods[v].grown = VK_NULL_HANDLE;
            return;
        }
        woods[v].set = alloc_set_s(woods[v].ground_view, sampler_mip);
        woods[v].grown_set = alloc_set_s(woods[v].grown_view, sampler_point);
    }
    x0 = (s32)floor(scene_cam.at[0] / tile + PS2_LAND_SIDE / 2 - 0.5 * WOODS_TILES + 0.5);
    z0 = (s32)floor(scene_cam.at[1] / tile + PS2_LAND_SIDE / 2 - 0.5 * WOODS_TILES + 0.5);
    woods[v].turn++;
    for (z = z0; z < z0 + (s32)WOODS_TILES; z++) for (x = x0; x < x0 + (s32)WOODS_TILES; x++) {
        const u32 a = (u32)x % WOODS_TILES, b = (u32)z % WOODS_TILES, n = b * WOODS_TILES + a;
        static u8 now[PS2_LAND_DOTS * PS2_LAND_DOTS * 4u];
        const int known = woods[v].land == land_sign && woods[v].at[n][0] == x && woods[v].at[n][1] == z;
        if (known && woods[v].turn % (WOODS_TILES * WOODS_TILES) != n) continue;       /* now and then again: it may still have been on its way from the disc */
        if (!ps2_land_ground(ps2_ram, x, z, now, PS2_LAND_DOTS * 4u)) { woods[v].land = 0; return; }
        if (!known) woods[v].fresh[b] |= 1u << a;       /* even with the same picture it may be a town here, and none there */
        for (i = 0; i < PS2_LAND_DOTS; i++) {
            u8 *to = woods_kept[v] + (b * PS2_LAND_DOTS + i) * row + a * PS2_LAND_DOTS * 4u;
            if (!memcmp(to, now + i * PS2_LAND_DOTS * 4u, PS2_LAND_DOTS * 4u)) continue;
            memcpy(to, now + i * PS2_LAND_DOTS * 4u, PS2_LAND_DOTS * 4u);
            woods[v].fresh[b] |= 1u << a;
        }
        woods[v].at[n][0] = x;
        woods[v].at[n][1] = z;
    }
    woods[v].land = land_sign;
    woods[v].there = 1;
}

/* Outside of any rendering, and before anything asks for it.  Only what has come into the map is copied; it is drawn again with the places beside it, as
   what stands on a dot is up to those around it (paved in grow.frag goes the farthest, 50 of them). */
static void woods_make(VkCommandBuffer cmd, const vk_frame *fr) {
    static const float dots[4] = { 0.0f, 0.0f, (float)WOODS_SIDE, (float)WOODS_SIDE };
    static VkBufferImageCopy copy[WOODS_TILES * WOODS_TILES];
    const u32 v = scene_view, row = WOODS_SIDE * 4u, all = (1u << WOODS_TILES) - 1u;
    const vk_draw *d = woods[v].by;
    const int first = !woods[v].of;
    u32 wide[WOODS_TILES], again[WOODS_TILES], a, b, i, n = 0;
    u64 of;
    if (!woods[v].there) return;
    of = 1u | (u64)green_steps << 1 | (u64)(d->frag_flags >> 17 & 1u) << 5 | land_sign << 8;
    for (b = 0; b < WOODS_TILES; b++) {
        if (first) woods[v].fresh[b] = all;
        for (a = 0; a < WOODS_TILES; a++) if (woods[v].fresh[b] >> a & 1u) {
            const size_t at = (size_t)(b * PS2_LAND_DOTS * WOODS_SIDE + a * PS2_LAND_DOTS) * 4u;
            VkBufferImageCopy *c = &copy[n++];
            for (i = 0; i < PS2_LAND_DOTS; i++) memcpy((u8 *)fr->woods_ptr + at + i * row, woods_kept[v] + at + i * row, PS2_LAND_DOTS * 4u);
            memset(c, 0, sizeof *c);
            c->bufferOffset = at;
            c->bufferRowLength = WOODS_SIDE;
            c->imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            c->imageSubresource.layerCount = 1;
            c->imageOffset.x = (s32)(a * PS2_LAND_DOTS);
            c->imageOffset.y = (s32)(b * PS2_LAND_DOTS);
            c->imageExtent.width = c->imageExtent.height = PS2_LAND_DOTS;
            c->imageExtent.depth = 1;
        }
        wide[b] = (woods[v].fresh[b] | woods[v].fresh[b] << 1 | woods[v].fresh[b] >> 1 | woods[v].fresh[b] << (WOODS_TILES - 1u) | woods[v].fresh[b] >> (WOODS_TILES - 1u)) & all;
        woods[v].fresh[b] = 0;
    }
    if (!n && woods[v].of == of) return;
    for (b = 0; b < WOODS_TILES; b++) again[b] = wide[b] | wide[(b + 1u) % WOODS_TILES] | wide[(b + WOODS_TILES - 1u) % WOODS_TILES];
    if (n) {
        barrier(cmd, woods[v].ground, VK_IMAGE_ASPECT_COLOR_BIT, first ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdCopyBufferToImage(cmd, fr->woods_buf, woods[v].ground, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, n, copy);
        barrier(cmd, woods[v].ground, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    }
    grow_into(cmd, fr, d, woods[v].grown, woods[v].grown_view, WOODS_SIDE, WOODS_SIDE, woods[v].set, woods[v].set, dots, 1.0f, woods[v].of == of ? again : NULL);
    grow_into(cmd, fr, d, woods[v].any, woods[v].any_view, WOODS_SIDE, WOODS_SIDE, woods[v].grown_set, woods[v].set, dots, 0.0f, woods[v].of == of ? again : NULL);
    woods[v].of = of;
}

static void daylight_prepare(vk_frame *fr) {
    static ps2_light_uniform u;
    static float bright;                /* how bright the land of this map is */
    static u64 lit_sign;                /* the map that lit_kept is made from, */
    static float lit_sun[3];            /* and the sun */
    VkImageView now[6];
    int k;
    shade_on = 0;
    if (!fr->sea_set) return;
    memset(&u, 0, sizeof u);
    u.white[0] = u.white[1] = u.white[2] = 1.0f;
    if (scene_sun[3] && light_known && ps2_ram) {
        if (land_on && land_sign && (lit_sign != land_sign || memcmp(lit_sun, scene_sun, sizeof lit_sun))) {      /* another mission */
            float *high = malloc(2u * PS2_LAND_PLACES * PS2_LAND_PLACES * sizeof *high);
            lit_sign = land_sign;
            memcpy(lit_sun, scene_sun, sizeof lit_sun);
            bright = 0.0f;
            lit_there = 0;
            if (high && ps2_land_shape(ps2_ram, high, high + PS2_LAND_PLACES * PS2_LAND_PLACES)) {
                const float *of = high + PS2_LAND_PLACES * PS2_LAND_PLACES;
                bright = ps2_light_bright(of);
                ps2_light_land(high, of, scene_sun, lit_kept);
                lit_there = lit_img || places_make(&lit_img, &lit_mem, &lit_view, &lit_buf, &lit_bmem, &lit_ptr) == 0;
            }
            free(high);
        }
        scene_light.land = bright;
        shade_on = land_on && cloud_ready && map_there && (sky.any || sky.shades) && !sky.few;
        ps2_light_view(&scene_light, &scene_cam, shade_on ? &sky : NULL, &u);
        u.up[3] = lit_there ? 1.0f : 0.0f;
        if (!land_on) u.sunny[3] = 0.0f;
    }
    now[0] = map_there ? map_view : blank_view;
    now[1] = lit_there ? lit_view : blank_view;
    now[2] = close_there > 0 ? close_view : blank_layers;
    if (land_on && close_there > 0) {
        for (k = 0; k < 2; k++) u.place[k] = (float)(scene_cam.at[k] - PS2_LIGHT_NEAR * floor(scene_cam.at[k] / PS2_LIGHT_NEAR));
        u.place[2] = (float)scene_cam.at[2];
        u.place[3] = 1.0f;
        ps2_land_built(ps2_ram, ps2_ram ? ps2_ram[GAME_MAP] : 0u, scene_cam.at[0], scene_cam.at[1], u.built);
    }
    now[3] = now[4] = now[5] = blank_view;
    houses_here[scene_view] = 0;
    if (woods[scene_view].there) {
        now[3] = woods[scene_view].grown_view;
        now[4] = woods[scene_view].ground_view;
        now[5] = woods[scene_view].any_view;
        u.woods[0] = (float)(4.92 / 2048.0 / WOODS_TILES);
        u.woods[1] = (float)(0.5 * (WOODS_TILES - 1u) * 2048.0 / 4.92 - 20.0);
        for (k = 0; k < PS2_LAND_BUILT * PS2_LAND_BUILT; k++) houses_here[scene_view] |= fabsf(u.built[k]) >= 1.0f + PS2_LAND_HOUSES;
        memcpy(built_here, u.built, sizeof built_here);
        ps2_land_bare(ps2_ram ? ps2_ram[GAME_MAP] : 0u, scene_cam.at[0], scene_cam.at[1], u.bare);
        ps2_land_roofs(ps2_ram ? ps2_ram[GAME_MAP] : 0u, &u.woods[2], &u.woods[3]);
    }
    for (k = 0; k < 6; k++) if (fr->sea_maps[k] != now[k]) {
        VkDescriptorImageInfo di;
        VkWriteDescriptorSet w;
        memset(&di, 0, sizeof di);
        di.sampler = k == 3 || k == 5 ? sampler_point : sampler_mip;
        di.imageView = fr->sea_maps[k] = now[k];
        di.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        memset(&w, 0, sizeof w);
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = fr->sea_set;
        w.dstBinding = 1u + (u32)k;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &di;
        vkUpdateDescriptorSets(dev, 1, &w, 0, NULL);
    }
    memcpy((u8 *)fr->sea_ptr + offsetof(scene_uniform, light), &u, sizeof u);
}

/* The rain in the air, water on the canopy, or on the lens where there is none, and the clouds' shadow. */
static void flight_prepare(vk_frame *fr) {
    ps2_glass_uniform u;
    if (!fr->sea_set) return;
    memset(&u, 0, sizeof u);
    if (flight_on && noise_kept) {
        double craft[3][3], seconds = (double)ps2_kernel_vblank_count() / 59.94;
        int k, c;
        flight.snow = scene_snow;
        flight.falls = (float)ps2_cloud_game_rain(ps2_ram, map_there && sky.cover > 0.0 ? map_kept : NULL, scene_cam.at);
        flight.held = scene_stands(seconds);
        ps2_cloud_fly(&flight, &sky, map_kept, noise_kept, scene_cam.at, scene_sun, seconds);
        for (k = 0; k < 3; k++) for (c = 0; c < 3; c++)
            craft[k][c] = scene_lean[k][0] * scene_cam.right[c] + scene_lean[k][1] * scene_cam.down[c]
                        + scene_lean[k][2] * scene_cam.ahead[c];
        ps2_cloud_glass(&flight, &scene_cam, (const double (*)[3])craft, scene_sun, &u);
        if (ps2_ram) {      /* by day the sun's colours are about 1; a moon hardly glows in water, least of all on a lens */
            const float *shine = (const float *)(ps2_ram + GAME_LIGHT);
            float bright = (shine[0] + shine[1] + shine[2]) / 2.7f;
            if (bright >= 0.0f && bright < 1.0f) u.light[3] *= powf(bright, scene_seat ? 2.0f : 4.0f);
        }
        if (!scene_view) {
            ps2_sfx_cloud(flight.inside, flight.shower, scene_snow, scene_glass);
            ps2_hle_camera_cloud(flight.inside);
        }
        if (!scene_seat) u.wind[3] = 0.0f;        /* no glass in this view */
        if (scene_view) u.side[3] = fmodf(u.side[3] + 211.0f, 512.0f);      /* the second player has drops of their own */
        u.area[0] = view_split ? (float)view_to : 2.0f * (float)scene_cam.cx;
        u.area[1] = 2.0f * (float)scene_cam.cy;
        u.area[2] = 0.06f;
        u.area[3] = scene_seat ? 0.0f : flight.lens;
        if (trace_frame && stat_frames == trace_frame)
            ps2_log("flight: cloud %.2f rain %.2f sun %.2f wet %.2f run %.2f, %.0f m/s, seat %d, glass %d, eye %.1f %.1f %.1f", flight.inside,
                    flight.shower, flight.light, flight.wet, flight.run, flight.speed, scene_seat, scene_glass, craft_eye[0], craft_eye[1], craft_eye[2]);
    }
    ps2_wreck_view(scene_view);
    if (wreck_done == rep_number && (flight_on || !scene_glass)) ps2_wreck_oil(u.oil);
    u.oil[3] = scene_glass ? 1.0f : 0.0f;
    memcpy((u8 *)fr->sea_ptr + offsetof(scene_uniform, glass), &u, sizeof u);
}

/* The star that the game lays over the finished picture where the sun is, as far away as the sky.  It asks its depth buffer how
   much of the sun is to be seen, and there are no clouds in that. */
static int sun_star(const vk_draw *d) {
    u32 k;
    if (d->blend != 0x148u || (d->depth & 7u) != 1u || d->tex == 0xFFFF || d->tex_rt || d->tex_self || d->fb_w < 480u
        || d->count != 6u || d->first > rep_nverts || d->count > rep_nverts - d->first) return 0;
    for (k = 0; k < 6u; k++) {
        const ps2_vk_vertex *v = &rep_verts[d->first + k];
        if (!(v->z > 0.0f) || v->z != rep_verts[d->first].z || nearness(v->z) >= sky_near) return 0;
    }
    return 1;
}

/* The cockpit, and aircraft with the game's own light, are lit at their corners: darkens those
   when a cloud stands before the sun.  And that hides the sun's star. */
static void flight_shade(vk_frame *fr) {
    const float light = flight.light + ps2_light_closed(&scene_light) * (1.0f - flight.light);
    float dim, shine;
    u32 i, k;
    if (!flight_on || !noise_kept || flight.light > 0.995f) return;
    shine = 0.25f + 0.75f * light;
    dim = 0.72f + 0.28f * light;
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        ps2_vk_vertex *v;
        float by = dim;
        if (craft_ready && craft_mark[i]) continue;
        if (sun_star(d)) by = flight.light * flight.light;
        else if (!craft_solid(d)) {
            const ps2_vk_vertex *c;
            if ((d->blend != 0x158u && d->blend != 0x168u) || d->topology != PS2_VK_TRIANGLES || d->wrap || d->fb_w < 480u
                || !d->count || d->first > rep_nverts || d->count > rep_nverts - d->first) continue;
            c = &rep_verts[d->first];
            if (!(c->z > 0.0f && c->z < 0.9999f) || c->q < 0.002f) continue;
            by = shine;
        } else if (rep_verts[d->first].q < 0.002f) continue;    /* further than 100 m */
        v = (ps2_vk_vertex *)fr->vptr + d->first;
        for (k = 0; k < d->count; k++) {
            const ps2_vk_vertex *c = &rep_verts[d->first + k];
            v[k].r = c->r * by;
            v[k].g = c->g * by;
            v[k].b = c->b * by;
        }
    }
}

static void craft_prepare(vk_frame *fr) {
    static ps2_craft_uniform u;
    static u32 first[VK_MAX_DRAWS];
    static float last[12];
    static int away = 31;
    const float *light = (const float *)(ps2_ram + GAME_LIGHT);
    ps2_cloud_camera cam = scene_cam;
    float wide = 512.0f, zoom, mean, high, low, z;
    u32 i, k, t, tris = 0;
    double agree = 0.0;
    u32 shone = 0;
    int c, seat = 0;
    craft_ready = 0;
    craft_shadow_tris = 0;
    /* a model in a menu is drawn with other light: a flight begins with a sky, the ground or
       clouds, and ends when there is nothing solid either */
    away = scene_out ? 0 : scene_any && away <= 30 ? away : away + 1;
    if (away > 30) return;
    if (!ps2_cfg.scene_lighting || !ps2_cfg.scene_aircraft || !light_ok || !fr->sea_set || !ps2_ram
        || !scene_sun[3]) return;
    for (k = 0; k < 12; k++) last[k] = light[k + (k >= 8 ? 8 : 0)];
    for (k = 0; k < 11; k++) if ((k & 3u) != 3u && !(last[k] >= 0.0f && last[k] <= 4.0f)) return;
    if (last[0] + last[1] + last[2] + last[8] + last[9] + last[10] < 0.05f) return;

    memset(craft_mark, 0, rep_ndraws);
    /* seen from the pilot's seat: the cockpit is all around, and its instruments glow */
    for (i = 0; i < rep_ndraws && !seat; i++) {
        const vk_draw *d = &rep_draws[i];
        if (craft_solid(d) && rep_verts[d->first].z > 0.4f && rep_verts[d->first].z < 0.9999f && !wreck_draw(i)) seat = 1;
    }
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        const ps2_vk_vertex *v;
        if (wreck_draw(i)) { craft_mark[i] = CRAFT_WRECK; continue; }
        if (!craft_solid(d)) continue;
        v = &rep_verts[d->first];
        /* one draw may hold several aircraft, near and far */
        for (k = 0, z = 0.0f; k < d->count; k++) if (v[k].z > z) z = v[k].z;
        if (!(nearness(z) > 1.0 / 6500.0 && z < (seat ? 0.05f : 0.9999f))) continue;
        if (d->count / 3u > PS2_CRAFT_TRIS - tris) break;
        wide = (float)d->fb_w;
        craft_mark[i] = CRAFT_PLAIN;
        first[i] = tris;
        for (t = 0; t < d->count / 3u; t++, tris++) {
            for (k = 0; k < 3; k++) craft_corner[3 * tris + k] = (ps2_craft_vec){ v[3 * t + k].x, v[3 * t + k].y, v[3 * t + k].z };
            craft_casts[tris] = d->blend != 0x144u;
        }
        if (i + 1u < rep_ndraws && craft_shine(&rep_draws[i + 1u], d)) {
            craft_mark[i] = CRAFT_GLOSS;
            craft_mark[++i] = CRAFT_SKIP;
        }
    }
    if (!tris && !wreck_draws) return;
    cam.cx = view_middle(wide);
    ps2_craft_normals(&cam, craft_corner, tris, craft_view, craft_normal);
    for (i = 0; i + 3u <= wreck_corners && tris < PS2_CRAFT_TRIS; i += 3u, tris++) {      /* wrecks bring their own directions, but throw shadows */
        for (k = 0; k < 3; k++) craft_view[3 * tris + k] = (ps2_craft_vec){ wreck_corner[i + k].at[0], wreck_corner[i + k].at[1], wreck_corner[i + k].at[2] };
        craft_casts[tris] = 1;
    }
    for (i = 0; i + 1u < rep_ndraws; i++) {
        const ps2_vk_vertex *v = &rep_verts[rep_draws[i + 1u].first];
        if (craft_mark[i] != CRAFT_GLOSS) continue;
        for (k = 0; k < rep_draws[i].count / 3u * 3u; k++)
            if (v[k].q > 0.0f) {
                ps2_craft_vec *n = &craft_normal[3u * first[i] + k], was = *n;
                ps2_craft_shine(&cam, v[k].s / v[k].q, v[k].t / v[k].q, n);
                if (n->x != was.x || n->y != was.y) { agree += n->x * was.x + n->y * was.y + n->z * was.z; shone++; }
            }
    }

    memset(&u, 0, sizeof u);
    u.lens[0] = (float)(1.0 / cam.fx);
    u.lens[1] = (float)(1.0 / cam.fy);
    u.lens[2] = (float)cam.cx;
    u.lens[3] = (float)cam.cy;
    for (k = 0; k < 3; k++) {
        u.sun[0] += scene_sun[k] * (float)cam.right[k];
        u.sun[1] += scene_sun[k] * (float)cam.down[k];
        u.sun[2] += scene_sun[k] * (float)cam.ahead[k];
    }
    u.up[0] = (float)cam.right[2];
    u.up[1] = (float)cam.down[2];
    u.up[2] = (float)cam.ahead[2];
    ps2_craft_sky(&cam, scene_skies, scene_nsky, scene_haze, &u);
    for (c = 0; c < 3; c++) u.ground[c] = scene_deep[3] > 0.0f ? 1.3f * scene_deep[c] : 0.55f * scene_haze[c];
    mean = high = low = 0.0f;
    for (c = 0; c < 3; c++) {
        high += (u.sky[c] + u.skyline[c]) / 6.0f;
        low += u.ground[c] / 3.0f;
        mean += (last[8 + c] + 0.35f * last[4 + c]) / 3.0f;
    }
    if (high < 0.05f) high = 0.05f;
    if (low < 0.02f) low = 0.02f;
    low = low < 0.9f * high ? low / high : 0.9f;        /* the ground gives back less than the sky gives */
    for (c = 0; c < 3; c++) {
        /* as much light as the game has all round, more of it from above; half of its blue
           goes, as the sky's colour comes back with the reflections */
        float all = 0.5f * (mean + last[8 + c] + 0.35f * last[4 + c]);
        u.sunlight[c] = last[c] * (flight_on && !shade_on ? 0.42f + 0.58f * flight.light : 1.0f);      /* else craft_shade in gs.frag */
        u.above[c] = 1.6f * all;
        u.below[c] = (0.5f + 0.7f * low) * (0.7f * mean + 0.3f * all);
        /* the game's second light stands for what comes back from below */
        if (u.below[c] < last[8 + c] + 0.65f * last[4 + c]) u.below[c] = last[8 + c] + 0.65f * last[4 + c];
    }
    if (light_known) ps2_light_craft(&scene_light, u.sunlight, u.above, u.below);
    craft_shadow_tris = u.sun[0] * u.up[0] + u.sun[1] * u.up[1] + u.sun[2] * u.up[2] > -0.2f
                      ? ps2_craft_shadow(craft_view, tris, craft_casts, craft_place, &u) : 0;
    if (3u * craft_shadow_tris > VK_MAX_VERTS - rep_nverts) craft_shadow_tris = 0;
    for (k = 0; k < 3u * craft_shadow_tris; k++) {
        ps2_vk_vertex v = {0};
        v.x = craft_place[k].x;
        v.y = craft_place[k].y;
        v.z = craft_place[k].z;
        ((ps2_vk_vertex *)fr->vptr)[rep_nverts + k] = v;
    }
    /* the directions travel in fields only sprites use */
    zoom = 342.76f / (float)cam.fx;
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        if (craft_mark[i] < CRAFT_GLOSS || craft_mark[i] == CRAFT_WRECK) continue;
        for (k = 0; k < d->count / 3u * 3u; k++) {
            const ps2_craft_vec *n = &craft_normal[3u * first[i] + k];
            ps2_vk_vertex *v = (ps2_vk_vertex *)fr->vptr + d->first + k;
            float seen = (4500.0f - craft_view[3u * first[i] + k].z * zoom) / 2000.0f;     /* far off the game's light returns */
            seen = seen < 0.0f ? 0.0f : seen > 1.0f ? 1.0f : seen;
            v->clamp_u = snorm2(n->x, n->y);
            v->clamp_v = snorm2(n->z, seen);
        }
    }
    if (trace_frame && stat_frames == trace_frame)
        ps2_log("aircraft: sun %.2f,%.2f,%.2f above %.2f,%.2f,%.2f below %.2f,%.2f,%.2f sky %.2f,%.2f,%.2f line %.2f,%.2f,%.2f ground %.2f,%.2f,%.2f, game %.2f,%.2f,%.2f second %.2f,%.2f,%.2f, %u of %u corners have the game's direction, %.4f alike",
                u.sunlight[0], u.sunlight[1], u.sunlight[2], u.above[0], u.above[1], u.above[2], u.below[0], u.below[1], u.below[2],
                u.sky[0], u.sky[1], u.sky[2], u.skyline[0], u.skyline[1], u.skyline[2], u.ground[0], u.ground[1], u.ground[2],
                last[8], last[9], last[10], last[4], last[5], last[6], shone, 3u * tris, shone ? agree / shone : 0.0);
    memcpy((u8 *)fr->sea_ptr + offsetof(scene_uniform, craft), &u, sizeof u);
    stat_craft_tris += tris;
    stat_craft_frames++;
    craft_ready = 1;
}

/* Draws the shadow map.  Leaves no target selected. */
static int craft_shadows(VkCommandBuffer cmd, vk_frame *fr) {
    VkRenderingAttachmentInfo dep;
    VkRenderingInfo ri;
    VkViewport vp;
    VkRect2D sc;
    VkPipeline pipe;
    VkDeviceSize zero = 0;
    gs_push pc;
    if (!craft_img) {
        if (make_image(CRAFT_MAP, CRAFT_MAP, VK_FORMAT_D32_SFLOAT,
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
                       VK_IMAGE_ASPECT_DEPTH_BIT, &craft_img, &craft_mem, &craft_map_view) != 0) {
            craft_img = VK_NULL_HANDLE;
            return -1;
        }
        craft_set = alloc_set_s(craft_map_view, sampler_point);
    }
    pipe = get_pipeline(PS2_VK_TRIANGLES, 0, DEPTH_ONLY | 6u);
    if (!craft_set || !pipe) return -1;
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
    barrier(cmd, craft_img, VK_IMAGE_ASPECT_DEPTH_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    memset(&dep, 0, sizeof dep);
    dep.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    dep.imageView = craft_map_view;
    dep.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    dep.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    dep.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof ri);
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = ri.renderArea.extent.height = CRAFT_MAP;
    ri.layerCount = 1;
    ri.pDepthAttachment = &dep;
    memset(&vp, 0, sizeof vp);
    vp.width = vp.height = (float)CRAFT_MAP;
    vp.maxDepth = 1.0f;
    memset(&sc, 0, sizeof sc);
    sc.extent.width = sc.extent.height = CRAFT_MAP;
    memset(&pc, 0, sizeof pc);
    pc.inv_size[0] = pc.inv_size[1] = 2.0f;
    vkCmdBeginRendering(cmd, &ri);
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdSetLineWidth(cmd, 1.0f);
    vkCmdSetBlendConstants(cmd, (const float[4]){0});
    vkCmdPushConstants(cmd, gs_layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                       0, sizeof pc, &pc);
    vkCmdBindVertexBuffers(cmd, 0, 1, &fr->vbuf, &zero);
    vkCmdDraw(cmd, 3u * craft_shadow_tris, 1, rep_nverts, 0);
    vkCmdEndRendering(cmd);
    barrier(cmd, craft_img, VK_IMAGE_ASPECT_DEPTH_BIT,
            VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    return 0;
}

/* after a pass of our own: nothing is bound any more, and its pipelines have set the blend constants to 0 */
#define OWN_CRAFT 60.0          /* metres: no part of the player's own aircraft is farther from the camera */
static int target_frame(const vk_draw *d) {
    return d->count >= 6u && d->first < rep_nverts && (rep_verts[d->first].round_uv & PS2_VK_RUV_MARK) && d->blend == 0x144u && d->fix == PS2_VK_MARK_FIX;
}

#define FORGET_STATE() do { \
        cur_rt = cur_zrt = -1; \
        bound_pipe = VK_NULL_HANDLE; \
        bound_fix = ~0u; \
        bound_sets[0] = bound_sets[1] = VK_NULL_HANDLE; \
        bound_clut = bound_grown = VK_NULL_HANDLE; \
        have_sc = 0; \
        have_pc = 0; \
        have_sea = 0; \
        cur_fb_w = 0; \
        vb = 0; \
    } while (0)

/* How many metres ahead the farthest flame, puff or effect of the game is that is still to be drawn into this target. */
static double farthest_effect(u32 from, u32 rt) {
    double far = 0.0;
    u32 k;
    for (k = 0; k < flames; k++) far = fmax(far, flame[k].at[2] / 4.92);
    for (k = 0; k < wreck_puffs; k++) far = fmax(far, fmaxf(wreck_puff[k].a[2], wreck_puff[k].b[2]));
    for (k = from; k < rep_ndraws; k++) if (rep_draws[k].rt == rt) far = fmax(far, effect_far(&rep_draws[k]));
    return far;
}

/* What is remembered of a view from one picture to the next: that of the other one is put away. */
#define VIEW_KEEPS(of) of(game) of(game_at) of(game_reading) of(game_late) of(game_wrong) of(scene_lit) of(scene_haze) of(scene_air) \
                       of(scene_reach) of(air_known) of(light_known) of(scene_deep) of(scene_fog) of(flight) of(flame_last) \
                       of(scene_depth) of(sky_near) of(sky_deep) of(wreck_uniform) of(wreck_corners) of(wreck_first) of(wreck_draws) \
                       of(wreck_puffs) of(wreck_done)
#define VIEW_PLACE(v) { &v, sizeof v },
#define VIEW_ROOM(v) + sizeof v
static void view_turn(u32 to) {
    static const struct { void *at; size_t size; } kept[] = { VIEW_KEEPS(VIEW_PLACE) };
    static u8 other[0u VIEW_KEEPS(VIEW_ROOM)];
    static int begun;
    u8 *o = other;
    u32 i;
    size_t k;
    if (to == scene_view) return;
    for (i = 0; i < sizeof kept / sizeof *kept; o += kept[i++].size) {
        u8 *at = kept[i].at;
        for (k = 0; k < kept[i].size; k++) {
            const u8 was = at[k];
            if (begun) at[k] = o[k];        /* the first time both begin with the same */
            o[k] = was;
        }
    }
    begun = 1;
    scene_view = to;
    wreck_corner = wreck_corners_of[to];
    wreck_puff = wreck_puffs_of[to];
}

/* Where the second player's half begins in the list, or 0 if there is none. */
static u32 view_second(void) {
    u32 i, from_x, to_x, left = 0;
    if (!ps2_cfg.scene_lighting || !light_ok || !ps2_ram) return 0;
    for (i = 0; i < rep_ndraws; i++) {
        const vk_draw *d = &rep_draws[i];
        if (d->fb_w < 480u) continue;
        light_columns(d, &from_x, &to_x);
        if (to_x - from_x == d->fb_w || !(scene_sky_draw(d) || sea_ground(d) || light_kind(d) == LIGHT_SOLID)) continue;
        if (!from_x) { left = 1; continue; }
        if (!left) return 0;
        view_from = from_x;
        view_wide = d->fb_w;
        return i;
    }
    return 0;
}

/* Which of the picture's models belong to a view.  second: where the right half began when the picture was recorded, 0: there is
   only one.  Those of the other half were seen by another camera: with this one they would be somewhere else, now and
   then right where another aircraft is. */
static void view_models(u32 second) {
    static u32 at, all, of;
    u32 i;
    if (!rep_models) return;
    if (of != rep_number) {
        of = rep_number;
        at = all = rep_models->models;
        for (i = 0; second && i < rep_models->strips; i++) if (rep_models->strip[i].draw > second) { at = rep_models->strip[i].model; break; }
    }
    rep_models->from = scene_view ? at : 0u;
    rep_models->models = scene_view ? all : at;
    rep_models->aside = (float)(view_middle(view_wide) - 0.5 * view_wide);
}

/* ---- where no tree grows ----
   ground.glsl plants trees where the game's picture of the ground shows some.  Where a vehicle or a building stands there must be none: they would
   come out of its roof, and a target would be lost among them.  One bit for each square of 8 metres says that it is taken: by all that is drawn and
   stands on the ground, and with more room by what the game can shoot at.  It stays so while the camera is near, as what is behind it is not drawn. */
static u32 taken[2][TAKEN_SIDE][TAKEN_SIDE / 32];               /* of each view */
static struct { s32 at[2]; u32 map; int known; } taken_from[2]; /* the square of its camera */

static void taken_here(double east, double north, double reach) {
    const s32 x0 = (s32)floor((east - reach) / TAKEN_WIDE), x1 = (s32)floor((east + reach) / TAKEN_WIDE);
    const s32 y0 = (s32)floor((north - reach) / TAKEN_WIDE), y1 = (s32)floor((north + reach) / TAKEN_WIDE);
    s32 x, y;
    for (y = y0; y <= y1; y++) for (x = x0; x <= x1; x++) {
        const s32 a = x - taken_from[scene_view].at[0], b = y - taken_from[scene_view].at[1];
        if (a >= -TAKEN_SIDE / 2 && a < TAKEN_SIDE / 2 && b >= -TAKEN_SIDE / 2 && b < TAKEN_SIDE / 2) {
            taken[scene_view][y & (TAKEN_SIDE - 1)][(x & (TAKEN_SIDE - 1)) >> 5] |= 1u << (x & 31);
            taken_some[scene_view] = 1;
        }
    }
}

/* What comes into reach on one side takes the squares of what has gone on the other. */
static void taken_follow(void) {
    const s32 to[2] = { (s32)floor(scene_cam.at[0] / TAKEN_WIDE), (s32)floor(scene_cam.at[1] / TAKEN_WIDE) };
    const u32 map = ps2_ram ? ps2_ram[GAME_MAP] : 0u;
    s32 *at = taken_from[scene_view].at, k, i;
    if (!taken_from[scene_view].known || taken_from[scene_view].map != map || labs((long)to[0] - at[0]) >= TAKEN_SIDE || labs((long)to[1] - at[1]) >= TAKEN_SIDE) {
        memset(taken[scene_view], 0, sizeof taken[scene_view]);
        taken_some[scene_view] = 0;
        taken_from[scene_view].known = 1;
        taken_from[scene_view].map = map;
    } else {
        for (k = at[0]; k < to[0]; k++) for (i = 0; i < TAKEN_SIDE; i++) taken[scene_view][i][((k + TAKEN_SIDE / 2) & (TAKEN_SIDE - 1)) >> 5] &= ~(1u << (k & 31));
        for (k = at[0]; k > to[0]; k--) for (i = 0; i < TAKEN_SIDE; i++) taken[scene_view][i][((k - 1 - TAKEN_SIDE / 2) & (TAKEN_SIDE - 1)) >> 5] &= ~(1u << ((k - 1) & 31));
        for (k = at[1]; k < to[1]; k++) memset(taken[scene_view][(k + TAKEN_SIDE / 2) & (TAKEN_SIDE - 1)], 0, sizeof taken[0][0]);
        for (k = at[1]; k > to[1]; k--) memset(taken[scene_view][(k - 1 - TAKEN_SIDE / 2) & (TAKEN_SIDE - 1)], 0, sizeof taken[0][0]);
    }
    at[0] = to[0];
    at[1] = to[1];
}

/* A corner in the world, metres east, north and up.  Returns 0 if it has no place there. */
static int corner_at(const ps2_vk_vertex *v, double at[3]) {
    const double q = nearness(v->z), ahead = 1.0 / (4.92 * q);
    u32 k;
    if (!(v->q > 0.0f) || !(q > 0.0)) return 0;
    for (k = 0; k < 3u; k++) at[k] = scene_cam.at[k] + ahead * (scene_cam.ahead[k] + (v->x - scene_cam.cx) / scene_cam.fx * scene_cam.right[k] + (v->y - scene_cam.cy) / scene_cam.fy * scene_cam.down[k]);
    return 1;
}

static void taken_prepare(vk_frame *fr) {
    static double placed[256][3];
    static u32 turns[2];
    const double reach = TAKEN_WIDE * TAKEN_SIDE / 2;
    ps2_land_spot on;
    u32 i, j, k, n, turn;
    if (!trees_here || !land_on || !trees_pipe || !scene_cam.ok || !fr->sea_set) return;
    taken_follow();
    turn = turns[scene_view]++;         /* not rep_number: often every second picture has no scene, and some would never have their turn */
    for (i = (turn + turn / 4u) % 4u; i < rep_ndraws; i += 4u) {        /* a quarter of them with each picture will do, and not the same one in every second */
        const vk_draw *d = &rep_draws[i];
        double at[3][3], low = 1e30, floor_ = 0.0, middle[2] = { 0.0, 0.0 };
        if (d->topology != PS2_VK_TRIANGLES || light_kind(d) != LIGHT_SOLID || wreck_draw(i) || (craft_ready && craft_mark[i] == CRAFT_SKIP) || sea_ground(d) || scene_sky_draw(d)) continue;
        for (j = 0, n = 0; j < d->count; j++) {
            if (nearness(rep_verts[d->first + j].z) > 1.0 / (4.92 * 8.0)) break;        /* part of the camera's own aircraft */
            if (!corner_at(&rep_verts[d->first + j], at[0])) continue;
            if (at[0][2] < low) { low = at[0][2]; middle[0] = at[0][0]; middle[1] = at[0][1]; }
            n++;
        }
        if (j < d->count || !n || fabs(middle[0] - scene_cam.at[0]) > 2.0 * reach || fabs(middle[1] - scene_cam.at[1]) > 2.0 * reach) continue;
        floor_ = ps2_ram && ps2_land_at(ps2_ram, middle[0], middle[1], &on) ? on.high : low;
        if (low > floor_ + 6.0) continue;       /* it flies */
        for (j = 0; j + 2u < d->count; j += 3u) {
            double wide = 0.0;
            u32 a, b, parts;
            for (k = 0; k < 3u && corner_at(&rep_verts[d->first + j + k], at[k]); k++) {}
            if (k < 3u || fmin(at[0][2], fmin(at[1][2], at[2][2])) > floor_ + 14.0) continue;    /* a wire, or a mast */
            for (k = 0; k < 3u; k++) wide = fmax(wide, fmax(fabs(at[k][0] - at[(k + 1u) % 3u][0]), fabs(at[k][1] - at[(k + 1u) % 3u][1])));
            parts = wide < TAKEN_WIDE ? 1u : wide < 24.0 * TAKEN_WIDE ? 1u + (u32)(wide / TAKEN_WIDE) : 24u;
            for (a = 0; a <= parts; a++) for (b = 0; a + b <= parts; b++) {
                const double x = (double)a / parts, y = (double)b / parts, z = 1.0 - x - y;
                /* a tree may stand 4 metres nearer than the squares say: `felled`.  And a building has a yard: what stands before its door has to get out */
                taken_here(x * at[0][0] + y * at[1][0] + z * at[2][0], x * at[0][1] + y * at[1][1] + z * at[2][1], wide > 12.0 ? 18.0 : 8.0);
            }
        }
    }
    if (turn % 8u == 0u) for (i = 0, n = ps2_wreck_placed(ps2_ram, placed, 256u); i < n; i++) {
        if (fabs(placed[i][0] - scene_cam.at[0]) > reach || fabs(placed[i][1] - scene_cam.at[1]) > reach) continue;
        if (ps2_land_at(ps2_ram, placed[i][0], placed[i][1], &on) && placed[i][2] < on.high + 10.0) taken_here(placed[i][0], placed[i][1], 18.0);
    }
    memcpy((u8 *)fr->sea_ptr + offsetof(scene_uniform, taken), taken[scene_view], sizeof taken[0]);
}

static void render_view(VkCommandBuffer cmd, vk_frame *fr);
static void render_list(VkCommandBuffer cmd, vk_frame *fr) {
    size_t vbytes = (size_t)rep_nverts * sizeof(ps2_vk_vertex);
    if (rep_nverts) {
        memcpy(fr->vptr, rep_verts, vbytes);
        if (rt_scale > 1u) {
            snap_sprite_rows((ps2_vk_vertex *)fr->vptr);
            edges_repeat = cover_first_half((ps2_vk_vertex *)fr->vptr);
            join_film((ps2_vk_vertex *)fr->vptr);
        }
    }
    fr->soff = 0;

    {   u32 lim = want_draw_limit();
        if (lim) {
            u32 keep = 0;
            while (keep < rep_ndraws && rep_draws[keep].seq < lim) keep++;
            rep_ndraws = keep;
        }
    }
    reserve_texture_staging(fr);
    if (!close_there && ps2_cfg.scene_lighting && light_ok) close_make();
    if (close_there == 1) close_draw(cmd);
    {   /* debugging: PS2_TRACE_AT_FIELD=N traces the first frame from field N */
        static u64 at[16];
        static int nat = -1, next;
        if (nat < 0) {
            const char *e = getenv("PS2_TRACE_AT_FIELD");
            nat = 0;
            while (e && *e && nat < 16) {
                char *end;
                at[nat++] = strtoull(e, &end, 0);
                e = *end ? end + 1 : end;
            }
        }
        if (next < nat && ps2_kernel_vblank_count() >= at[next]) {
            trace_frame = stat_frames;
            ps2_log("vk: tracing the draws of frame %llu (field %llu)",
                    (unsigned long long)stat_frames,
                    (unsigned long long)ps2_kernel_vblank_count());
            next++;
        }
    }
    {   const u32 second = view_second();
        view_split = second != 0;
        view_turn(0);
        view_before = view_after = view_first = 0;
        if (second) {
            vk_frame *right = &right_half[fr - frames];
            view_to = view_from;
            view_from = 0;
            view_models(second);
            view_after = rep_ndraws - second;
            rep_ndraws = second;
            render_view(cmd, fr);                               /* wrecks may add some draws, at the end of all corners theirs */
            memcpy(right, fr, offsetof(vk_frame, sea_buf));     /* all but the blocks */
            view_turn(1);
            view_from = view_to;
            view_to = view_wide;
            view_models(second);
            view_first = second;
            view_before = rep_ndraws;
            rep_draws += view_before;
            rep_ndraws = view_after;
            view_after = 0;
            {   const u32 corners = rep_nverts, theirs = corners + 3u * craft_shadow_tris;
                rep_nverts = theirs;                            /* the shadows of the left view's aircraft are drawn from there */
                render_view(cmd, right);
                if (rep_nverts == theirs) rep_nverts = corners;
            }
            fr->soff = right->soff;
            rep_draws -= view_before;
            rep_ndraws += view_before;
        } else {
            view_models(0);
            render_view(cmd, fr);
        }
    }
    stat_verts += rep_nverts;
}

/* One view: the whole list, or a player's half of it. */
static void render_view(VkCommandBuffer cmd, vk_frame *fr) {
    VkViewport vp;
    u32 i;
    u32 cur_fb_w = 0;
    int cur_rt = -1, cur_zrt = -1;
    int clip_open = 0;
    /* the scene being drawn, its solid draws so far, and the last of them */
    u32 light_rt = RT_SLOTS, light_solid = 0, light_last = 0;
    /* split screen: where the second view begins, once the first is lit; and where this scene does */
    u32 light_half = view_split ? view_from : 0u, light_from = light_half;
    VkPipeline bound_pipe = VK_NULL_HANDLE;
    VkDescriptorSet bound_sets[2] = {VK_NULL_HANDLE, VK_NULL_HANDLE};
    VkDescriptorSet bound_clut = VK_NULL_HANDLE, bound_grown = VK_NULL_HANDLE;
    int trees_step = 0;         /* those close by are still to be drawn */
    VkRect2D bound_sc = {{0, 0}, {0, 0}};
    gs_push bound_pc;
    int have_sc = 0, have_pc = 0, have_sea = 0, far_sea = 0;
    int effects_step = 0;   /* 1: this scene's smoke and fire are redrawn, 2: its depth is copied */
    u32 deep_rt = ~0u;      /* the target of whose depth there is a copy for the frames around enemies */
    int cloud_step = 0;     /* 1: the clouds of this scene are still to be drawn, 2: they are drawn */
    int meteors = 0;        /* 1: there are some in the sky of this scene, and it is kept without them */
    int smoke_step = 0;     /* 1: the smoke of wrecks is still to be drawn */
    u32 bound_fix = ~0u;
    int vb = 0;
    float line_w = (float)rt_scale, point_sz = (float)rt_scale;
    if (line_w > max_line_width) line_w = max_line_width;
    if (point_sz > max_point_size) point_sz = max_point_size;

    sea_prepare(fr);
    cloud_prepare(fr);
    woods_follow();
    daylight_prepare(fr);
    wreck_prepare(fr);
    wreck_foam(fr);
    smoke_step = wreck_puffs != 0;
    flame_prepare(fr);
    scene_seat = ps2_cfg.scene_lighting && light_ok && seat_view();
    scene_glass = scene_seat || craft_ahead;
    flight_prepare(fr);
    craft_prepare(fr);
    flight_shade(fr);
    taken_prepare(fr);
    tree_tiles = 0;
    for (i = 0; i < rep_ndraws; i++) {
        u16 ti = rep_draws[i].tex;
        if (ti != 0xFFFF && ti < ntextures) {
            vk_texture *t = &textures[ti];
            if (t->rgba && t->uploaded_gen != (int)t->generation)
                upload_texture(cmd, fr, t);
        }
        if (ti < ntextures && land_on && sea_ready && (rep_draws[i].frag_flags >> 16 & 1u) && sea_ground(&rep_draws[i])) grown_make(cmd, fr, &rep_draws[i]);
        if (rep_draws[i].clut_tex && rep_draws[i].clut_tex <= ntextures) {
            vk_texture *t = &textures[rep_draws[i].clut_tex - 1];
            if (t->rgba && t->uploaded_gen != (int)t->generation)
                upload_texture(cmd, fr, t);
        }
        if (rep_draws[i].rt < RT_SLOTS) create_target(&rts[rep_draws[i].rt]);
        if (rep_draws[i].zrt < RT_SLOTS) create_target(&rts[rep_draws[i].zrt]);
        if (rep_draws[i].tex_rt && rep_draws[i].tex_rt <= RT_SLOTS)
            create_target(&rts[rep_draws[i].tex_rt - 1]);
    }

    woods_make(cmd, fr);
    if (craft_ready && craft_shadow_tris && craft_shadows(cmd, fr) != 0) craft_ready = 0;
    maps_upload(cmd);
    if (land_on && land_new) land_upload(cmd);
    select_target(cmd, &rts[0], &rts[0]);
    cur_rt = 0;
    cur_zrt = 0;

    vb = 0;

    for (i = 0; i < rep_ndraws; i++) {
        vk_draw *d = &rep_draws[i];
        VkPipeline pipe;
        {   /* debugging: PS2_SKIP_DRAWS=3,17,... drops those draws of every frame */
            static int nskip = -1;
            static u32 skip[32];
            if (nskip < 0) {
                const char *e = getenv("PS2_SKIP_DRAWS");
                nskip = 0;
                while (e && *e && nskip < 32) {
                    char *end;
                    skip[nskip++] = (u32)strtoul(e, &end, 0);
                    e = *end ? end + 1 : end;
                }
            }
            int k, drop = 0;
            for (k = 0; k < nskip; k++) if (skip[k] == i) drop = 1;
            if (drop) continue;
        }
        {   /* debugging: PS2_SKIP_KEY=blend[:flags[:texrt]] (hex, -1 = any) drops
               matching draws */
            static int have = -1;
            static long sb = -1, sf = -1, st = -1;
            if (have < 0) {
                const char *e = getenv("PS2_SKIP_KEY");
                have = e && *e;
                if (have) {
                    char *end;
                    sb = strtol(e, &end, 16);
                    if (*end == ':') sf = strtol(end + 1, &end, 16);
                    if (*end == ':') st = strtol(end + 1, &end, 16);
                }
            }
            if (have && (sb < 0 || (u32)sb == d->blend)
                && (sf < 0 || (u32)sf == d->frag_flags)
                && (st < 0 || (u32)st == d->tex_rt)) continue;
        }
        if (shade_on && sea_shadow(d)) continue;        /* sea.glsl has its own */
        if (sea_ready && (sea_sparkle(d) || sea_sun(d) || ((land_on || sea_far) && sea_curtain(d)))) continue;
        if (cloud_step == 2 && cloud_card(d)) continue;
        if (craft_ready && craft_mark[i] == CRAFT_SKIP) continue;
        if (effect_sun[3] > 0.0f && hot_air(d)) continue;
        if (flight_on && !scene_snow && (falling_flakes(d) || falling_rain(d))) continue;       /* rain.glsl has its own */
        VkDescriptorSet set = blank_set;
        VkRect2D sc;
        gs_push pc;
        float fixa = (float)d->fix / 128.0f;
        float bc[4];
        u32 zrt = d->zrt < RT_SLOTS && rts[d->zrt].created ? d->zrt : d->rt;
        u32 dkey = d->depth;
        int want_clip = ((dkey >> 9) & 1u) && colclip_ok && !d->tex_self && !d->date;

        if (clip_open && (!want_clip || (int)d->rt != cur_rt || (int)zrt != cur_zrt)) {
            colclip_resolve(cmd, &rts[cur_rt], &rts[cur_zrt]);
            clip_open = 0;
            bound_pipe = VK_NULL_HANDLE;
            bound_sets[0] = bound_sets[1] = VK_NULL_HANDLE;
            bound_clut = VK_NULL_HANDLE;
            have_sc = 0;
            have_pc = 0;
            have_sea = 0;
            bound_fix = ~0u;
            cur_fb_w = 0;
            vb = 0;
        }
        u32 effect = EFFECT_NONE;
        int past = 0;   /* it is seen through the clouds, which are in the picture already */
        if (ps2_cfg.scene_lighting && light_ok) {
            int kind = light_kind(d);
            /* the light comes before the glass, whose tint is not part of the haze */
            if (scene_seat && kind != LIGHT_NEW && d->rt == light_rt && light_solid && seat_glass(d)) kind = LIGHT_HUD;
            /* split screen: the second player's view follows the first without a clear of its own */
            u32 second = (kind == LIGHT_SOLID || scene_sky_seen(d)) && light_rt == RT_SLOTS && d->scissor[0] >= (s32)light_half ? light_half : 0u;
            if (second) kind = LIGHT_NEW;
            if (kind == LIGHT_NEW || (scene_sky_seen(d) && !(light_rt == d->rt && light_solid))) {
                light_rt = d->rt;
                light_solid = 0;
                light_last = i;
                light_from = second;
                light_half = 0;
                far_sea = sea_ready && (!scene_sky || second || scene_sky_seen(d));     /* after the sky, if there is one */
                effects_step = effect_sun[3] > 0.0f;
                cloud_step = !cloud_ready ? 0 : cloud_seen ? 1 : 2;
                cloud_cover = VK_NULL_HANDLE;
                scene_shaded = scene_smoked = way_there = meteors = 0;
                tree_tiles = 0;
                trees_step = trees_pipe && trees_here;
            }
            else if (cloud_step == 1 && !light_solid && !meteors && d->rt == light_rt && d->blend == 0x148u && (d->depth & 0xFFu) == 0x1Bu) {
                meteors = rts[d->rt].created && sky_keep(cmd, &rts[d->rt]) == 0 ? 1 : -1;
                FORGET_STATE();
            }
            else if (kind == LIGHT_SOLID && d->rt == light_rt) {
                if (!light_solid++ && effects_step == 2) effects_step = 1;      /* what came before it is in the sky, like meteors */
                light_last = i;
            }
            /* the game draws its cards before smoke and fire; where it has faded the last of them, the smoke says when */
            if (cloud_step == 1 && d->rt == light_rt && !clip_open
                && (kind == LIGHT_HUD || cloud_card(d) || (!cloud_cards && light_solid && effect_kind(d) != EFFECT_NONE))) {
                cloud_step = 0;
                if (!scene_shaded && rts[d->rt].created && rts[zrt].created) {
                    contact_scene(cmd, &rts[d->rt], &rts[zrt], d->fb_w, (u32)(d->scissor[3] + 1), light_from, fr->sea_set);
                    tree_tops(cmd, fr, &rts[d->rt], &rts[zrt], d->fb_w, (u32)(d->scissor[3] + 1), 0);
                    FORGET_STATE();
                }
                if (rts[d->rt].created && rts[zrt].created
                    && cloud_scene(cmd, &rts[d->rt], &rts[zrt], d->fb_w,
                                   (u32)(d->scissor[3] + 1), meteors > 0, fr->cloud_set) == 0) {
                    cloud_step = 2;
                    cloud_far = farthest_effect(i, d->rt);
                    way_there = 0;
                    FORGET_STATE();
                }
                if (cloud_step == 2 && cloud_card(d)) continue;
            }
            past = cloud_cover && d->rt == light_rt && !clip_open && effect_far(d) > cloud_near;
            if (past && !way_there) {
                past = way_scene(cmd, fr, d->fb_w, (u32)(d->scissor[3] + 1)) == 0;
                FORGET_STATE();
            }
            effect = effects_step && d->rt == light_rt && !clip_open ? effect_kind(d) : EFFECT_NONE;
            if (effect && effects_step == 1 && rts[zrt].created) {
                if (!scene_shaded && light_solid && rts[d->rt].created) {
                    contact_scene(cmd, &rts[d->rt], &rts[zrt], d->fb_w, (u32)(d->scissor[3] + 1), light_from, fr->sea_set);
                    tree_tops(cmd, fr, &rts[d->rt], &rts[zrt], d->fb_w, (u32)(d->scissor[3] + 1), 0);
                    FORGET_STATE();
                }
                if (effects_scene(cmd, fr, &rts[zrt], d->fb_w, (u32)(d->scissor[3] + 1)) == 0) {
                    effects_step = 2;
                    FORGET_STATE();
                } else effects_step = 0;
            }
            if (effects_step != 2) effect = EFFECT_NONE;
            if (smoke_step && d->rt == light_rt && !clip_open && ((effect && light_solid) || kind == LIGHT_HUD) && rts[d->rt].created && rts[zrt].created) {
                smoke_step = 0;
                wreck_smoke(cmd, fr, d, &rts[d->rt], &rts[zrt], effects_step == 2);
                FORGET_STATE();
            }
            if (flame_alone && d->rt == light_rt && !clip_open && ((effect && light_solid) || kind == LIGHT_HUD) && rts[d->rt].created && rts[zrt].created) {
                flame_alone = 0;
                flames_alone(cmd, fr, d, &rts[d->rt], &rts[zrt], effects_step == 2);
                FORGET_STATE();
            }
            if (kind == LIGHT_HUD && d->rt == light_rt && !clip_open) {
                u32 from_x, to_x;
                if (rts[d->rt].created && rts[zrt].created && tree_tops(cmd, fr, &rts[d->rt], &rts[zrt], d->fb_w, (u32)(d->scissor[3] + 1), 0)) FORGET_STATE();
                scene_lit = light_solid >= 20u || (scene_lit && scene_sky);     /* also with only sky in view */
                light_columns(d, &from_x, &to_x);
                if (scene_lit && rts[d->rt].created && rts[zrt].created
                    && light_scene(cmd, &rts[d->rt], &rts[zrt], d->fb_w,
                                   (u32)(d->scissor[3] + 1), from_x, to_x, fr->sea_set) == 0) {
                    FORGET_STATE();
                }
                light_rt = RT_SLOTS;    /* once a scene */
                light_half = to_x < d->fb_w ? to_x : 0u;
            }
        }
        /* The frame around an enemy (enemy_mark() in ps2_gs.c) lies over the player's own aircraft and its cockpit, but not over a
           mountain.  The depth test cannot tell these apart, so gs.frag does it. */
        int framed = target_frame(d) && zscene_pipe && fr->sea_set && ps2_cfg.scene_lighting && light_ok && !clip_open && (d->depth & 3u) != 1u && rts[zrt].created;
        if (framed && deep_rt != zrt) {
            if (depth_keep(cmd, fr, &rts[zrt], d->fb_w, (u32)(d->scissor[3] + 1)) == 0) deep_rt = zrt;
            else framed = 0;
            FORGET_STATE();
        }
        if (framed) dkey = (dkey & ~3u) | 1u;
        else if (d->depth >> 2 & 1u) deep_rt = ~0u;     /* the depth changes */
        if (trees_step && land_on && sea_ready && d->rt == light_rt && !clip_open && (d->frag_flags >> 16 & 1u) && rts[d->rt].created && rts[zrt].created && sea_ground(d)) {
            trees_step = 0;
            if (trees_first(cmd, fr, i, &rts[d->rt], &rts[zrt])) FORGET_STATE();
        }
        if (d->rt < RT_SLOTS && rts[d->rt].created
            && ((int)d->rt != cur_rt || (int)zrt != cur_zrt)) {
            select_target(cmd, &rts[d->rt], &rts[zrt]);
            cur_rt = (int)d->rt;
            cur_zrt = (int)zrt;
            cur_fb_w = 0;
            vb = 0;
        }
        if (want_clip && !clip_open && (int)d->rt == cur_rt
            && colclip_begin(cmd, &rts[cur_rt], &rts[cur_zrt]) == 0) {
            clip_open = 1;
            cur_fb_w = 0;
            have_sc = 0;
            bound_fix = ~0u;
            vb = 0;
        }
        if (!clip_open) dkey &= ~(1u << 9);
        /* the game's fog is replaced; what would end in it thins out before that */
        int hazy = land_on && (d->frag_flags >> 16 & 1u) && d->rt == light_rt;
        int thin = hazy && !(d->blend & 0x100u) && land_edge(d);
        const VkDescriptorSet grown = hazy && sea_ready && d->tex < ntextures && textures[d->tex].grown_of && sea_ground(d) ? textures[d->tex].grown_set : VK_NULL_HANDLE;
        /* the captions of a replay are only light, which is lost on a cloud or a fire: they get a dark edge
           (those of the hangar, whose picture is 640 wide, lie on black), and so do the names beside enemies */
        const int caption = d->blend == 0x148u && d->tex != 0xFFFF && d->fb_w < 640u && ps2_cfg.scene_lighting && light_ok
            && (d->fix == PS2_VK_LABEL_FIX || (rep_verts[d->first].z <= 0.0f && light_kind(d) == LIGHT_HUD));
        u32 what = effect ? effect : framed ? TARGET_FRAME : caption ? CAPTION : rt_scale > 1u && film_joined[i] ? FILM_STRIP : wreck_draw(i) ? CRAFT_WRECK : craft_ready && craft_mark[i] ? craft_mark[i] : sea_ready && sea_ground(d);
        if (!what && (d->clut_rt || (sea_ready && scene_sky_draw(d))) && ps2_cfg.scene_lighting && light_ok) what = SKY_GRAIN;
        /* what stands on the ground, or sails: wall.glsl has more of it to show than its picture */
        const int walls = hazy && (!what || what == CRAFT_GLOSS || what == CRAFT_PLAIN) && d->topology == PS2_VK_TRIANGLES && !d->clut_rt && light_kind(d) == LIGHT_SOLID;
        const float built = hazy && what == GROUND && gs_town_fs ? built_under(d) : 0.0f;
        const int town = fabsf(built) >= 1.0f + PS2_LAND_HOUSES && comes_near(d, houses_end(built));
        pipe = get_pipeline(d->topology, (thin ? 0x144u : caption ? 0x109u : d->blend) | what << KIND_AT | (hazy ? IN_HAZE : 0u) | (past ? PAST_CLOUDS : 0u) | (walls ? HAS_WALLS : 0u) | (town ? HAS_HOUSES : 0u), dkey);
        if (!pipe) continue;
        {
            VkDescriptorSet rset = 0;
            if (d->tex_self && d->rt < RT_SLOTS && (int)d->rt == cur_rt
                && d->tex_rt == (u16)(d->rt + 1u) && !d->tex_depth) {
                if (i > 0 && (rep_draws[i - 1].frag_flags != d->frag_flags
                    || rep_draws[i - 1].blend != d->blend
                    || rep_draws[i - 1].wrap != d->wrap))
                    rts[d->rt].snap_valid = 0;
                int fresh = !rts[d->rt].snap_valid;
                rset = target_snapshot(cmd, &rts[d->rt]);
                if (rset) stat_selfreads++;
                if (fresh && rset) {
                    cur_fb_w = 0;
                    vb = 0;
                }
            } else if (d->tex_rt && d->tex_rt <= RT_SLOTS) {
                vk_target *src = &rts[d->tex_rt - 1];
                VkImageLayout rl = d->tex_depth ? src->dlayout : src->layout;
                if (rl == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                    rset = d->tex_depth ? src->dset : src->set;
            }
            if (d->rt < RT_SLOTS) {
                vk_target *inv = &rts[d->rt];
                if (!d->tex_self) inv->snap_valid = 0;
                if (d->scissor[0] < inv->sdx0) inv->sdx0 = d->scissor[0];
                if (d->scissor[2] < inv->sdy0) inv->sdy0 = d->scissor[2];
                if (d->scissor[1] + 1 > inv->sdx1) inv->sdx1 = d->scissor[1] + 1;
                if (d->scissor[3] + 1 > inv->sdy1) inv->sdy1 = d->scissor[3] + 1;
            }
            if (rset) set = rset;
            else if (d->tex != 0xFFFF && d->tex < ntextures
                     && textures[d->tex].set)
                set = textures[d->tex].set;
        }

        if (!cur_fb_w) {
            cur_fb_w = 1;
            vp.x = 0.0f;
            vp.y = 0.0f;
            vp.width = (float)(rt_w * rt_scale);
            vp.height = (float)(rt_h * rt_scale);
            vp.minDepth = 0.0f;
            vp.maxDepth = 1.0f;
            vkCmdSetViewport(cmd, 0, 1, &vp);
        }

        {
            s32 x0 = d->scissor[0] < 0 ? 0 : d->scissor[0];
            s32 y0 = d->scissor[2] < 0 ? 0 : d->scissor[2];
            s32 x1 = d->scissor[1] + 1, y1 = d->scissor[3] + 1;
            if (x0 > (s32)rt_w - 1) x0 = (s32)rt_w - 1;
            if (y0 > (s32)rt_h - 1) y0 = (s32)rt_h - 1;
            if (x1 > (s32)rt_w) x1 = (s32)rt_w;
            if (y1 > (s32)rt_h) y1 = (s32)rt_h;
            if (x1 <= x0) x1 = x0 + 1;
            if (y1 <= y0) y1 = y0 + 1;
            sc.offset.x = x0 * (s32)rt_scale;
            sc.offset.y = y0 * (s32)rt_scale;
            sc.extent.width  = (u32)(x1 - x0) * rt_scale;
            sc.extent.height = (u32)(y1 - y0) * rt_scale;
        }
        if (!have_sc || memcmp(&sc, &bound_sc, sizeof sc)) {
            vkCmdSetScissor(cmd, 0, 1, &sc);
            bound_sc = sc; have_sc = 1;
        }

        bc[0] = bc[1] = bc[2] = bc[3] = fixa;
        if (bound_fix != d->fix) {
            vkCmdSetBlendConstants(cmd, bc);
            bound_fix = d->fix;
        }

        if (bound_pipe != pipe) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
            vkCmdSetLineWidth(cmd, line_w);
            bound_pipe = pipe;
        }
        {   VkDescriptorSet dset = set;
            if (d->date && d->rt < RT_SLOTS && rts[d->rt].created) {
                VkDescriptorSet snap = target_snapshot(cmd, &rts[d->rt]);
                if (snap) dset = snap;
                cur_fb_w = 0;
                vb = 0;
            }
            if (effect || framed) dset = zscene_set;
            else if (craft_ready && (craft_mark[i] || wreck_draw(i)) && craft_shadow_tris) dset = craft_set;
            {   VkDescriptorSet sets[2];
                sets[0] = set; sets[1] = dset;
                if (bound_sets[0] != sets[0] || bound_sets[1] != sets[1]) {
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                            gs_layout, 0, 2, sets, 0, NULL);
                    bound_sets[0] = sets[0]; bound_sets[1] = sets[1];
                }
            }
            {   VkDescriptorSet cset = blank_set;
                if (d->clut_rt && d->clut_rt <= RT_SLOTS
                    && rts[d->clut_rt - 1].created
                    && rts[d->clut_rt - 1].layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
                    cset = rts[d->clut_rt - 1].set;
                else if (d->clut_tex && d->clut_tex <= ntextures
                         && textures[d->clut_tex - 1].set)
                    cset = textures[d->clut_tex - 1].set;
                else if (past) cset = way_set;
                if (bound_clut != cset) {
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                            gs_layout, 3, 1, &cset, 0, NULL);
                    bound_clut = cset;
                }
            }
            if (bound_grown != (grown ? grown : blank_set)) {
                bound_grown = grown ? grown : blank_set;
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gs_layout, 5, 1, &bound_grown, 0, NULL);
            }
        }

        if (!have_sea) {
            VkDescriptorSet over = cloud_cover ? cloud_cover : blank_set;
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    gs_layout, 2, 1, &fr->sea_set, 0, NULL);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    gs_layout, 4, 1, &over, 0, NULL);
            have_sea = 1;
        }

        memset(&pc, 0, sizeof(pc));
        pc.scale = (float)rt_scale;
        pc.point_size = point_sz;
        pc.inv_size[0] = 2.0f / (float)rt_w;
        pc.inv_size[1] = 2.0f / (float)rt_h;
        pc.tex_size[0] = d->tex_w > 0.0f ? d->tex_w : 1.0f;
        pc.tex_size[1] = d->tex_h > 0.0f ? d->tex_h : 1.0f;
        if (d->tex_rt) {
            pc.img_size[0] = (float)rt_w;
            pc.img_size[1] = (float)rt_h;
        } else if (d->tex != 0xFFFF && d->tex < ntextures) {
            pc.img_size[0] = (float)textures[d->tex].w;
            pc.img_size[1] = (float)textures[d->tex].h;
        } else {
            pc.img_size[0] = pc.img_size[1] = 1.0f;
        }
        pc.tex_scale = d->tex_rt ? (float)rt_scale : 1.0f;
        pc.clut_xy = d->clut_xy;
        pc.mip = d->mip;
        pc.flags[0] = d->frag_flags;
        pc.flags[1] = ((d->tex != 0xFFFF || d->tex_rt) ? 1u : 0u)
                    | (d->clut_tex && d->tex_rt ? 2u : 0u);
        if (!d->tex_rt && d->tex < ntextures)
            pc.flags[1] |= textures[d->tex].hd_scale << 2;
        if ((d->mip & (1u << 21)) && d->clut_tex && d->clut_tex <= ntextures)
            pc.flags[1] |= textures[d->clut_tex - 1u].hd_scale << 6;
        pc.flags[2] = d->wrap;
        pc.flags[3] = debug_solid | (thin ? 8u : 0u) | (past ? (d->blend == 0x144u ? 16u : 32u) | drawn_nearer(d) << 6 : 0u);
        pc.clamp_uv[0] = d->minu;
        pc.clamp_uv[1] = d->maxu;
        pc.clamp_uv[2] = d->minv;
        pc.clamp_uv[3] = d->maxv;
        pc.fogcol[0] = (float)((d->fogcol >> 0) & 0xFF) / 255.0f;
        pc.fogcol[1] = (float)((d->fogcol >> 8) & 0xFF) / 255.0f;
        pc.fogcol[2] = (float)((d->fogcol >> 16) & 0xFF) / 255.0f;
        pc.fogcol[3] = 1.0f;
        if (effect) memcpy(pc.fogcol, effect_sun, sizeof pc.fogcol);      /* they have no fog */
        else if (framed) pc.fogcol[0] = (float)(scene_depth[0] / (OWN_CRAFT * 4.92) - scene_depth[1]);
        else if (caption) {         /* how dark its edge is; and whether that is soft, as around a target */
            pc.fogcol[0] = d->fix == PS2_VK_LABEL_FIX ? 0.5f : 0.6f;
            pc.fogcol[1] = d->fix == PS2_VK_LABEL_FIX;
        }
        else if (hazy && what == 1u && d->wrap != 10u) tile_part(d, pc.clamp_uv);     /* the GS itself does not look at it then */
        else if ((what == CRAFT_GLOSS || what == CRAFT_PLAIN) && d->blend == 0x144u) pc.fogcol[3] = 0.0f;
        if (!have_pc || memcmp(&pc, &bound_pc, sizeof pc)) {
            vkCmdPushConstants(cmd, gs_layout,
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(pc), &pc);
            bound_pc = pc; have_pc = 1;
        }
        if (trace_frame && stat_frames == trace_frame) {
            float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
            float vr = 0.0f, vg = 0.0f, vb = 0.0f, va = 0.0f;
            float f0 = 1e9f, f1 = -1e9f, ts = 0.0f, tt = 0.0f, tq = 0.0f;
            double z0 = 1e30, z1 = -1e30;
            u32 k;
            if (rep_verts && d->count) {
                for (k = 0; k < d->count; k++) {
                    const ps2_vk_vertex *v = &rep_verts[d->first + k];
                    if (v->fog < f0) f0 = v->fog;
                    if (v->fog > f1) f1 = v->fog;
                    if (v->z < z0) z0 = v->z;
                    if (v->z > z1) z1 = v->z;
                    if (v->x < x0) x0 = v->x;
                    if (v->x > x1) x1 = v->x;
                    if (v->y < y0) y0 = v->y;
                    if (v->y > y1) y1 = v->y;
                }
                vr = rep_verts[d->first].r; vg = rep_verts[d->first].g;
                vb = rep_verts[d->first].b; va = rep_verts[d->first].a;
                ts = rep_verts[d->first].s; tt = rep_verts[d->first].t;
                tq = rep_verts[d->first].q;
            }
            ps2_log("  draw %3u: seq=%u rt%u tex=%d n=%u x[%.1f..%.1f] "
                    "y[%.1f..%.1f] rgba(%.0f,%.0f,%.0f,%.0f) blend=%03X fix=%u "
                    "set=%s topo=%u flags=%08X wrap=%X texrt=%u zrt=%u depth=%03X "
                    "fog[%.3f..%.3f] fogcol=%06X stq(%.3f,%.3f,%.3f) z[%.6g..%.6g]", i, d->seq,
                    d->rt,
                    (int)(s16)d->tex, d->count,
                    x0, x1, y0, y1, vr, vg, vb, va, d->blend, d->fix,
                    set == blank_set ? "blank"
                        : (d->tex_rt && set == rts[d->tex_rt - 1].set ? "RT"
                                                                      : "tex"),
                    d->topology, d->frag_flags, d->wrap, d->tex_rt, zrt, dkey,
                    f0, f1, (unsigned)(d->fogcol & 0xFFFFFFu), ts, tt, tq, z0, z1);
            {   /* PS2_TRACE_VERTS=<draw>: every vertex of that traced draw */
                static long tv = -2;
                if (tv == -2) {
                    const char *e = getenv("PS2_TRACE_VERTS");
                    tv = e ? strtol(e, NULL, 0) : -1;
                }
                if (tv == (long)i && rep_verts)
                    for (u32 k = 0; k < d->count; k++) {
                        const ps2_vk_vertex *v = &rep_verts[d->first + k];
                        ps2_log("    v%-3u xyz(%.2f,%.2f,%.7g) stq(%.5g,%.5g,%.5g) "
                                "rgba(%.0f,%.0f,%.0f,%.0f) fog %.3f ruv %08X", k,
                                v->x, v->y, v->z, v->s, v->t, v->q,
                                v->r, v->g, v->b, v->a, v->fog, v->round_uv);
                    }
            }
        }
        if (vb != 1) {
            VkDeviceSize zero = 0;
            if (rep_nverts) vkCmdBindVertexBuffers(cmd, 0, 1, &fr->vbuf, &zero);
            vb = 1;
        }
        vkCmdDraw(cmd, d->count, 1, d->first, 0);
        if (hazy && what == 1u && grown) tree_tile_add(d, TREES_LAST * scene_cam.fx * rt_scale);
        stat_draws++;
        if (meteors > 0 && cloud_step == 1 && light_solid && d->rt == light_rt && !clip_open && sky_part(d)) sky_too(cmd, d, &rts[cur_rt], &rts[cur_zrt]);
        if (effect && flames && flame_draw(cmd, i, fr->sea_set)) {
            bound_pipe = VK_NULL_HANDLE;
            bound_sets[0] = bound_sets[1] = bound_clut = bound_grown = VK_NULL_HANDLE;
            bound_fix = ~0u;
            have_pc = 0;
        }
        if (far_sea && !clip_open) {        /* right over the sky */
            sc.offset.x = sc.offset.y = 0;
            sc.extent.width = (d->fb_w < rt_w ? d->fb_w : rt_w) * rt_scale;
            sc.extent.height = ((u32)(d->scissor[3] + 1) < rt_h ? (u32)(d->scissor[3] + 1) : rt_h) * rt_scale;
            view_part(&sc, d->fb_w * rt_scale, 0u);
            vkCmdSetScissor(cmd, 0, 1, &sc);
            /* just nearer than the sky: the game draws its highest clouds at the depth of that */
            vp.minDepth = vp.maxDepth = (float)land_depth(0.02);
            vkCmdSetViewport(cmd, 0, 1, &vp);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sea_pipe);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vp.minDepth = 0.0f;
            vp.maxDepth = 1.0f;
            vkCmdSetViewport(cmd, 0, 1, &vp);
            if (land_on) {
                land_draw(cmd, fr->sea_set);
                bound_sets[0] = bound_sets[1] = VK_NULL_HANDLE;
                have_pc = 0;
                vb = 0;
            }
            bound_pipe = VK_NULL_HANDLE;
            bound_fix = ~0u;
            have_sc = 0;
            far_sea = 0;
        }
    }

    if (clip_open) colclip_resolve(cmd, &rts[cur_rt], &rts[cur_zrt]);
    if (light_rt < RT_SLOTS && rts[light_rt].created
        && (light_solid >= 20u || (scene_lit && scene_sky))) {
        /* a scene without a HUD, such as the start of a mission */
        scene_lit = 1;
        const vk_draw *d = &rep_draws[light_last];
        u32 z = d->zrt < RT_SLOTS && rts[d->zrt].created ? d->zrt : light_rt;
        if (cloud_step == 1 && !scene_shaded)
            contact_scene(cmd, &rts[light_rt], &rts[z], d->fb_w, (u32)(d->scissor[3] + 1), light_from, fr->sea_set);
        if (rts[z].created) tree_tops(cmd, fr, &rts[light_rt], &rts[z], d->fb_w, (u32)(d->scissor[3] + 1), 0);
        if (cloud_step == 1)
            cloud_scene(cmd, &rts[light_rt], &rts[z], d->fb_w, (u32)(d->scissor[3] + 1), meteors > 0, fr->cloud_set);
        if (smoke_step && rts[z].created) wreck_smoke(cmd, fr, d, &rts[light_rt], &rts[z], 0);
        if (light_scene(cmd, &rts[light_rt], &rts[z], d->fb_w,
                        (u32)(d->scissor[3] + 1), light_from, view_split ? view_to : d->fb_w, fr->sea_set) == 0) stat_lit_late++;
    }
    if (rendering_open) { vkCmdEndRendering(cmd); rendering_open = 0; }
}

/* PS2_TRACE_STALE: every presented picture is shrunk to a thumbnail on the
   GPU and read back; a picture that differs from the one before it but
   matches one shown several presents earlier is logged -- an old frame
   coming back on screen. */
#define STALE_W 64u
#define STALE_H 56u
#define STALE_RING 96u
static int stale_on = -1;
static VkImage stale_img[FRAMES_IN_FLIGHT];
static VkDeviceMemory stale_imem[FRAMES_IN_FLIGHT];
static VkImageView stale_view[FRAMES_IN_FLIGHT];
static VkBuffer stale_buf[FRAMES_IN_FLIGHT];
static VkDeviceMemory stale_bmem[FRAMES_IN_FLIGHT];
static void *stale_ptr[FRAMES_IN_FLIGHT];
static u64 stale_pending[FRAMES_IN_FLIGHT];   /* stat_frames + 1 when recorded */
static u32 stale_slot[FRAMES_IN_FLIGHT];

static int stale_enabled(void) {
    if (stale_on < 0) {
        u32 i;
        stale_on = PS2_ENV("PS2_TRACE_STALE") ? 1 : 0;
        for (i = 0; stale_on && i < FRAMES_IN_FLIGHT; i++) {
            if (make_image(STALE_W, STALE_H, VK_FORMAT_R8G8B8A8_UNORM,
                           VK_IMAGE_USAGE_TRANSFER_SRC_BIT
                           | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, &stale_img[i],
                           &stale_imem[i], &stale_view[i]) != 0
                || make_buffer(STALE_W * STALE_H * 4u,
                               VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                               VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT
                               | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                               &stale_buf[i], &stale_bmem[i], &stale_ptr[i]) != 0)
                stale_on = 0;
        }
        if (stale_on) ps2_log("stale: presented pictures are compared with the "
                              "last %u (PS2_TRACE_STALE)", STALE_RING);
    }
    return stale_on;
}

static void stale_record(VkCommandBuffer cmd, vk_target *shown, u32 fi) {
    VkImageBlit b;
    VkBufferImageCopy r;
    if (!stale_enabled() || fi >= FRAMES_IN_FLIGHT || !shown->created) return;
    barrier(cmd, shown->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier(cmd, stale_img[fi], VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&b, 0, sizeof b);
    b.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.srcSubresource.layerCount = 1;
    b.dstSubresource = b.srcSubresource;
    b.srcOffsets[0].x = (s32)(present_x * rt_scale);
    b.srcOffsets[0].y = (s32)(present_y * rt_scale);
    b.srcOffsets[1].x = (s32)((present_x + present_w) * rt_scale);
    b.srcOffsets[1].y = (s32)((present_y + present_h) * rt_scale);
    if (b.srcOffsets[1].x > (s32)(rt_w * rt_scale)) b.srcOffsets[1].x = (s32)(rt_w * rt_scale);
    if (b.srcOffsets[1].y > (s32)(rt_h * rt_scale)) b.srcOffsets[1].y = (s32)(rt_h * rt_scale);
    b.srcOffsets[1].z = 1;
    b.dstOffsets[1].x = (s32)STALE_W;
    b.dstOffsets[1].y = (s32)STALE_H;
    b.dstOffsets[1].z = 1;
    vkCmdBlitImage(cmd, shown->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   stale_img[fi], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b,
                   VK_FILTER_LINEAR);
    barrier(cmd, shown->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);
    barrier(cmd, stale_img[fi], VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    memset(&r, 0, sizeof r);
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.imageSubresource.layerCount = 1;
    r.imageExtent.width = STALE_W;
    r.imageExtent.height = STALE_H;
    r.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd, stale_img[fi], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           stale_buf[fi], 1, &r);
    stale_pending[fi] = stat_frames + 1u;
    stale_slot[fi] = (u32)(shown - rts);
}

static void stale_check(u32 fi) {
    static float ring[STALE_RING][STALE_W * STALE_H];
    static u64 ring_frame[STALE_RING];
    static u32 ring_n, ring_pos;
    float cur[STALE_W * STALE_H];
    const u8 *p;
    u32 i, k, last;
    float dprev = 0.0f, best = 1e9f;
    u64 best_frame = 0;
    if (fi >= FRAMES_IN_FLIGHT || !stale_pending[fi]) return;
    p = (const u8 *)stale_ptr[fi];
    for (i = 0; i < STALE_W * STALE_H; i++)
        cur[i] = (float)p[i * 4] + (float)p[i * 4 + 1] + (float)p[i * 4 + 2];
    if (ring_n) {
        last = (ring_pos + STALE_RING - 1u) % STALE_RING;
        for (i = 0; i < STALE_W * STALE_H; i++) dprev += fabsf(cur[i] - ring[last][i]);
        dprev /= (float)(STALE_W * STALE_H * 3u);
        for (k = 2; k <= ring_n && dprev > 2.0f; k++) {
            u32 s = (ring_pos + STALE_RING - k) % STALE_RING;
            float d = 0.0f;
            for (i = 0; i < STALE_W * STALE_H; i++) d += fabsf(cur[i] - ring[s][i]);
            d /= (float)(STALE_W * STALE_H * 3u);
            if (d < best) { best = d; best_frame = ring_frame[s]; }
        }
        if (dprev > 2.0f && best < 0.25f) {
            static u32 said;
            if (said++ < 500u)
                ps2_log("stale: present %llu (slot %u) repeats present %llu, "
                        "%llu presents back (differs from the one before by %.1f, "
                        "from that one by %.2f)",
                        (unsigned long long)(stale_pending[fi] - 1u), stale_slot[fi],
                        (unsigned long long)best_frame,
                        (unsigned long long)(stale_pending[fi] - 1u - best_frame),
                        dprev, best);
        }
    }
    memcpy(ring[ring_pos], cur, sizeof cur);
    ring_frame[ring_pos] = stale_pending[fi] - 1u;
    ring_pos = (ring_pos + 1u) % STALE_RING;
    if (ring_n < STALE_RING) ring_n++;
    stale_pending[fi] = 0;
}

static void present_frame(VkCommandBuffer cmd, u32 image_index) {
    VkRenderingAttachmentInfo col;
    VkRenderingInfo ri;
    VkViewport vp;
    VkRect2D sc;
    present_push pp;
    float sw = (float)swap_extent.width, sh = (float)swap_extent.height;
    float aspect_dst = sw / (sh > 0.0f ? sh : 1.0f);
    float aspect_src = aspect_dst;
    {   static float override_a = -1.0f;
        if (override_a < 0.0f) {
            const char *e = getenv("PS2_ASPECT");
            override_a = e ? (float)atof(e) : 0.0f;
            if (override_a > 0.0f)
                ps2_log("present: display aspect forced to %.4f", override_a);
        }
        if (override_a > 0.0f) aspect_src = override_a;
        else switch (ps2_cfg.aspect) {
        case PS2_ASPECT_AUTO:
            aspect_src = ps2_cfg.widescreen ? 16.0f / 9.0f : 4.0f / 3.0f;
            break;
        case PS2_ASPECT_4_3:    aspect_src = 4.0f / 3.0f; break;
        case PS2_ASPECT_16_9:   aspect_src = 16.0f / 9.0f; break;
        case PS2_ASPECT_CUSTOM: aspect_src = ps2_cfg.aspect_custom; break;
        default: break;
        }
    }
    float scale_x = 1.0f, scale_y = 1.0f, pillar_w = 1.0f;
    int letterboxed, pillar = 0;
    ps2_vk_display_aspect = aspect_src;

    if (aspect_dst > aspect_src) scale_x = aspect_src / aspect_dst;
    else                          scale_y = aspect_dst / aspect_src;
    if (ps2_cfg.integer_scale && present_h > 0 && sh > 0.0f) {
        float k = floorf(sh * scale_y / (float)present_h);
        if (k >= 1.0f) {
            float shape = (sw * scale_x) / (sh * scale_y);
            float ih = k * (float)present_h;
            scale_y = ih / sh;
            scale_x = ih * shape / sw;
            if (scale_x > 1.0f) { scale_y /= scale_x; scale_x = 1.0f; }
        }
    }
    letterboxed = scale_x < 0.9999f || scale_y < 0.9999f;
    {   /* widescreen: menus, briefings and movies stay 4:3 in the middle
           (ps2_gs.c ws_hud); show black beside them rather than what the
           sides last held */
        extern u32 ps2_gs_frame_count;
        extern int ps2_gs_ws_pillar(u32 display_w);
        float ga = ps2_vk_game_aspect();
        pillar = ga > 1.34f && ps2_cfg.hud_layout != PS2_HUD_STRETCHED
                 && ps2_gs_ws_pillar(present_w);
        if (pillar) { pillar_w = (4.0f / 3.0f) / ga; letterboxed = 1; }
        {   static int was = -1;
            if (pillar != was) {
                if (was >= 0)
                    ps2_log("present: 4:3 screen, black sides %s (field %u)",
                            pillar ? "on" : "off", ps2_gs_frame_count);
                was = pillar;
            }
        }
    }
    if (present_h > 0) {
        float k = ceilf(sh * scale_y / (float)present_h - 0.01f);
        auto_scale_target = k < 1.0f ? 1u
                          : k > (float)RT_SCALE_MAX ? RT_SCALE_MAX : (u32)k;
    }

    vk_target *shown = &rts[present_rt < RT_SLOTS && rts[present_rt].created
                            ? present_rt : 0];
    if (shown->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        barrier(cmd, shown->color, VK_IMAGE_ASPECT_COLOR_BIT,
                shown->layout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_READ_BIT);
        shown->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    if (stale_on != 0 && !present_blank) stale_record(cmd, shown, frame_index);
    /* ordered after the acquire semaphore, which the submit waits for at
       colour-attachment output: until then the image may still be on screen */
    barrier(cmd, swap_images[image_index], VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);

    memset(&col, 0, sizeof(col));
    col.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    col.imageView = swap_views[image_index];
    col.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    col.loadOp = letterboxed || present_blank ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                              : VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    col.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent = swap_extent;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &col;
    vkCmdBeginRendering(cmd, &ri);

    vp.x = 0.0f; vp.y = 0.0f; vp.width = sw; vp.height = sh;
    vp.minDepth = 0.0f; vp.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &vp);
    {
        float ox = (1.0f - scale_x) * 0.5f, oy = (1.0f - scale_y) * 0.5f;
        s32 ix = (s32)(ox * sw + 0.5f), iy = (s32)(oy * sh + 0.5f);
        s32 iw = (s32)(scale_x * sw + 0.5f), ih = (s32)(scale_y * sh + 0.5f);
        if (ix < 0) ix = 0;
        if (iy < 0) iy = 0;
        if (iw > (s32)swap_extent.width - ix) iw = (s32)swap_extent.width - ix;
        if (ih > (s32)swap_extent.height - iy) ih = (s32)swap_extent.height - iy;
        if (pillar && iw > 0) {
            s32 pw = (s32)((float)iw * pillar_w + 0.5f);
            ix += (iw - pw) / 2;
            iw = pw;
        }
        sc.offset.x = ix; sc.offset.y = iy;
        sc.extent.width = iw > 0 ? (u32)iw : 0u;
        sc.extent.height = ih > 0 ? (u32)ih : 0u;
        vkCmdSetScissor(cmd, 0, 1, &sc);

        memset(&pp, 0, sizeof(pp));
        {   float from[2] = { (float)present_x, (float)present_y }, many[2] = { (float)present_w, (float)present_h };
            if (edges_repeat && rt_scale > 1u && !pillar) {
                u32 n[4];
                edges_repeated(rt_scale, n);
                for (int k = 0; k < 2; k++) {
                    from[k] += (float)n[k] / (float)rt_scale;
                    many[k] -= (float)(n[k] + n[k + 2]) / (float)rt_scale;
                }
            }
            pp.map[0] = (many[0] / (float)rt_w) / scale_x;
            pp.map[1] = (many[1] / (float)rt_h) / scale_y;
            pp.map[2] = from[0] / (float)rt_w - ox * pp.map[0];
            pp.map[3] = from[1] / (float)rt_h - oy * pp.map[1];
        }
        pp.bound[0] = ox;
        pp.bound[1] = oy;
        pp.bound[2] = ox + scale_x;
        pp.bound[3] = oy + scale_y;
        pp.opts[0] = (float)ps2_cfg.scale_filter;
        pp.opts[1] = ps2_cfg.fxaa ? 1.0f : 0.0f;
        pp.opts[2] = ps2_cfg.sharpen;
        pp.opts[3] = ps2_cfg.saturation;
        pp.grade[0] = ps2_cfg.brightness;
        pp.grade[1] = ps2_cfg.contrast;
        pp.grade[2] = ps2_cfg.gamma;
        pp.grade[3] = (ps2_cfg.fxaa || ps2_cfg.sharpen > 0.001f
                       || ps2_cfg.brightness != 0.0f || ps2_cfg.contrast != 1.0f
                       || ps2_cfg.gamma != 1.0f || ps2_cfg.saturation != 1.0f)
                    ? 1.0f : 0.0f;
    }

    {
        static u64 last_key;
        u64 key = ((u64)present_w << 40) | ((u64)present_h << 24)
                | ((u64)(shown - rts) << 16) | swap_extent.width
                | ((u64)rt_scale << 56);
        if (key != last_key) {
            last_key = key;
            ps2_log("present: pipe=%p set=%p slot=%u created=%d layout=%d | "
                    "rt %ux%u x%u  disp %u,%u %ux%u  swap %ux%u | "
                    "scale %.3f,%.3f letterboxed=%d shaded %d,%d %ux%u | "
                    "map %.4f,%.4f,%.4f,%.4f  bound %.3f,%.3f,%.3f,%.3f",
                    (void *)present_pipe, (void *)shown->set,
                    (u32)(shown - rts), shown->created, (int)shown->layout,
                    rt_w, rt_h, rt_scale, present_x, present_y, present_w, present_h,
                    swap_extent.width, swap_extent.height,
                    scale_x, scale_y, letterboxed,
                    sc.offset.x, sc.offset.y, sc.extent.width, sc.extent.height,
                    pp.map[0], pp.map[1], pp.map[2], pp.map[3],
                    pp.bound[0], pp.bound[1], pp.bound[2], pp.bound[3]);
        }
    }
    if (!present_blank) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, present_pipe);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                present_layout, 0, 1, &shown->set, 0, NULL);
        vkCmdPushConstants(cmd, present_layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(pp), &pp);
        vkCmdDraw(cmd, 3, 1, 0, 0);
    }
    ps2_ui_draw(cmd);
    vkCmdEndRendering(cmd);

    if (swap_buf && getenv("PS2_DUMP_SWAP")) {
        VkBufferImageCopy sr;
        barrier(cmd, swap_images[image_index], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        memset(&sr, 0, sizeof(sr));
        sr.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        sr.imageSubresource.layerCount = 1;
        sr.imageExtent.width = swap_extent.width;
        sr.imageExtent.height = swap_extent.height;
        sr.imageExtent.depth = 1;
        vkCmdCopyImageToBuffer(cmd, swap_images[image_index],
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               swap_buf, 1, &sr);
        swap_w = swap_extent.width;
        swap_h = swap_extent.height;
        barrier(cmd, swap_images[image_index], VK_IMAGE_ASPECT_COLOR_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0);
    } else
    barrier(cmd, swap_images[image_index], VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0);

    read_w = rt_w * rt_scale;
    read_h = rt_h * rt_scale;
    read_slot = (u32)(shown - rts);
    if (depth_buf && rts[0].created
        && rts[0].dlayout != VK_IMAGE_LAYOUT_UNDEFINED
        && (VkDeviceSize)read_w * read_h * 4u <= depth_capacity) {
        VkImageLayout dl = rts[0].dlayout;
        VkBufferImageCopy r;
        barrier(cmd, rts[0].depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                dl, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        memset(&r, 0, sizeof(r));
        r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        r.imageSubresource.layerCount = 1;
        r.imageExtent.width = read_w;
        r.imageExtent.height = read_h;
        r.imageExtent.depth = 1;
        depth_w = read_w;
        depth_h = read_h;
        vkCmdCopyImageToBuffer(cmd, rts[0].depth,
                               VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                               depth_buf, 1, &r);
        barrier(cmd, rts[0].depth, VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dl,
                VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, 0);
    }
}

static void gpu_speed_collect(vk_frame *fr) {
    static u64 start, n;
    static double total, peak, scene, present;
    if (!fr->timing_pending) return;
    fr->timing_pending = 0;
    u64 stamps[3];
    VkResult result = vkGetQueryPoolResults(dev, fr->timing_queries, 0, 3,
        sizeof(stamps), stamps, sizeof(u64), VK_QUERY_RESULT_64_BIT);
    if (result != VK_SUCCESS) {
        ps2_log("gpu-speed: completed-frame query unavailable (%d)", (int)result);
        return;
    }
    u64 mask = gpu_timestamp_bits >= 64 ? ~(u64)0 : ((u64)1 << gpu_timestamp_bits) - 1;
    double ms = ((stamps[2] - stamps[0]) & mask) * gpu_timestamp_period / 1e6;
    speed_csv_row("gpu", fr->timing_id, NULL, 0, 1, 0, ms,
        ((stamps[1] - stamps[0]) & mask) * gpu_timestamp_period / 1e6,
        ((stamps[2] - stamps[1]) & mask) * gpu_timestamp_period / 1e6, 0, 0);
    total += ms;
    if (ms > peak) peak = ms;
    scene += ((stamps[1] - stamps[0]) & mask) * gpu_timestamp_period / 1e6;
    present += ((stamps[2] - stamps[1]) & mask) * gpu_timestamp_period / 1e6;
    n++;
    u64 now = vk_mono_ns();
    if (!start) start = now;
    if (now - start >= 5000000000ull) {
        ps2_log("gpu-speed: dt=%.2fs samples=%llu execution_ms avg=%.3f max=%.3f scene=%.3f upscale=%.3f (GPU timestamps; excludes queue backlog before first timestamp)",
            (now-start)/1e9, (unsigned long long)n, total/n, peak, scene/n, present/n);
        start = now; n = 0; total = peak = scene = present = 0;
    }
}

static int field_skip_present;

/* A GPU that stops responding used to leave a black window: every frame
   skipped its present while the game, sound and all, ran on.  Say what
   happened, in the log and to the player, and exit so the launcher asks for
   last-play.log.  Device and surface loss end it at once; fences or acquires
   that keep failing (a hung GPU the driver has not yet reset) after
   GPU_STUCK_NS of nothing on screen. */
#define GPU_STUCK_NS (15ull * 1000ull * 1000ull * 1000ull)
static u64 gpu_fail_since, gpu_first_shown;

static void gpu_failed(const char *where, VkResult r) {
    char msg[768];
    ps2_log("vk: error: the GPU stopped drawing (%s returned %d) on %s; "
            "%llu frames were shown before it.  Exiting.",
            where, (int)r, gpu_name[0] ? gpu_name : "?",
            (unsigned long long)stat_frames);
    snprintf(msg, sizeof msg,
             "Ace Combat 04: the graphics stopped working (%s, Vulkan error %d) "
             "on %s.\n\n"
             "Update the graphics driver and try again. On a PC with two GPUs, "
             "make sure the game runs on the faster one. If it still fails, "
             "lower Internal resolution in the settings menu (F4), and attach "
             "last-play.log to your report.",
             where, (int)r, gpu_name[0] ? gpu_name : "this GPU");
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, PS2_GAME_TITLE, msg, NULL);
    fflush(stdout);
    fflush(stderr);
    exit(3);
}

/* r: what a step of the frame returned.  Returns r so calls can be wrapped. */
static VkResult gpu_check(VkResult r, const char *where) {
    if (r == VK_ERROR_DEVICE_LOST || r == VK_ERROR_SURFACE_LOST_KHR)
        gpu_failed(where, r);
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR
        || r == VK_ERROR_OUT_OF_DATE_KHR)
        return r;
    {   /* a slow frame can miss one 100 ms wait; only a second of them
           is worth a line */
        static int said;
        u64 now = vk_mono_ns();
        if (gpu_fail_reset || window_minimised) {
            gpu_fail_reset = 0;
            gpu_fail_since = 0;
        }
        if (!gpu_fail_since) {
            gpu_fail_since = now;
            said = 0;
        } else if (!said && now - gpu_fail_since >= 1000000000ull) {
            said = 1;
            ps2_log("vk: %s keeps returning %d; nothing is reaching the screen",
                    where, (int)r);
        }
        if (now - gpu_fail_since >= GPU_STUCK_NS && !window_minimised)
            gpu_failed(where, r);
    }
    return r;
}

static void gpu_shown(void) {
    if (gpu_fail_since) {
        u64 ns = vk_mono_ns() - gpu_fail_since;
        if (ns >= 1000000000ull)
            ps2_log("vk: frames reach the screen again after %.1f s",
                    (double)ns / 1e9);
        gpu_fail_since = 0;
    }
    if (!gpu_first_shown) {
        gpu_first_shown = vk_mono_ns();
        ps2_log("vk: first frame shown (%.1f s after start)", ps2_wall_seconds());
    }
}

/* Rebuilds the swapchain; nonzero when the frame cannot be shown.  A
   minimised window (zero size) is not a failure; an error that keeps
   recurring is a GPU that stopped drawing. */
static int swapchain_rebuild_failed(void) {
    int r = create_swapchain();
    if (r < 0) {
        swap_dirty = 1;   /* try again next frame */
        gpu_check(VK_ERROR_INITIALIZATION_FAILED, "rebuilding the window's swapchain");
    }
    return r != 0;
}

static void draw_and_present(void) {
    vk_frame *fr = &frames[frame_index];
    u32 image_index = 0;
    int show = !field_skip_present;
    VkResult r;
    VkCommandBufferBeginInfo bi;
    VkSubmitInfo si;
    VkPipelineStageFlags wait_stage =
        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkPresentInfoKHR pi;
    int timing = renderer_speed_enabled(), submitted = 0;
    u64 times[VS_N] = {0}, begin = timing ? vk_mono_ns() : 0, mark = begin;
    u64 timing_id = timing ? ++speed_frame_id : 0;
    u64 interval = timing && speed_last_begin ? begin - speed_last_begin : 0;
    u64 pipe_ns_before = speed_pipe_ns, pipes_before = speed_pipe_n;
    if (timing) speed_last_begin = begin;

    r = gpu_check(vkWaitForFences(dev, 1, &fr->fence, VK_TRUE, VK_WAIT_NS),
                  "waiting for the GPU");
    if (timing) { u64 now=vk_mono_ns(); times[VS_FENCE]=now-mark; mark=now; }
    if (r != VK_SUCCESS) goto finished;
    gpu_speed_collect(fr);
    if (stale_on > 0) stale_check(frame_index);
    if (show) {
        if (swap_dirty) {
            swap_dirty = 0;
            vkDeviceWaitIdle(dev);
            if (swapchain_rebuild_failed()) goto finished;
        }
        r = vkAcquireNextImageKHR(dev, swapchain, VK_WAIT_NS, fr->acquired,
                                  VK_NULL_HANDLE, &image_index);
        if (r == VK_SUBOPTIMAL_KHR) {
            /* the image is ours and the semaphore will be signalled: use it,
               and rebuild the swapchain before the next acquire */
            if (swapchain_needs_rebuild()) swap_dirty = 1;
        } else if (r == VK_ERROR_OUT_OF_DATE_KHR) {
            vkDeviceWaitIdle(dev);
            if (swapchain_rebuild_failed()) goto finished;
            r = vkAcquireNextImageKHR(dev, swapchain, VK_WAIT_NS, fr->acquired,
                                      VK_NULL_HANDLE, &image_index);
        }
        if (timing) { u64 now=vk_mono_ns(); times[VS_ACQUIRE]=now-mark; mark=now; }
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
            gpu_check(r, "getting a window image");
            goto finished;
        }
    }
    vkResetFences(dev, 1, &fr->fence);

    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkResetCommandBuffer(fr->cmd, 0);
    vkBeginCommandBuffer(fr->cmd, &bi);
    if (fr->timing_queries) {
        vkCmdResetQueryPool(fr->cmd, fr->timing_queries, 0, 3);
        vkCmdWriteTimestamp(fr->cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, fr->timing_queries, 0);
    }
    render_list(fr->cmd, fr);
    if (fr->timing_queries)
        vkCmdWriteTimestamp(fr->cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, fr->timing_queries, 1);
    if (show) present_frame(fr->cmd, image_index);
    if (fr->timing_queries)
        vkCmdWriteTimestamp(fr->cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, fr->timing_queries, 2);
    vkEndCommandBuffer(fr->cmd);
    if (timing) { u64 now=vk_mono_ns(); times[VS_RECORD]=now-mark; mark=now; }

    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.waitSemaphoreCount = show ? 1u : 0u;
    si.pWaitSemaphores = &fr->acquired;
    si.pWaitDstStageMask = &wait_stage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &fr->cmd;
    si.signalSemaphoreCount = show ? 1u : 0u;
    si.pSignalSemaphores = &swap_rendered[image_index & 7u];
    VkResult submit_result = gpu_check(vkQueueSubmit(queue, 1, &si, fr->fence),
                                       "submitting a frame");
    fr->timing_pending = fr->timing_queries && submit_result == VK_SUCCESS;
    fr->timing_id = timing_id;
    if (timing) { u64 now=vk_mono_ns(); times[VS_SUBMIT]=now-mark; mark=now; }

    frame_index = (frame_index + 1) % FRAMES_IN_FLIGHT;
    submitted = submit_result == VK_SUCCESS;
    if (submitted && !show) gpu_fail_since = 0;   /* drawing, not showing */
    if (!show) goto finished;
    memset(&pi, 0, sizeof(pi));
    pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &swap_rendered[image_index & 7u];
    pi.swapchainCount = 1;
    pi.pSwapchains = &swapchain;
    pi.pImageIndices = &image_index;
    r = gpu_check(vkQueuePresentKHR(queue, &pi), "showing a frame");
    if (timing) { u64 now=vk_mono_ns(); times[VS_PRESENT]=now-mark; }
    if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) gpu_shown();
    if (r == VK_ERROR_OUT_OF_DATE_KHR
        || (r == VK_SUBOPTIMAL_KHR && swapchain_needs_rebuild()))
        swap_dirty = 1;
    stat_frames++;
finished:
    if (timing) {
        times[VS_TOTAL] = vk_mono_ns() - begin;
        speed_csv_row("host", timing_id, times, interval, submitted, show,
                      0, 0, 0, speed_pipe_ns-pipe_ns_before, speed_pipe_n-pipes_before);
        renderer_speed_sample(times, submitted);
    }
}

enum { B_SELECT = 0, B_L3, B_R3, B_START, B_UP, B_RIGHT, B_DOWN, B_LEFT,
       B_L2, B_R2, B_L1, B_R1, B_TRIANGLE, B_CIRCLE, B_CROSS, B_SQUARE };

static SDL_Gamepad *gamepad;

static int window_hidden;
void ps2_video_hidden(int on) { window_hidden = on; }
static volatile int window_focused = 1;
int ps2_video_focused(void) { return window_focused; }
void ps2_video_request_close(void) { window_closed = 1; }

static int pad_deadzone_env(void) {
    static int cached = -2;
    if (cached == -2) {
        const char *e = getenv("PS2_PAD_DEADZONE");
        cached = e ? (int)strtol(e, NULL, 0) : -1;
        if (cached > 32000) cached = 32000;
    }
    return cached;
}

typedef struct { int rest; int have_rest; } pad_trigger;
static pad_trigger trig_l, trig_r;

static int trigger_raw(pad_trigger *t, int v) {
    if (!PS2_ENV("PS2_PAD_TRIGGER_REST")) return v;
    if (!t->have_rest) { t->rest = v; t->have_rest = 1; }
    v -= t->rest;
    return v < 0 ? -v : v;
}

static int padbind_is_trigger(int code) {
    int axis = (code & 0xFF) >> 1;
    return (code & PS2_PADBIND_AXIS)
        && (axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER
            || axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
}

static float padbind_value(int code) {
    if (!gamepad || code <= 0) return 0.0f;
    if (code & PS2_PADBIND_AXIS) {
        int axis = (code & 0xFF) >> 1, v;
        if (axis >= SDL_GAMEPAD_AXIS_COUNT) return 0.0f;
        v = SDL_GetGamepadAxis(gamepad, (SDL_GamepadAxis)axis);
        if (padbind_is_trigger(code))
            v = trigger_raw(axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER ? &trig_l : &trig_r, v);
        return ps2_pad_axis_value(v, code & 1);
    }
    if (code - 1 >= SDL_GAMEPAD_BUTTON_COUNT) return 0.0f;
    return SDL_GetGamepadButton(gamepad, (SDL_GamepadButton)(code - 1)) ? 1.0f : 0.0f;
}

SDL_Gamepad *ps2_video_gamepad(void) { return gamepad; }

void ps2_video_select_gamepad(SDL_JoystickID id) {
    SDL_Gamepad *g;
    if (gamepad && SDL_GetGamepadID(gamepad) == id) return;
    g = SDL_OpenGamepad(id);
    if (!g) return;
    if (gamepad) SDL_CloseGamepad(gamepad);
    gamepad = g;
    trig_l.have_rest = trig_r.have_rest = 0;
    ps2_log("pad: %s selected", SDL_GetGamepadName(gamepad));
}

/* The game's vibration (libpad scePadSetActDirect) on the selected controller:
   the large motor drives the low-frequency rumble and the small on/off motor
   the high-frequency one.  An SDL rumble runs for a set time, so a running
   effect is renewed; it stops while the settings menu holds the controls.
   Both motors are scaled by the vibration strength setting. */
u32 ps2_pad_take_rumble(int port);
static void apply_rumble(void) {
    static u32 last;
    static Uint64 last_ms;
    static SDL_Gamepad *last_pad;
    u32 r = ps2_cfg.vibration && !ps2_ui_blocks_game_input() && !window_hidden
          ? ps2_pad_take_rumble(0) : 0u;
    Uint64 now = SDL_GetTicks();
    if (!gamepad) { last = 0; last_pad = NULL; return; }
    if (r == last && gamepad == last_pad && (!r || now - last_ms < 1000u)) return;
    float k = ps2_cfg.vibration_strength;
    SDL_RumbleGamepad(gamepad, (Uint16)((float)(((r >> 8) & 0xFFu) * 257u) * k),
                      (r & 1u) ? (Uint16)(65535.0f * k) : 0u, r ? 2000u : 0u);
    last = r;
    last_ms = now;
    last_pad = gamepad;
}

static void poll_input(void) {
    const bool *keys = window_hidden ? NULL : SDL_GetKeyboardState(NULL);
    ps2_pad_state st;
    u16 kbmask = 0;
    float value[PS2_ACT_COUNT];
    float dz = ps2_cfg.deadzone;
    int env = pad_deadzone_env();
    apply_rumble();
    memset(&st, 0, sizeof(st));
    st.connected = 1;
    st.lx = st.ly = st.rx = st.ry = PS2_PAD_ANALOG_NEUTRAL;
    if (ps2_ui_blocks_game_input()) { ps2_pad_publish(0, &st); return; }

    for (int act = 0; act < PS2_ACT_COUNT; act++) {
        float v = 0.0f;
        for (int k = 0; k < PS2_BIND_SLOTS; k++) {
            int sc = ps2_cfg.key[act][k], code = ps2_cfg.pad[act][k];
            if (keys && sc > 0 && sc < SDL_SCANCODE_COUNT && keys[sc]) {
                v = 1.0f;
                if (act < PS2_ACT_BUTTONS) kbmask |= (u16)(1u << act);
            }
            if (gamepad && code > 0) {
                float p = padbind_value(code);
                if (p > v) v = p;
            }
        }
        value[act] = v;
    }
    for (int act = 0; act < PS2_ACT_BUTTONS; act++) {
        int held;
        u8 *depth = act == PS2_ACT_L1 ? &st.l1 : act == PS2_ACT_R1 ? &st.r1
                  : act == PS2_ACT_L2 ? &st.l2 : act == PS2_ACT_R2 ? &st.r2 : NULL;
        if (depth)
            held = ps2_pad_trigger(ps2_cfg.button_deadzone, value[act], depth);
        else
            held = ps2_pad_button(ps2_cfg.button_deadzone, value[act]);
        if (held) st.buttons |= (u16)(1u << act);
    }
    if (env >= 0) dz = (float)env / 32767.0f;
    ps2_pad_stick(dz, ps2_cfg.axis_scale, ps2_cfg.invert[0], value + PS2_ACT_LS_UP,
                  &st.lx, &st.ly);
    ps2_pad_stick(dz, ps2_cfg.axis_scale, ps2_cfg.invert[1], value + PS2_ACT_RS_UP,
                  &st.rx, &st.ry);

    if (PS2_ENV("PS2_TRACE_PAD")) {
        static u16 last_src = 0xFFFF;
        if (st.buttons != last_src) {
            last_src = st.buttons;
            ps2_log("pad src: keyboard=%04X gamepad=%s final=%04X  "
                    "raw LT=%d RT=%d LX=%d LY=%d  out lx=%u ly=%u",
                    kbmask, gamepad ? "yes" : "no", st.buttons,
                    gamepad ? SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) : 0,
                    gamepad ? SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) : 0,
                    gamepad ? SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTX) : 0,
                    gamepad ? SDL_GetGamepadAxis(gamepad, SDL_GAMEPAD_AXIS_LEFTY) : 0,
                    st.lx, st.ly);
        }
    }
    ps2_pad_publish(0, &st);
}

static int take_pending_frame(void) {
    int got;
    pthread_mutex_lock(&list_lock);
    got = frame_requested;
    if (got) {
        frame_requested = 0;
        pthread_cond_broadcast(&list_cv);
    }
    pthread_mutex_unlock(&list_lock);
    return got;
}

static void update_title(void) {
    static Uint64 last_ms;
    static u64 last_frames, last_dropped;
    Uint64 now = SDL_GetTicks();
    u64 fields = ps2_kernel_vblank_count();
    static u64 last_fields;
    char buf[192];
    double dt;
    if (window_hidden || !window) return;
    if (now - last_ms < 1000) return;
    dt = (double)(now - last_ms) / 1000.0;
    if (last_ms == 0) { last_ms = now; last_frames = stat_frames;
                        last_dropped = stat_dropped; last_fields = fields;
                        return; }
    snprintf(buf, sizeof(buf), "%s  -  %.0f fields/s, %.0f fps%s",
             window_title, (double)(fields - last_fields) / dt,
             (double)(stat_frames - last_frames) / dt,
             stat_dropped > last_dropped ? ", dropping" : "");
    SDL_SetWindowTitle(window, buf);
    last_ms = now;
    last_frames = stat_frames;
    last_dropped = stat_dropped;
    last_fields = fields;
}

#define FIELD_HZ 59.94
static u64 fps_cap_ns = 16000000ull;
static u64 fps_cap_last;
static double fps_limit_hz;
static double present_credit;

static u64 vk_mono_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}

static int fps_cap_env;

static void fps_cap_set(double hz) {
    fps_limit_hz = hz > 0.0 && hz < FIELD_HZ ? hz : 0.0;
    fps_cap_ns = hz > 0.0 ? (u64)(1e9 / hz) : 16000000ull;
    present_credit = 0.0;
}

static void fps_cap_apply_settings(void) {
    if (fps_cap_env) return;
    fps_cap_set(ps2_cfg.fps_limit > 0 ? (double)ps2_cfg.fps_limit : 0.0);
}

static void fps_cap_init(void) {
    static int done;
    const char *e;
    if (done) return;
    done = 1;
    e = getenv("PS2_FPS_CAP");
    if (!(e && *e)) {
        fps_cap_apply_settings();
        return;
    }
    fps_cap_env = 1;
    fps_cap_set(atof(e));
    if (atof(e) <= 0.0) fps_cap_ns = 0;
    ps2_log("vk: presentation limited to %s fps%s", atof(e) > 0.0 ? e : "no",
            fps_limit_hz > 0.0 ? " -- fields are drawn but only some are shown" : "");
}

static int fps_cap_due(void) {
    u64 now;
    fps_cap_init();
    if (!fps_cap_ns) return 1;
    now = vk_mono_ns();
    if (fps_cap_last && now - fps_cap_last < fps_cap_ns) return 0;
    fps_cap_last = now;
    return 1;
}

static int field_present_due(void) {
    fps_cap_init();
    if (fps_limit_hz <= 0.0) return 1;
    present_credit += fps_limit_hz / FIELD_HZ;
    if (present_credit < 1.0) return 0;
    present_credit -= 1.0;
    if (present_credit > 1.0) present_credit = 1.0;
    return 1;
}

static u32 choose_scale(u32 need_w, u32 need_h) {
    static int env = -2;
    static u32 auto_last, asked_last;
    static Uint64 auto_since;
    u32 s, lim, big;
    int want;
    if (env == -2) {
        const char *e = getenv("PS2_UPSCALE");
        env = e && *e ? atoi(e) : -1;
        if (env >= 0)
            ps2_log("vk: PS2_UPSCALE=%d sets the internal resolution%s", env,
                    env == 0 ? " to Auto" : "");
    }
    want = env >= 0 ? env : ps2_cfg.internal_res;
    {
        static int cycle = -1;
        static const int steps[4] = { 1, 2, 4, 3 };
        if (cycle < 0) {
            const char *e = getenv("PS2_UPSCALE_CYCLE");
            cycle = e ? atoi(e) : 0;
        }
        if (cycle > 0) want = steps[(stat_frames / (u64)cycle) % 4u];
    }
    if (want <= 0) {
        if (auto_scale_target != auto_last) {
            auto_last = auto_scale_target;
            auto_since = SDL_GetTicks();
        }
        s = !rts[0].created || SDL_GetTicks() - auto_since >= 250
          ? auto_last : rt_scale;
    } else {
        s = (u32)want;
    }
    big = need_w > need_h ? need_w : need_h;
    if (big < rt_w) big = rt_w;
    if (big < rt_h) big = rt_h;
    lim = max_image_dim / (big ? big : 1u);
    if (lim > RT_SCALE_MAX) lim = RT_SCALE_MAX;
    if (s > lim) s = lim;
    if (s < 1u) s = 1u;
    if (s != asked_last) {
        asked_last = s;
        scale_failed = 0;
    }
    return s == scale_failed ? rt_scale : s;
}

static void replay_frame_inner(void);
static void replay_frame(void) {
    PS2_PHASE_BEGIN(PS2_PH_PRESENT);
    pthread_mutex_lock(&gpu_lock);
    replay_frame_inner();
    pthread_mutex_unlock(&gpu_lock);
    PS2_PHASE_END(PS2_PH_PRESENT);
    pthread_mutex_lock(&list_lock);
    frame_done = 1;
    pthread_cond_broadcast(&list_cv);
    pthread_mutex_unlock(&list_lock);
}
static void replay_frame_inner(void) {
    apply_sampler_settings();
    if (!window_minimised) {
        u32 need_w = present_x + present_w, need_h = present_y + present_h;
        u32 k;
        for (k = 0; k < rep_ndraws; k++) {
            u32 w = rep_draws[k].fb_w;
            u32 h = (u32)(rep_draws[k].scissor[3] + 1);
            if (w > need_w && w <= 1024u) need_w = w;
            if (h > need_h && h <= 1024u) need_h = h;
        }
        create_targets(need_w, need_h, choose_scale(need_w, need_h));
        draw_and_present();
    }
}

static bool SDLCALL modal_redraw_watch(void *ud, SDL_Event *e) {
    (void)ud;
    if (!vk_ready || in_modal_redraw || window_minimised) return true;
    if (SDL_GetCurrentThreadID() != render_tid) return true;
    switch (e->type) {
    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
    case SDL_EVENT_WINDOW_RESIZED:
        swap_dirty = 1;
        break;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_MOVED:
        break;
    default:
        return true;
    }
    if (!fps_cap_due()) return true;
    in_modal_redraw = 1;
    take_pending_frame();
    replay_frame();
    in_modal_redraw = 0;
    return true;
}

static void test_render_stall(void) {
    static int ms = -1;
    static Uint64 next;
    Uint64 now;
    if (ms == -1) ms = (int)env_flag("PS2_TEST_RENDER_STALL");
    if (ms <= 0) return;
    now = SDL_GetTicks();
    if (now < next) return;
    next = now + 2000;
    ps2_log("vk: test stall, holding the renderer for %d ms", ms);
    SDL_Delay((Uint32)ms);
}

static void apply_window_settings(void) {
    if (window_hidden || !window) return;
    if (ps2_cfg.window_mode == PS2_WIN_WINDOWED) {
        want_fullscreen = 0;
        SDL_SetWindowFullscreen(window, false);
        SDL_SetWindowSize(window, ps2_cfg.window_w, ps2_cfg.window_h);
        SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    } else {
        SDL_DisplayMode mode;
        int ok = 0;
        if (ps2_cfg.window_mode == PS2_WIN_EXCLUSIVE) {
            SDL_DisplayID d = SDL_GetDisplayForWindow(window);
            const SDL_DisplayMode *desk = d ? SDL_GetDesktopDisplayMode(d) : NULL;
            int w = ps2_cfg.fs_w > 0 ? ps2_cfg.fs_w : desk ? desk->w : 0;
            int h = ps2_cfg.fs_h > 0 ? ps2_cfg.fs_h : desk ? desk->h : 0;
            float hz = ps2_cfg.fs_hz > 0.0f ? ps2_cfg.fs_hz
                     : desk ? desk->refresh_rate : 0.0f;
            ok = w > 0 && h > 0
              && SDL_GetClosestFullscreenDisplayMode(d, w, h, hz, false, &mode);
        }
        SDL_SetWindowFullscreenMode(window, ok ? &mode : NULL);
        want_fullscreen = 1;
        SDL_SetWindowFullscreen(window, true);
    }
    swap_dirty = 1;
}

static void settings_service(void) {
    static Uint64 save_at;
    int d = ps2_settings_take_dirty();
    if (d & PS2_CFG_WINDOW) apply_window_settings();
    if (d & PS2_CFG_SWAPCHAIN) swap_dirty = 1;
    if (d & PS2_CFG_FPS) fps_cap_apply_settings();
    if (d & PS2_CFG_SAVE) save_at = SDL_GetTicks() + 750;
    if (save_at && SDL_GetTicks() >= save_at) {
        save_at = 0;
        ps2_settings_save();
    }
}

static void pump_events(void) {
    SDL_Event e;
    test_render_stall();
    while (SDL_PollEvent(&e)) {
        if (ps2_ui_event(&e)) continue;
        switch (e.type) {
        case SDL_EVENT_QUIT:
            if (!window_hidden) window_closed = 1;
            break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            if (!window_hidden) window_closed = 1;
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            swap_dirty = 1;
            break;
        case SDL_EVENT_WINDOW_RESIZED:
            swap_dirty = 1;
            if (ps2_cfg.window_mode == PS2_WIN_WINDOWED && !want_fullscreen
                && !window_hidden && e.window.data1 > 0 && e.window.data2 > 0
                && (e.window.data1 != ps2_cfg.window_w
                    || e.window.data2 != ps2_cfg.window_h)) {
                ps2_cfg.window_w = e.window.data1;
                ps2_cfg.window_h = e.window.data2;
                ps2_settings_touch(PS2_CFG_SAVE);
            }
            break;
        case SDL_EVENT_WINDOW_MINIMIZED:
            window_minimised = 1;
            gpu_fail_reset = 1;
            break;
        case SDL_EVENT_WINDOW_RESTORED:
        case SDL_EVENT_WINDOW_MAXIMIZED:
        case SDL_EVENT_WINDOW_EXPOSED:
            window_minimised = 0;
            swap_dirty = 1;
            break;
        case SDL_EVENT_GAMEPAD_ADDED:
            if (!gamepad) {
                gamepad = SDL_OpenGamepad(e.gdevice.which);
                trig_l.have_rest = trig_r.have_rest = 0;
                if (gamepad) ps2_log("pad: %s connected",
                                     SDL_GetGamepadName(gamepad));
            }
            break;
        case SDL_EVENT_GAMEPAD_REMOVED:
            if (gamepad) { SDL_CloseGamepad(gamepad); gamepad = NULL; }
            break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED:
            window_focused = 1;
            break;
        case SDL_EVENT_WINDOW_FOCUS_LOST:
            window_focused = 0;
            break;
        case SDL_EVENT_KEY_DOWN:
            /* Esc asks first: one stray key press used to end the session */
            if (e.key.key == SDLK_ESCAPE && !e.key.repeat && !window_hidden
                && !ps2_ui_ask_quit())
                window_closed = 1;
            /* F6-F10 are the capture/trace tools, for diagnostics runs only
               (PS2_DEV_KEYS=1, set by DIAGNOSTICS.bat) */
            if (!PS2_ENV("PS2_DEV_KEYS")) goto not_dev_key;
            if (e.key.key == SDLK_F9) {
                ps2_capture_request = 1;
                ps2_log("capture: requested; the next field will be captured");
                printf("[F9] capturing this screen...\n");
                fflush(stdout);
            }
            if (e.key.key == SDLK_F6) {
                int was = ps2_cap_active();
                ps2_cap_toggle();
                printf(was ? "[F6] capture stopping at the next field...\n"
                           : "[F6] capture armed; press F6 again to stop it\n");
                fflush(stdout);
            }
            if (e.key.key == SDLK_F7) {
                trace_frame = stat_frames + 1u;
                ps2_log("draw trace: frame %llu armed from F7",
                        (unsigned long long)trace_frame);
                printf("[F7] tracing next frame's draws...\n");
                fflush(stdout);
            }
            if (e.key.key == SDLK_F8) {
                ps2_statecap_request("hotkey");
                ps2_log("state: capture requested from F8");
                printf("[F8] capturing machine state...\n");
                fflush(stdout);
            }
            if (e.key.key == SDLK_F10) {
                ps2_diag_armed = !ps2_diag_armed;
                ps2_log("capture: censuses %s",
                        ps2_diag_armed ? "ON" : "off");
                printf("[F10] censuses %s\n", ps2_diag_armed ? "ON" : "off");
                fflush(stdout);
            }
        not_dev_key:
            if (e.key.key == SDLK_F11
                || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT))) {
                ps2_cfg.window_mode = want_fullscreen ? PS2_WIN_WINDOWED
                                                      : ps2_cfg.fullscreen_type;
                apply_window_settings();
                ps2_settings_touch(PS2_CFG_SAVE);
            }
            break;
        default:
            break;
        }
    }
    settings_service();
    poll_input();
}

static void *renderer_main(void *arg) {
    (void)arg;
    render_tid = SDL_GetCurrentThreadID();
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        ps2_log("vk: SDL_Init: %s", SDL_GetError());
        pthread_mutex_lock(&list_lock);
        renderer_running = -1;
        pthread_cond_broadcast(&list_cv);
        pthread_mutex_unlock(&list_lock);
        return NULL;
    }
    window = SDL_CreateWindow((const char *)arg ? (const char *)arg
                                                : "ps2recomp",
                              ps2_cfg.window_w, ps2_cfg.window_h,
                              SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE
                              | (window_hidden ? SDL_WINDOW_HIDDEN : 0));
    if (!window) {
        ps2_log("vk: SDL_CreateWindow: %s", SDL_GetError());
        pthread_mutex_lock(&list_lock);
        renderer_running = -1;
        pthread_cond_broadcast(&list_cv);
        pthread_mutex_unlock(&list_lock);
        return NULL;
    }
    if (vk_init() != 0) {
        ps2_log("vk: initialisation failed; falling back to the software "
                "rasteriser");
        pthread_mutex_lock(&list_lock);
        renderer_running = -1;
        pthread_cond_broadcast(&list_cv);
        pthread_mutex_unlock(&list_lock);
        return NULL;
    }
    vk_ready = 1;
    if (cloud_ok && ps2_cfg.scene_lighting && ps2_cfg.scene_clouds) noise_compute();
    SDL_AddEventWatch(modal_redraw_watch, NULL);
    {   ps2_ui_init_info ui;
        memset(&ui, 0, sizeof(ui));
        ui.window = window;
        ui.instance = inst;
        ui.phys = phys;
        ui.device = dev;
        ui.queue_family = qfamily;
        ui.queue = queue;
        ui.color_format = swap_format;
        ui.image_count = swap_count;
        ui.max_anisotropy = max_aniso;
        if (ps2_ui_init(&ui) != 0) ps2_log("ui: settings menu unavailable");
    }
    if (ps2_cfg.window_mode != PS2_WIN_WINDOWED) apply_window_settings();
    {
        int n = 0;
        SDL_JoystickID *ids = SDL_GetGamepads(&n);
        if (ids) {
            if (n > 0 && !gamepad) {
                gamepad = SDL_OpenGamepad(ids[0]);
                if (gamepad)
                    ps2_log("pad: %s connected", SDL_GetGamepadName(gamepad));
            }
            SDL_free(ids);
        }
    }
    pthread_mutex_lock(&list_lock);
    renderer_running = 1;
    pthread_cond_broadcast(&list_cv);
    pthread_mutex_unlock(&list_lock);

    pthread_t warm;
    pipe_warm_busy = 1;
    const int warms = pthread_create(&warm, NULL, pipe_warm_main, NULL) == 0;
    if (!warms) pipe_warm_busy = 0;

    for (;;) {
        struct timespec ts;
        pump_events();
        if (!__atomic_load_n(&pipe_warm_busy, __ATOMIC_ACQUIRE) && npipes > pipe_saved_n && vk_mono_ns() - pipe_saved_ns > 20000000000ull)
            pipe_cache_save(0);
        pthread_mutex_lock(&list_lock);
        if (renderer_running <= 0) { pthread_mutex_unlock(&list_lock); break; }
        if (!frame_requested) {
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_nsec += 4 * 1000 * 1000;
            if (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
            pthread_cond_timedwait(&list_cv, &list_lock, &ts);
            if (!frame_requested) { pthread_mutex_unlock(&list_lock); continue; }
        }
        rep_verts  = pub_verts;
        rep_draws  = pub_draws;
        rep_nverts = pub_nverts;
        rep_ndraws = pub_ndraws;
        rep_models = pub_models;
        rep_number++;
        present_x = pub_present_x;
        present_y = pub_present_y;
        present_w = pub_present_w;
        present_h = pub_present_h;
        present_rt = pub_present_rt;
        present_blank = pub_present_blank;
        frame_requested = 0;
        pthread_cond_broadcast(&list_cv);
        pthread_mutex_unlock(&list_lock);
        field_skip_present = !field_present_due();
        replay_frame();
        if (!field_skip_present) fps_cap_last = vk_mono_ns();
        field_skip_present = 0;
        update_title();
    }
    SDL_RemoveEventWatch(modal_redraw_watch, NULL);
    if (ps2_settings_save_pending()) ps2_settings_save();
    __atomic_store_n(&pipe_warm_stop, 1, __ATOMIC_RELEASE);
    if (warms) pthread_join(warm, NULL);
    pthread_mutex_lock(&gpu_lock);
    if (dev) vkDeviceWaitIdle(dev);
    if (dev) for (int i = 0; i < FRAMES_IN_FLIGHT; i++) gpu_speed_collect(&frames[i]);
    if (speed_csv) {
        if (fclose(speed_csv)) ps2_log("vk-speed: frame timings close failed");
        speed_csv = NULL;
    }
    pipe_cache_save(1);
    ps2_ui_shutdown();
    pthread_mutex_unlock(&gpu_lock);
    return NULL;
}

static pthread_t renderer_thread;

int ps2_video_init(const char *title, int width, int height) {
    { const char *o = getenv("PS2_DEBUG_SOLID");
      debug_solid = o ? (u32)strtoul(o, NULL, 0) : 0u;
      o = getenv("PS2_TRACE_FRAME");
      trace_frame = o ? strtoull(o, NULL, 0) : 0u; }
    snprintf(window_title, sizeof(window_title), "%s", title ? title : "ps2recomp");
    present_w = (u32)(width > 0 ? width : 640);
    present_h = (u32)(height > 0 ? height : 448);
    pub_present_w = req_w = present_w;
    pub_present_h = req_h = present_h;

    {   int s;
        for (s = 0; s < LIST_SLOTS; s++) {
            slot_verts[s] = (ps2_vk_vertex *)malloc(sizeof(ps2_vk_vertex)
                                                    * VK_MAX_VERTS);
            slot_draws[s] = (vk_draw *)malloc(sizeof(vk_draw) * VK_MAX_DRAWS);
            slot_models[s] = (ps2_model_list *)calloc(1, sizeof(ps2_model_list));
            if (!slot_verts[s] || !slot_draws[s]) return -1;
        }
    }
    rec_slot  = 0;
    pub_slot  = LIST_SLOTS - 1;
    rec_verts = slot_verts[rec_slot];
    rec_draws = slot_draws[rec_slot];
    ps2_model_rec = slot_models[rec_slot];
    pub_models = rep_models = slot_models[LIST_SLOTS - 1];
    rep_verts = slot_verts[LIST_SLOTS - 1];
    rep_draws = slot_draws[LIST_SLOTS - 1];
    pub_verts = rep_verts;
    pub_draws = rep_draws;

    {
        const char *e = getenv("PS2_LOCKSTEP");
        if (e && *e && *e != '0') {
            ps2_vk_lockstep = 1;
            ps2_log("vk: lockstep present -- fields are waited for, never dropped");
        }
    }
    if (pthread_create(&renderer_thread, NULL, renderer_main, window_title) != 0)
        return -1;
    pthread_mutex_lock(&list_lock);
    while (renderer_running == 0)
        pthread_cond_wait(&list_cv, &list_lock);
    pthread_mutex_unlock(&list_lock);
    return renderer_running > 0 ? 0 : -1;
}

int ps2_vk_enabled(void) {
    return vk_ready && !window_closed && renderer_running > 0;
}

void ps2_video_render_info(ps2_render_info *out) {
    u32 n = 0, snaps = 0, big = rt_w > rt_h ? rt_w : rt_h, i;
    memset(out, 0, sizeof *out);
    for (i = 0; i < RT_SLOTS; i++) {
        if (!rts[i].created) continue;
        n++;
        if (rts[i].snap) snaps++;
    }
    out->scale = rt_scale;
    out->guest_w = rt_w;
    out->guest_h = rt_h;
    out->targets = n;
    out->bytes_at_1x = (uint64_t)rt_w * rt_h * (8u * n + 4u * snaps);
    out->max_scale = max_image_dim / (big ? big : 1u);
    if (out->max_scale > RT_SCALE_MAX) out->max_scale = RT_SCALE_MAX;
    if (out->max_scale < 1u) out->max_scale = 1u;
    out->auto_scale = auto_scale_target;
    out->failed_scale = scale_failed;
    out->max_line_width = max_line_width;
}

int ps2_vk_closed(void) {
    return vk_ready && (window_closed || renderer_running <= 0);
}

static void ps2_vk_draw_inner(int topology, const ps2_vk_state *st,
                              const ps2_vk_vertex *v, int n);
/* The depth half of a colour draw into another target's Z buffer: the same
   primitives into that target with colour masked, ZTST always and Z taken
   from the colour bits as the PS2 stores them (R low byte, then G, B, A). */
static void zclear_draw(int topology, const ps2_vk_state *st,
                        const ps2_vk_vertex *v, int n) {
    ps2_vk_state s = *st;
    ps2_vk_vertex tmp[64];
    double m = st->zclear_bits == 32u ? 4294967295.0 : 16777215.0;
    int k = 0;
    s.rt = s.zrt = st->zclear_rt - 1u;
    s.zclear_rt = 0;
    s.fb_mask = 0xFFFFFFFFu;
    s.fb_psm = 0u;
    s.zte = 1; s.ztst = 1u; s.zwrite = 1;
    s.abe = 0; s.ate = 0; s.fge = 0; s.date = 0; s.datm = 0;
    s.tme = 0; s.tex_rt = 0; s.tex_depth = 0; s.tex_self = 0;
    s.shuffle_rg = 0; s.clut_rt = 0; s.colclip = 0; s.zcopy = 0;
    s.index_rt = 0; s.clut_tex = 0; s.mip = 0;
    while (k < n) {
        int c = n - k, j;
        if (c > 64) c = 64 - 64 % 6;   /* whole triangles, lines and points */
        for (j = 0; j < c; j++) {
            const ps2_vk_vertex *a = &v[k + j];
            double z = (double)a->r + (double)a->g * 256.0 + (double)a->b * 65536.0;
            if (st->zclear_bits == 32u) z += (double)a->a * 16777216.0;
            tmp[j] = *a;
            tmp[j].z = (float)(z / m > 1.0 ? 1.0 : z / m);
        }
        ps2_vk_draw_inner(topology, &s, tmp, c);
        k += c;
    }
}

void ps2_vk_draw(int topology, const ps2_vk_state *st,
                 const ps2_vk_vertex *v, int n) {
    PS2_PHASE_BEGIN(PS2_PH_VKDRAW);
    ps2_vk_draw_inner(topology, st, v, n);
    if (st->zclear_rt) zclear_draw(topology, st, v, n);
    PS2_PHASE_END(PS2_PH_VKDRAW);
}

static void afail_mask(u32 afail, int *rgb, int *a, int *z) {
    if (afail == 1u) { *z = 0; }
    else if (afail == 2u) { *rgb = 0; *a = 0; }
    else { *a = 0; *z = 0; }
}

static int tex_point_for(const ps2_vk_state *st) {
    if (st->tex_rt) return st->tex_point;
    if (st->fst) return ps2_cfg.ui_smooth ? 0 : st->tex_point;
    if (ps2_cfg.tex_filter == PS2_TEXFILTER_NEAREST) return 1;
    if (ps2_cfg.tex_filter == PS2_TEXFILTER_BILINEAR) return 0;
    return st->tex_point;
}

static void rec_one(int topology, const ps2_vk_state *st,
                    const ps2_vk_vertex *v, int n, u32 flags, u32 depth_key);

static void ps2_vk_draw_inner(int topology, const ps2_vk_state *st,
                              const ps2_vk_vertex *v, int n) {
    u32 flags, depth_key;
    int discard_on_fail, write_rgb, write_a, write_z;
    static int no_split = -1;
    int split;
    if (no_split < 0) {
        const char *e = getenv("PS2_NO_AFAIL_SPLIT");
        no_split = (e && *e && *e != '0') ? 1 : 0;
    }
    split = !no_split && st->ate && st->atst != 0u && st->atst != 1u
            && st->afail != 0u;
    int passes = split ? 2 : 1;
    if (!vk_ready) return;
    if (rec_nverts + (u32)(n * passes) > VK_MAX_VERTS
        || rec_ndraws + (u32)passes > VK_MAX_DRAWS) {
        rec_overflow = 1;
        return;
    }
    {
        int test_can_fail = st->ate && st->atst != 1;
        u32 afail = st->ate ? st->afail : 0u;
        discard_on_fail = 1;
        write_rgb = 1;
        write_a = 1;
        write_z = st->zwrite ? 1 : 0;
        if (test_can_fail && afail != 0u && !split) {
            discard_on_fail = 0;
            afail_mask(afail, &write_rgb, &write_a, &write_z);
        }
    }
    flags = (st->tfx & 3u)
          | ((u32)(st->fst ? 1 : 0) << 2)
          | ((u32)(st->ate ? 1 : 0) << 3)
          | ((st->atst & 7u) << 4)
          | ((st->aref & 0xFFu) << 8)
          | ((u32)(st->fge && !vk_env_flag("PS2_NO_FOG", &vk_no_fog) ? 1 : 0) << 16)
          | ((u32)(st->tcc ? 1 : 0) << 17)
          | ((u32)discard_on_fail << 18)
          | ((u32)(tex_point_for(st) ? 1 : 0) << 19)
          | ((u32)(st->fba ? 1 : 0) << 21)
          | ((u32)(st->date ? 1 : 0) << 22)
          | ((u32)(st->datm ? 1 : 0) << 23);
    flags |= (u32)(st->shuffle_rg ? 1 : 0) << 24;
    {   static int old_centre = -1;
        int half = st->tex_rt ? !st->tex_depth
                 : (st->tme && !vk_env_flag("PS2_OLD_TEXEL_CENTRE", &old_centre));
        flags |= (u32)(half ? 1 : 0) << 25;
    }
    if (st->shuffle_rg) flags |= (st->shuffle_alpha & 7u) << 26;
    if (tex_point_for(st) == 2) flags |= 1u << 29;
    if (st->clut_rt && st->tme && !st->tex_rt)
        flags |= (1u << 30) | (st->clut_four ? 1u << 31 : 0u);
    {   static int lock = -1;
        if (lock < 0) {
            const char *e = getenv("PS2_LOCK_ALPHA");
            lock = (e && *e && *e != '0') ? 1 : 0;
        }
        if (lock) write_a = 0;
    }
    static int trace_mask_env = -1;
    if (vk_env_flag("PS2_TRACE_MASK", &trace_mask_env)) {
        static int nlog;
        if (nlog < 40) {
            nlog++;
            ps2_log("mask: ate=%d atst=%u aref=%u afail=%u -> rgb=%d a=%d z=%d "
                    "discard=%d | abe=%d A=%u B=%u C=%u D=%u | date=%d datm=%d",
                    st->ate, st->atst, st->aref, st->afail,
                    write_rgb, write_a, write_z, discard_on_fail, st->abe,
                    st->alpha_a, st->alpha_b, st->alpha_c, st->alpha_d,
                    st->date, st->datm);
        }
    }
    depth_key = ((st->zte ? st->ztst : 1u) & 3u)
              | ((u32)write_z << 2)
              | ((u32)write_rgb << 3)
              | ((u32)write_a << 4);
    u32 extra_key = (st->colclip && colclip_ok ? 1u << 9 : 0u)
                  | (st->zcopy && zcopy_ok ? 1u << 10 : 0u);
    depth_key |= extra_key;

    rec_one(topology, st, v, n, flags, depth_key);
    if (split) {
        write_rgb = 1; write_a = 1; write_z = st->zwrite ? 1 : 0;
        afail_mask(st->afail, &write_rgb, &write_a, &write_z);
        rec_one(topology, st, v, n,
                (flags & ~(1u << 18)) | (1u << 20),
                ((st->zte ? st->ztst : 1u) & 3u) | ((u32)write_z << 2)
                    | ((u32)write_rgb << 3) | ((u32)write_a << 4) | extra_key);
    }
}

/* Replacement ("HD") textures from a texture pack (ps2_texpack.c).  The GS
   keeps its own decode; only recorded draws bind the replacement, whose
   pixels belong to the pack (ps2_vk_texture_ext keeps no copy).  A picture is
   identified once per generation of its texture slot.  Uploads of new
   replacements are limited per recorded field so a scene change cannot grow
   the staging buffer without bound; the rest follow on later fields, the
   originals standing in meanwhile. */
static u32 hd_upload_seq;
static size_t hd_upload_bytes;
#define HD_UPLOAD_PER_FIELD (48u << 20)

static u32 hd_resolve(hd_ref *r, u32 w, u32 h, u32 orig) {
    unsigned rw = 0, rh = 0;
    int pending = 0;
    const u8 *px;
    u32 hd;
    if (r->none) return orig;
    if (r->hd && ps2_vk_texture_is(r->hd - 1u, r->key, r->hash)) {
        hd = r->hd - 1u;
    } else {
        px = ps2_texpack_get(r->id, w, h, &rw, &rh, &pending);
        if (!px) { if (!pending) r->none = 1; return orig; }
        r->key = r->id | (1ull << 63);
        r->hash = (u32)(r->id ^ (r->id >> 32));
        hd = ps2_vk_texture_ext(r->key, r->hash, px, rw, rh);
        if (hd == 0xFFFFFFFFu) { r->none = 1; return orig; }
        textures[hd].hd_scale = rw / w;
        r->hd = hd + 1u;
    }
    if (textures[hd].uploaded_gen != (int)textures[hd].generation) {
        size_t bytes = (size_t)textures[hd].w * textures[hd].h * 4u;
        if (hd_upload_seq != tex_rec_seq) { hd_upload_seq = tex_rec_seq; hd_upload_bytes = 0; }
        if (hd_upload_bytes && hd_upload_bytes + bytes > HD_UPLOAD_PER_FIELD) return orig;
        hd_upload_bytes += bytes;
    }
    textures[hd].rec_seq = tex_rec_seq;
    return hd;
}

static u32 texture_hd(u32 idx, const ps2_vk_state *st) {
    vk_texture *t;
    if (idx >= ntextures) return idx;
    t = &textures[idx];
    t->rec_seq = tex_rec_seq;
    if (!t->rgba || t->ext || t->levels > 1u) return idx;
    /* A picture that keeps changing -- a movie, or a texture atlas the game
       streams tiles into (AC4's terrain, drawn whole by some draws) -- never
       repeats, so it is not hashed, saved or replaced: three changes less than
       two seconds apart make it volatile until it has stood still for two
       seconds. */
    if (t->hd_key != t->key) {
        t->hd_key = t->key;
        t->hd_churn = 0;
        t->hd_changed = tex_rec_seq - 1000u;
    }
    if (t->hd_gen != t->generation) {
        t->hd_churn = tex_rec_seq - t->hd_changed < 120u ? t->hd_churn + 1u : 0u;
        t->hd_changed = tex_rec_seq;
        t->hd_gen = t->generation;
        memset(&t->hd, 0, sizeof t->hd);
        if (t->hd_churn >= 3u) t->hd.none = 1;
        else t->hd.id = ps2_texpack_id(t->rgba, t->w, t->h);
    } else if (t->hd.none && t->hd_churn >= 3u && tex_rec_seq - t->hd_changed >= 120u) {
        t->hd_churn = 0;
        memset(&t->hd, 0, sizeof t->hd);
        t->hd.id = ps2_texpack_id(t->rgba, t->w, t->h);
    }
    if (t->hd_churn >= 3u) return idx;
    if (ps2_texpack_dumping() && ps2_texpack_want_dump(t->hd.id, tex_rec_seq)) {
        ps2_texpack_use use;
        use.wms = st->wms; use.wmt = st->wmt; use.region = 0; use.frame = tex_rec_seq;
        ps2_texpack_dump(t->rgba, t->w, t->h, t->hd.id, &use);
    }
    return hd_resolve(&t->hd, t->w, t->h, idx);
}

/* AC4's terrain streams 64x64 tiles into an atlas and draws each through a
   REGION_CLAMP window (REGION_REPEAT works the same way).  Identify the window,
   not the whole atlas, whose other tiles change all the time.  gs.frag wraps in
   GS texels before reducing the coordinate into the replacement tile, which is
   why the window must be a power of two aligned to its size. */
static u32 texture_hd_region(u32 idx, const ps2_vk_state *st, unsigned mip) {
    static struct { u32 src, gen, x, y, w, h; hd_ref r; } cache[2048];
    static u8 *scratch;
    static size_t capacity;
    vk_texture *t;
    u32 x, y, w, h, slot;
    if (idx >= ntextures) return idx;
    t = &textures[idx];
    if (st->wms < 2 || st->wmt < 2) return texture_hd(idx, st);
    if (st->wms == 2) {
        x = st->minu >> mip;
        if ((st->maxu >> mip) < x) return texture_hd(idx, st);
        w = (st->maxu >> mip) - x + 1u;
    } else {
        x = st->maxu >> mip;
        w = (st->minu >> mip) + 1u;
    }
    if (st->wmt == 2) {
        y = st->minv >> mip;
        if ((st->maxv >> mip) < y) return texture_hd(idx, st);
        h = (st->maxv >> mip) - y + 1u;
    } else {
        y = st->maxv >> mip;
        h = (st->minv >> mip) + 1u;
    }
    if ((w & (w - 1u)) || (h & (h - 1u)) || (x & (w - 1u)) || (y & (h - 1u))
        || w < 8u || h < 8u || x >= t->w || y >= t->h || w > t->w - x || h > t->h - y
        || (w == t->w && h == t->h))
        return texture_hd(idx, st);
    if (!t->rgba || t->ext || t->levels > 1u) return idx;
    t->rec_seq = tex_rec_seq;
    slot = (idx * 16777619u ^ x * 73856093u ^ y * 19349663u ^ w * 31u ^ h) & 2047u;
    {
        int fresh = !(cache[slot].gen == t->generation && cache[slot].src == idx
                      && cache[slot].x == x && cache[slot].y == y
                      && cache[slot].w == w && cache[slot].h == h);
        int dump = 0;
        if (!fresh && ps2_texpack_dumping())
            dump = ps2_texpack_want_dump(cache[slot].r.id, tex_rec_seq);
        if (fresh || dump) {
            size_t bytes = (size_t)w * h * 4u;
            if (bytes > capacity) {
                u8 *p = (u8 *)realloc(scratch, bytes);
                if (!p) return idx;
                scratch = p; capacity = bytes;
            }
            for (u32 row = 0; row < h; row++)
                memcpy(scratch + (size_t)row * w * 4u,
                       t->rgba + ((size_t)(y + row) * t->w + x) * 4u, (size_t)w * 4u);
        }
        if (fresh) {
            cache[slot].src = idx; cache[slot].gen = t->generation;
            cache[slot].x = x; cache[slot].y = y; cache[slot].w = w; cache[slot].h = h;
            memset(&cache[slot].r, 0, sizeof cache[slot].r);
            cache[slot].r.id = ps2_texpack_id(scratch, w, h);
            if (ps2_texpack_dumping())
                dump = ps2_texpack_want_dump(cache[slot].r.id, tex_rec_seq);
        }
        if (dump) {
            ps2_texpack_use use;
            use.wms = st->wms; use.wmt = st->wmt; use.region = 1; use.frame = tex_rec_seq;
            ps2_texpack_dump(scratch, w, h, cache[slot].r.id, &use);
        }
    }
    return hd_resolve(&cache[slot].r, w, h, idx);
}

static void rec_one(int topology, const ps2_vk_state *st,
                    const ps2_vk_vertex *v, int n, u32 flags, u32 depth_key) {
    vk_draw *d;
    ps2_vk_state hd_state;
    if (st->tme && !st->tex_rt && !st->clut_rt && !st->shuffle_rg && !st->index_rt
        && ps2_texpack_active()) {
        hd_state = *st;
        /* a replacement may recycle a cold store slot: pin both originals
           before looking up either member of a mip pair */
        if (st->tex_index < ntextures) textures[st->tex_index].rec_seq = tex_rec_seq;
        if (st->clut_tex && st->clut_tex <= ntextures)
            textures[st->clut_tex - 1u].rec_seq = tex_rec_seq;
        hd_state.tex_index = texture_hd_region(st->tex_index, st, 0);
        if ((st->mip & (1u << 21)) && st->clut_tex && st->clut_tex <= ntextures)
            hd_state.clut_tex = texture_hd_region(st->clut_tex - 1u, st, 1) + 1u;
        st = &hd_state;
    }
    if (st->clut_tex && st->clut_tex <= ntextures)
        textures[st->clut_tex - 1u].rec_seq = tex_rec_seq;
    if (st->tme && !st->tex_rt && st->tex_index < ntextures)
        textures[st->tex_index].rec_seq = tex_rec_seq;
    for (u32 ch = 0; ch < 4; ch++)
        if (((st->fb_mask >> (ch * 8u)) & 255u) == 255u)
            depth_key |= 1u << (5u + ch);
    if (st->fb_psm == 1u) depth_key |= 1u << 8;
    if (rec_ndraws) {
        d = &rec_draws[rec_ndraws - 1];
        if (d->topology == (u16)topology
            && d->tex == (u16)(st->tme && !st->tex_rt ? st->tex_index : 0xFFFFu)
            && d->frag_flags == flags
            && d->blend == (((u32)st->abe << 8) | st->alpha_a
                            | (st->alpha_b << 2) | (st->alpha_c << 4)
                            | (st->alpha_d << 6))
            && d->fix == st->alpha_fix
            && d->depth == depth_key
            && d->fb_w == st->fb_w && d->fb_h == st->fb_h
            && d->rt == (u16)st->rt && d->tex_rt == (u16)st->tex_rt
            && d->zrt == (u16)st->zrt
            && d->tex_self == (u16)st->tex_self
            && d->tex_depth == (u16)st->tex_depth
            && d->tex_w == st->tex_w && d->tex_h == st->tex_h
            && d->date == (u16)st->date
            && d->fogcol == st->fogcol
            && d->clut_rt == (u16)st->clut_rt && d->clut_xy == st->clut_xy
            && d->clut_tex == (u16)(st->index_rt || (st->mip & (1u << 21)) ? st->clut_tex : 0u)
            && d->mip == st->mip
            && d->wrap == (st->wms | (st->wmt << 2))
            && d->minu == (u16)st->minu && d->maxu == (u16)st->maxu
            && d->minv == (u16)st->minv && d->maxv == (u16)st->maxv
            && d->scissor[0] == st->scissor[0] && d->scissor[1] == st->scissor[1]
            && d->scissor[2] == st->scissor[2] && d->scissor[3] == st->scissor[3]
            && d->first + d->count == rec_nverts) {
            memcpy(&rec_verts[rec_nverts], v, sizeof(*v) * (size_t)n);
            if (ps2_model_now) ps2_model_drawn(rec_ndraws - 1u, rec_nverts, (u32)n);
            rec_nverts += (u32)n;
            d->count += (u32)n;
            return;
        }
    }
    if (ps2_verbose && stat_frames > 200 && stat_frames < 203 && rec_ndraws < 14)
        ps2_log("vk: draw topo=%d fb=%ux%u scis=%d..%d,%d..%d z=%u/%d abe=%d "
                "tex=%d(%gx%g) tfx=%u fst=%d ate=%d/%u/%u v0=(%.1f,%.1f,%.3f) "
                "c0=(%.0f,%.0f,%.0f,%.0f)",
                topology, st->fb_w, st->fb_h,
                st->scissor[0], st->scissor[1], st->scissor[2], st->scissor[3],
                st->ztst, st->zwrite, st->abe,
                (int)(s32)st->tex_index, st->tex_w, st->tex_h, st->tfx, st->fst,
                st->ate, st->atst, st->aref,
                v[0].x, v[0].y, v[0].z, v[0].r, v[0].g, v[0].b, v[0].a);
    d = &rec_draws[rec_ndraws++];
    d->topology = (u16)topology;
    d->tex = (u16)(st->tme && !st->tex_rt ? st->tex_index : 0xFFFFu);
    d->first = rec_nverts;
    d->count = (u32)n;
    d->frag_flags = flags;
    d->blend = ((u32)st->abe << 8) | st->alpha_a | (st->alpha_b << 2)
             | (st->alpha_c << 4) | (st->alpha_d << 6);
    d->fix = st->alpha_fix;
    d->depth = depth_key;
    d->seq = (u32)ps2_gs_prim_seq;
    d->tex_w = st->tex_w;
    d->tex_h = st->tex_h;
    d->fogcol = st->fogcol;
    d->scissor[0] = st->scissor[0];
    d->scissor[1] = st->scissor[1];
    d->scissor[2] = st->scissor[2];
    d->scissor[3] = st->scissor[3];
    d->fb_w = st->fb_w;
    d->fb_h = st->fb_h;
    d->rt = (u16)st->rt;
    d->zrt = (u16)st->zrt;
    d->tex_rt = (u16)st->tex_rt;
    d->clut_rt = (u16)st->clut_rt;
    d->clut_xy = st->clut_xy;
    d->clut_tex = (u16)(st->index_rt || (st->mip & (1u << 21)) ? st->clut_tex : 0u);
    d->mip = st->mip;
    d->tile = 0;
    d->tex_self = (u16)st->tex_self;
    d->tex_depth = (u16)st->tex_depth;
    d->date = (u16)st->date;
    d->wrap = st->wms | (st->wmt << 2);
    d->minu = (u16)st->minu;
    d->maxu = (u16)st->maxu;
    d->minv = (u16)st->minv;
    d->maxv = (u16)st->maxv;
    memcpy(&rec_verts[rec_nverts], v, sizeof(*v) * (size_t)n);
    if (ps2_model_now) ps2_model_drawn(rec_ndraws - 1u, rec_nverts, (u32)n);
    rec_nverts += (u32)n;
}

int ps2_vk_texture_is(u32 idx, u64 key, u32 hash) {
    return idx < ntextures && textures[idx].key == key && textures[idx].hash == hash;
}

/* A texture whose pixels stay owned by the caller, unchanged and alive for
   the session (texture-pack replacements): no copy is made, and it gets a full
   mip chain so a large replacement can be minified without shimmering.  Cold
   slots of the same size are recycled among these only. */
u32 ps2_vk_texture_ext(u64 key, u32 hash, const u8 *rgba, u32 w, u32 h) {
    u32 i, spare = 0xFFFFFFFFu, oldest = 2u, levels = 1;
    if (!vk_ready || !w || !h || !rgba) return 0xFFFFFFFFu;
    key |= 1ull << 63;
    for (s32 c = tex_first(key); c >= 0; c = tex_next[c])
        if (textures[c].key == key && textures[c].hash == hash
            && textures[c].w == w && textures[c].h == h) {
            textures[c].rec_seq = tex_rec_seq;
            return (u32)c;
        }
    for (i = 0; i < ntextures; i++) {
        u32 age = tex_rec_seq - textures[i].rec_seq;
        if (textures[i].ext && textures[i].w == w && textures[i].h == h && age > oldest) {
            spare = i;
            oldest = age;
        }
    }
    if (spare != 0xFFFFFFFFu) {
        i = spare;
        if (textures[i].key != key) {
            tex_index_remove(i);
            textures[i].key = key;
            tex_index_add(i);
        }
        __atomic_store_n(&textures[i].rgba, (u8 *)rgba, __ATOMIC_RELEASE);
        textures[i].hash = hash;
        textures[i].hd_scale = 0;
        textures[i].rec_seq = tex_rec_seq;
        __atomic_add_fetch(&textures[i].generation, 1, __ATOMIC_RELEASE);
        return i;
    }
    if (ntextures >= VK_MAX_TEXTURES) return 0xFFFFFFFFu;
    while ((w >> levels) || (h >> levels)) levels++;
    i = ntextures++;
    textures[i].key = key;
    textures[i].hash = hash;
    textures[i].w = w;
    textures[i].h = h;
    textures[i].ext = 1;
    textures[i].levels = levels;
    textures[i].hd_gen = textures[i].hd_scale = 0;
    textures[i].rgba_alt = NULL;
    __atomic_store_n(&textures[i].rgba, (u8 *)rgba, __ATOMIC_RELEASE);
    tex_index_add(i);
    textures[i].uploaded_gen = 0;
    textures[i].rec_seq = tex_rec_seq;
    __atomic_store_n(&textures[i].generation, 1u, __ATOMIC_RELEASE);
    return i;
}

const u8 *ps2_vk_texture_pixels(u32 idx) {
    return idx < ntextures ? __atomic_load_n(&textures[idx].rgba, __ATOMIC_ACQUIRE) : NULL;
}

void ps2_vk_texture_size(u32 idx, u32 *w, u32 *h) {
    *w = idx < ntextures ? textures[idx].w : 0u;
    *h = idx < ntextures ? textures[idx].h : 0u;
}

u32 ps2_vk_texture(u64 key, u32 hash, const u8 *rgba, u32 w, u32 h) {
    size_t bytes = (size_t)w * h * 4u;
    u32 i, spare = 0xFFFFFFFFu;
    if (!vk_ready || !w || !h) return 0xFFFFFFFFu;
    for (s32 c = tex_first(key); c >= 0; c = tex_next[c]) {
        i = (u32)c;
        if (textures[i].key != key || textures[i].w != w || textures[i].h != h)
            continue;
        if (textures[i].hash == hash) {
            textures[i].rec_seq = tex_rec_seq;
            return i;
        }
        if (spare == 0xFFFFFFFFu && textures[i].rgba && !textures[i].ext
            && (u32)(tex_rec_seq - textures[i].rec_seq) > 2u)
            spare = i;
    }
    /* GS VRAM addresses are reused across scenes. Keep the allocation and
       descriptors of a cold, same-shaped texture even when its key changes.
       The three display-list slots must no longer reference it. Native mip
       chains and single-level GS textures are separate allocation classes. */
    if (spare == 0xFFFFFFFFu) {
        u32 oldest = 2u;
        for (i = 0; i < ntextures; i++) {
            u32 age = tex_rec_seq - textures[i].rec_seq;
            if (textures[i].rgba && !textures[i].ext && textures[i].w == w && textures[i].h == h
                && ((textures[i].key ^ key) & (1ull << 63)) == 0 && age > oldest) {
                spare = i;
                oldest = age;
            }
        }
    }
    if (spare != 0xFFFFFFFFu) {
        i = spare;
        if (textures[i].key != key) {
            tex_index_remove(i);
            textures[i].key = key;
            tex_index_add(i);
        }
        memcpy(textures[i].rgba_alt, rgba, bytes);
        {   u8 *now_live = textures[i].rgba_alt;
            textures[i].rgba_alt = textures[i].rgba;
            __atomic_store_n(&textures[i].rgba, now_live, __ATOMIC_RELEASE);
        }
        textures[i].hash = hash;
        textures[i].hd_gen = textures[i].hd_scale = 0;
        textures[i].rec_seq = tex_rec_seq;
        __atomic_add_fetch(&textures[i].generation, 1, __ATOMIC_RELEASE);
        return i;
    }
    if (ntextures >= VK_MAX_TEXTURES || tex_bytes + bytes * 2u > VK_TEX_BYTES) {
        static int said;
        if (!said) {
            said = 1;
            ps2_log("vk: decoded-texture store exhausted -- %u textures, "
                    "%.1f MB of %u MB, and a %ux%u one did not fit.  EVERY new "
                    "texture from here on will be dropped and the draws using "
                    "them will render untextured (white).",
                    ntextures, (double)tex_bytes / (1024.0 * 1024.0),
                    (unsigned)(VK_TEX_BYTES >> 20), w, h);
        }
        return 0xFFFFFFFFu;
    }
    i = ntextures++;
    textures[i].key = key;
    textures[i].hash = hash;
    textures[i].w = w;
    textures[i].h = h;
    textures[i].hd_gen = textures[i].hd_scale = 0;
    textures[i].rgba = (u8 *)malloc(bytes);
    textures[i].rgba_alt = (u8 *)malloc(bytes);
    if (!textures[i].rgba || !textures[i].rgba_alt) {
        free(textures[i].rgba);
        free(textures[i].rgba_alt);
        textures[i].rgba = textures[i].rgba_alt = NULL;
        ntextures--;
        return 0xFFFFFFFFu;
    }
    memcpy(textures[i].rgba, rgba, bytes);
    tex_index_add(i);
    textures[i].uploaded_gen = 0;
    textures[i].rec_seq = tex_rec_seq;
    __atomic_store_n(&textures[i].generation, 1u, __ATOMIC_RELEASE);
    tex_bytes += bytes * 2u;
    return i;
}

void ps2_vk_invalidate(u32 base, u32 size) {
    (void)base; (void)size;
}

int ps2_vk_present(u32 disp_x, u32 disp_y, u32 disp_w, u32 disp_h, u32 rt) {
    int replace;
    if (!vk_ready) return 0;
    ps2_texpack_set_enabled(ps2_cfg.hd_textures);
    {
        static u64 calls;
        if ((calls++ % 600ull) == 0ull)
            ps2_log("alive: present #%llu  dropped=%llu  closed=%d "
                    "frame_done=%d requested=%d", (unsigned long long)calls,
                    (unsigned long long)stat_dropped, window_closed,
                    frame_done, frame_requested);
    }
    if (window_closed) return 0;

    {
        static long shot_every = -1;
        static u64 shot_calls, shot_from;
        if (shot_every < 0) {
            const char *e = getenv("PS2_SHOT_EVERY");
            shot_every = e ? strtol(e, NULL, 0) : 0;
            e = getenv("PS2_SHOT_FROM");   /* first present to shoot */
            shot_from = e ? strtoull(e, NULL, 0) : 0;
        }
        if (shot_every > 0 && shot_calls >= shot_from
            && (shot_calls % (u64)shot_every) == 0) {
            char nm[64];
            snprintf(nm, sizeof nm, "out/shot_%06llu.ppm",
                     (unsigned long long)shot_calls);
            ps2_vk_screenshot(nm);
        }
        shot_calls++;
    }

    pthread_mutex_lock(&list_lock);
    if (frame_requested && renderer_running > 0 && ps2_vk_lockstep) {
        while (frame_requested && renderer_running > 0 && !window_closed)
            pthread_cond_wait(&list_cv, &list_lock);
    }
    {   /* A field the renderer has not started yet would be replaced -- its draws
           never run.  Games that carry render targets from one field into the
           next (AC4's frame copy, glow and haze buffers) then show one field
           built on stale targets: a flash.  Wait for the renderer instead, as
           the PS2 never skips drawing; the wait is bounded so a renderer stuck
           on the window (minimised, dragged) cannot freeze the game. */
        static int no_drop = -1;
        if (no_drop < 0) {
            const char *e = getenv("PS2_DROP_FIELDS");
            no_drop = !(e && *e && *e != '0');
            if (no_drop) ps2_log("vk: fields are waited for rather than dropped "
                                 "(PS2_DROP_FIELDS=1 drops them)");
        }
        if (no_drop && frame_requested && renderer_running > 0) {
            struct timespec dl;
            clock_gettime(CLOCK_REALTIME, &dl);
            dl.tv_nsec += 100L * 1000L * 1000L;
            if (dl.tv_nsec >= 1000000000L) { dl.tv_sec++; dl.tv_nsec -= 1000000000L; }
            while (frame_requested && renderer_running > 0 && !window_closed)
                if (pthread_cond_timedwait(&list_cv, &list_lock, &dl) != 0) break;
        }
    }
    replace = frame_requested && renderer_running > 0;
    if (replace) {
        stat_dropped++;
        if (++stall_drops == 300u) {
            ps2_log("vk: renderer has not taken a field in %u tries -- it "
                    "also owns the window's events, so Esc and the close "
                    "button cannot be seen.  Ending the run so the summary "
                    "is written.", stall_drops);
            ps2_request_exit();
        }
    } else {
        stall_drops = 0;
    }
    {
        static int tf = -1;
        static u64 p_kick, p_adc, p_prim;
        if (tf < 0) { const char *e = getenv("PS2_TRACE_FIELD");
                      tf = e ? (int)strtol(e, NULL, 0) : 0; }
        if (tf > 0) {
            tf--;
            ps2_log("field %-6u kicked=%-7llu adc=%-7llu prims=%-7llu "
                    "verts=%-7u draws=%u", stat_frames,
                    (unsigned long long)(ps2_gs_vtx_draw - p_kick),
                    (unsigned long long)(ps2_gs_vtx_adc - p_adc),
                    (unsigned long long)(ps2_gs_prim_seq - p_prim),
                    rec_nverts, rec_ndraws);
        }
        p_kick = ps2_gs_vtx_draw; p_adc = ps2_gs_vtx_adc;
        p_prim = ps2_gs_prim_seq;
    }
    if (PS2_ENV("PS2_TRACE_REPEAT") && rec_nverts > 2000u) {
        /* A field whose vertex stream matches an older field's exactly: the
           game (or the DMA path) submitted an old frame again. */
        enum { RING = 256 };
        static u64 ring_h[RING], ring_f[RING];
        static u32 ring_n[RING], ring_pos;
        static u64 field_no;
        const u64 *w = (const u64 *)rec_verts;
        size_t nw = (size_t)rec_nverts * sizeof(ps2_vk_vertex) / 8u, k;
        u64 h = 0x9E3779B97F4A7C15ull;
        u32 r;
        for (k = 0; k < nw; k++) h = (h ^ w[k]) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 29;
        field_no = ps2_kernel_vblank_count();
        for (r = 0; r < RING; r++)
            if (ring_h[r] == h && ring_n[r] == rec_nverts && ring_f[r] + 1u < field_no)
                ps2_log("repeat: field %llu (%u verts, %u draws) has the same "
                        "vertex stream as field %llu, %llu fields earlier",
                        (unsigned long long)field_no, rec_nverts, rec_ndraws,
                        (unsigned long long)ring_f[r],
                        (unsigned long long)(field_no - ring_f[r]));
        ring_h[ring_pos] = h; ring_n[ring_pos] = rec_nverts; ring_f[ring_pos] = field_no;
        ring_pos = (ring_pos + 1u) % RING;
    }
    pub_verts  = rec_verts;
    pub_draws  = rec_draws;
    pub_nverts = rec_nverts;
    pub_ndraws = rec_ndraws;
    pub_models = ps2_model_rec;
    {   int next = replace ? pub_slot : (0 + 1 + 2) - pub_slot - rec_slot;
        pub_slot = rec_slot;
        rec_slot = next;
    }
    rec_verts  = slot_verts[rec_slot];
    rec_draws  = slot_draws[rec_slot];
    ps2_model_rec = ps2_cfg.scene_wrecks ? slot_models[rec_slot] : NULL;
    if (ps2_model_rec) ps2_model_rec->models = ps2_model_rec->strips = ps2_model_rec->corners = ps2_model_rec->ranges = ps2_model_rec->from = 0;
    rec_nverts = 0;
    rec_ndraws = 0;
    if (disp_w) req_w = disp_w;
    if (disp_h) req_h = disp_h;
    req_x = disp_x;
    req_y = disp_y;
    req_rt = rt < RT_SLOTS ? rt : 0;
    pub_present_x = req_x;
    pub_present_y = req_y;
    pub_present_w = req_w;
    pub_present_h = req_h;
    pub_present_blank = rt == PS2_VK_PRESENT_BLANK;
    pub_present_rt = req_rt;
    if (env_show_rt == -1) env_show_rt = env_flag("PS2_SHOW_RT");
    if (env_show_rt >= 0) { pub_present_rt = (u32)env_show_rt % RT_SLOTS; pub_present_blank = 0; }
    if (!replace) tex_rec_seq++;
    frame_requested = 1;
    frame_done = 0;
    pthread_cond_broadcast(&list_cv);
    if (ps2_vk_lockstep) {
        while (!frame_done && renderer_running > 0 && !window_closed)
            pthread_cond_wait(&list_cv, &list_lock);
    }
    pthread_mutex_unlock(&list_lock);
    if (rec_overflow) {
        ps2_log("vk: display list overflowed (%u verts / %u draws); "
                "the frame was truncated", VK_MAX_VERTS, VK_MAX_DRAWS);
        rec_overflow = 0;
    }
    return !window_closed;
}

int ps2_video_frame(void) {
    if (!vk_ready) return 0;
    return ps2_vk_present(req_x, req_y, req_w, req_h, req_rt);
}

void ps2_vk_stats(u64 *f, u64 *d, u64 *v, u64 *t) {
    if (f) *f = stat_frames;
    if (d) *d = stat_draws;
    if (v) *v = stat_verts;
    if (t) *t = stat_texuploads;
}

void ps2_video_report(void) {
    if (!vk_ready) { ps2_log("vk: renderer was not active"); return; }
    ps2_log("vk: %llu frames, %llu draw calls, %llu vertices, "
            "%llu texture uploads (%u cached, %.1f MB)",
            (unsigned long long)stat_frames, (unsigned long long)stat_draws,
            (unsigned long long)stat_verts, (unsigned long long)stat_texuploads,
            ntextures, (double)tex_bytes / (1024.0 * 1024.0));
    {   VkDeviceSize used = 0;
        for (u32 i = 0; i < ntexmem; i++) used += texmem[i].used;
        ps2_log("vk: %u pipelines (%llu built ahead, cache %s); "
                "texture images in %u blocks of %llu MB (%.1f MB used), %llu with "
                "memory of their own", npipes, (unsigned long long)stat_pipe_warm,
                pipe_cache ? "on" : "off", ntexmem,
                (unsigned long long)(TEXMEM_BLOCK >> 20), (double)used / (1024.0 * 1024.0),
                (unsigned long long)stat_texmem_own);
    }
    if (stat_selfreads)
        ps2_log("vk: %llu draws read back the target they were drawing into",
                (unsigned long long)stat_selfreads);
    if (stat_lit)
        ps2_log("vk: modern lighting in %llu scenes, %llu of them without a HUD; sea in %llu, "
                "%llu of them with the whole map; its camera solved in %llu, lost in %llu",
                (unsigned long long)stat_lit, (unsigned long long)stat_lit_late, (unsigned long long)stat_sea,
                (unsigned long long)stat_land, (unsigned long long)stat_sea_own, (unsigned long long)stat_sea_lost);
    if (stat_settled) ps2_log("vk: %llu corners of the ground settled, %llu left as they were",
                              (unsigned long long)stat_settled, (unsigned long long)stat_loose);
    if (stat_flames) ps2_log("vk: %llu afterburners drawn", (unsigned long long)stat_flames);
    if (stat_wrecks) ps2_log("vk: %llu pictures with wrecks, at most %u corners and %u puffs in one",
                             (unsigned long long)stat_wrecks, stat_wreck_corners, stat_wreck_puffs);
    if (stat_craft_frames)
        ps2_log("vk: aircraft lit in %llu scenes, %llu triangles in each",
                (unsigned long long)stat_craft_frames, (unsigned long long)(stat_craft_tris / stat_craft_frames));
    if (stat_dropped)
        ps2_log("vk: %llu fields dropped (replaced by a newer one before the "
                "renderer took them)", (unsigned long long)stat_dropped);
}

static int write_ppm(const char *path, const u8 *px, u32 ox, u32 oy,
                     u32 w, u32 h) {
    FILE *fp = fopen(path, "wb");
    u32 x, y;
    if (!fp) return -1;
    fprintf(fp, "P6\n%u %u\n255\n", w, h);
    for (y = 0; y < h; y++) {
        const u8 *row = px + (size_t)(y + oy) * read_w * 4 + (size_t)ox * 4;
        for (x = 0; x < w; x++) {
            fputc(row[x * 4 + 0], fp);
            fputc(row[x * 4 + 1], fp);
            fputc(row[x * 4 + 2], fp);
        }
    }
    fclose(fp);
    return 0;
}

static int write_alpha_pgm(const char *path, const u8 *px, u32 w, u32 h) {
    FILE *fp = fopen(path, "wb");
    u32 x, y;
    if (!fp) return -1;
    fprintf(fp, "P5\n%u %u\n255\n", w, h);
    for (y = 0; y < h; y++) {
        const u8 *row = px + (size_t)y * read_w * 4;
        for (x = 0; x < w; x++) fputc(row[x * 4 + 3], fp);
    }
    fclose(fp);
    return 0;
}

static VkDeviceSize read_off[RT_SLOTS];

static int readback_targets(int all) {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    VkCommandBufferAllocateInfo ai = {0};
    VkCommandBufferBeginInfo bi = {0};
    VkSubmitInfo si = {0};
    u32 iw = rt_w * rt_scale, ih = rt_h * rt_scale;
    VkDeviceSize one = (VkDeviceSize)iw * ih * 4u, need = 0;
    if (!read_w || !rt_w || !rt_h) return -1;
    if (vkDeviceWaitIdle(dev) != VK_SUCCESS) return -1;
    for (u32 ti = 0; ti < RT_SLOTS; ti++) {
        read_off[ti] = need;
        if (rts[ti].created && (all || ti == read_slot)) need += one;
    }
    if (!need) return -1;
    read_w = iw;
    read_h = ih;
    if (need > read_capacity) {
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        void *ptr = NULL;
        if (make_buffer(need, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            &buf, &mem, &ptr) != 0) {
            if (ptr) vkUnmapMemory(dev, mem);
            if (buf) vkDestroyBuffer(dev, buf, NULL);
            if (mem) vkFreeMemory(dev, mem, NULL);
            return -1;
        }
        if (read_ptr) vkUnmapMemory(dev, read_mem);
        if (read_buf) vkDestroyBuffer(dev, read_buf, NULL);
        if (read_mem) vkFreeMemory(dev, read_mem, NULL);
        read_buf = buf; read_mem = mem; read_ptr = ptr; read_capacity = need;
    }

    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = cmdpool; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;
    if (vkAllocateCommandBuffers(dev, &ai, &cmd) != VK_SUCCESS) return -1;
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vkBeginCommandBuffer(cmd, &bi) != VK_SUCCESS) goto fail;
    for (u32 ti = 0; ti < RT_SLOTS; ti++) {
        vk_target *t = &rts[ti];
        if (!t->created || (!all && ti != read_slot)) continue;
        VkImageLayout previous = t->layout;
        if (previous == VK_IMAGE_LAYOUT_UNDEFINED) {
            memset((u8 *)read_ptr + read_off[ti], 0, (size_t)one);
            continue;
        }
        barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            previous, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy copy = {0};
        copy.bufferOffset = read_off[ti];
        copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        copy.imageSubresource.layerCount = 1;
        copy.imageExtent = (VkExtent3D){iw, ih, 1};
        vkCmdCopyImageToBuffer(cmd, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            read_buf, 1, &copy);
        barrier(cmd, t->color, VK_IMAGE_ASPECT_COLOR_BIT,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, previous,
            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
            VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT);
    }
    VkMemoryBarrier host = {0};
    host.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
        0, 1, &host, 0, NULL, 0, NULL);
    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) goto fail;
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1; si.pCommandBuffers = &cmd;
    if (vkQueueSubmit(queue, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS) goto fail;
    if (vkQueueWaitIdle(queue) != VK_SUCCESS) {
        ps2_log("vk: requested readback wait failed");
        return -1;
    }
    vkFreeCommandBuffers(dev, cmdpool, 1, &cmd);
    return 0;
fail:
    vkFreeCommandBuffers(dev, cmdpool, 1, &cmd);
    ps2_log("vk: requested readback failed");
    return -1;
}

void ps2_vk_statecap(const char *dir) {
    char p[400];
    u32 ti;
    FILE *f;

    if (!vk_ready) return;
    pthread_mutex_lock(&list_lock);
    while (!frame_done && renderer_running > 0 && !window_closed)
        pthread_cond_wait(&list_cv, &list_lock);
    pthread_mutex_lock(&gpu_lock);
    if (readback_targets(1) != 0) {
        pthread_mutex_unlock(&gpu_lock);
        pthread_mutex_unlock(&list_lock);
        return;
    }

    snprintf(p, sizeof p, "%s/vk.txt", dir);
    f = fopen(p, "w");
    if (f) {
        fprintf(f, "# Renderer state at the frame after the snapshot was asked\n"
                   "# for.  Every live target is also dumped as\n"
                   "# rt_<slot>_<w>x<h>.ppm (P6, top-down).  `displayed` marks\n"
                   "# the one the DISPLAY registers were selecting.\n\n");
        fprintf(f, "targets %ux%u at %ux  readback %ux%u  displayed slot %u\n",
                rt_w, rt_h, rt_scale, read_w, read_h, read_slot);
        fprintf(f, "present region x=%u y=%u %ux%u\n\n",
                present_x, present_y, present_w, present_h);
        fprintf(f, "== target slots ==\n");
        for (ti = 0; ti < RT_SLOTS; ti++)
            if (rts[ti].created)
                fprintf(f, "  slot %-2u  created%s\n", ti,
                        ti == read_slot ? "   <- displayed" : "");
        fclose(f);
    }

    for (ti = 0; ti < RT_SLOTS; ti++) {
        if (!rts[ti].created) continue;
        snprintf(p, sizeof p, "%s/rt_%02u_%ux%u.ppm", dir, ti, read_w, read_h);
        write_ppm(p, (const u8 *)read_ptr + read_off[ti], 0, 0, read_w, read_h);
    }

    if (depth_ptr && depth_w) {
        const float *d = (const float *)depth_ptr;
        u32 n = depth_w * depth_h, k;
        float lo = 1e30f, hi = -1e30f;
        for (k = 0; k < n; k++) { if (d[k] < lo) lo = d[k]; if (d[k] > hi) hi = d[k]; }
        snprintf(p, sizeof p, "%s/depth_%ux%u.pgm", dir, depth_w, depth_h);
        f = fopen(p, "wb");
        if (f) {
            float span = (hi > lo) ? (hi - lo) : 1.0f;
            fprintf(f, "P5\n%u %u\n255\n", depth_w, depth_h);
            for (k = 0; k < n; k++) {
                int b = (int)((d[k] - lo) / span * 255.0f + 0.5f);
                fputc(b < 0 ? 0 : b > 255 ? 255 : b, f);
            }
            fclose(f);
        }
    }
    pthread_mutex_unlock(&gpu_lock);
    pthread_mutex_unlock(&list_lock);
}

int ps2_vk_screenshot(const char *path) {
    FILE *fp;
    const u8 *px = (const u8 *)read_ptr;
    u32 x, y, w, h, ox, oy;
    if (!vk_ready) return -1;
    pthread_mutex_lock(&list_lock);
    pthread_mutex_lock(&gpu_lock);
    if (readback_targets(getenv("PS2_DUMP_RTS") != NULL) != 0) {
        pthread_mutex_unlock(&gpu_lock);
        pthread_mutex_unlock(&list_lock);
        return -1;
    }
    if (swap_ptr && swap_w && getenv("PS2_DUMP_SWAP")) {
        u32 sw2 = read_w;
        read_w = swap_w;
        if (write_ppm("ps2_swapchain.ppm", (const u8 *)swap_ptr, 0, 0,
                      swap_w, swap_h) == 0)
            ps2_log("vk: swapchain written to ps2_swapchain.ppm (%ux%u)",
                    swap_w, swap_h);
        read_w = sw2;
    }
    if (depth_ptr && depth_w && want_depth_dump()) {
        const float *d = (const float *)depth_ptr;
        float lo = 1e30f, hi = -1e30f;
        u32 n = depth_w * depth_h, k;
        FILE *dp;
        for (k = 0; k < n; k++) { if (d[k] < lo) lo = d[k]; if (d[k] > hi) hi = d[k]; }
        ps2_log("vk: depth buffer of target 0 spans %.6f .. %.6f", (double)lo, (double)hi);
        dp = fopen("ps2_depth.pgm", "wb");
        if (dp) {
            float span = (hi > lo) ? (hi - lo) : 1.0f;
            fprintf(dp, "P5\n%u %u\n255\n", depth_w, depth_h);
            for (k = 0; k < n; k++) {
                float v = (d[k] - lo) / span;
                int b = (int)(v * 255.0f + 0.5f);
                fputc(b < 0 ? 0 : b > 255 ? 255 : b, dp);
            }
            fclose(dp);
            ps2_log("vk: depth written to ps2_depth.pgm (%ux%u)", depth_w, depth_h);
        }
    }
    if (getenv("PS2_DUMP_RTS")) {
        u32 ti;
        for (ti = 0; ti < RT_SLOTS; ti++) {
            char nm[256];
            if (!rts[ti].created) continue;
            snprintf(nm, sizeof nm, "ps2_rt%u.ppm", ti);
            if (write_ppm(nm, (const u8 *)read_ptr + read_off[ti],
                          0, 0, read_w, read_h) == 0)
                ps2_log("vk: target %u written to %s (%ux%u)%s", ti, nm,
                        read_w, read_h, ti == read_slot ? "  <- displayed" : "");
            if (getenv("PS2_DUMP_ALPHA")) {
                snprintf(nm, sizeof nm, "ps2_rt%u_alpha.pgm", ti);
                write_alpha_pgm(nm, (const u8 *)read_ptr + read_off[ti],
                                read_w, read_h);
            }
        }
    }
    px = (const u8 *)read_ptr + read_off[read_slot];
    ox = present_x * rt_scale;
    oy = present_y * rt_scale;
    if (getenv("PS2_FULL_RT")) { w = read_w; h = read_h; ox = oy = 0; }
    else {
        u32 pw = present_w * rt_scale, ph = present_h * rt_scale;
        w = pw && pw <= read_w ? pw : read_w;
        h = ph && ph <= read_h ? ph : read_h;
        if (ox + w > read_w) ox = read_w - w;
        if (oy + h > read_h) oy = read_h - h;
    }
    fp = fopen(path, "wb");
    if (!fp) {
        pthread_mutex_unlock(&gpu_lock);
        pthread_mutex_unlock(&list_lock);
        return -1;
    }
    fprintf(fp, "P6\n%u %u\n255\n", w, h);
    for (y = 0; y < h; y++) {
        const u8 *row = px + (size_t)(y + oy) * read_w * 4 + (size_t)ox * 4;
        for (x = 0; x < w; x++) {
            fputc(row[x * 4 + 0], fp);
            fputc(row[x * 4 + 1], fp);
            fputc(row[x * 4 + 2], fp);
        }
    }
    fclose(fp);
    ps2_log("vk: frame written to %s (%ux%u)", path, w, h);
    pthread_mutex_unlock(&gpu_lock);
    pthread_mutex_unlock(&list_lock);
    return 0;
}

void ps2_video_shutdown(void) {
    if (!renderer_running) return;
    pthread_mutex_lock(&list_lock);
    renderer_running = -1;
    pthread_cond_broadcast(&list_cv);
    pthread_mutex_unlock(&list_lock);
    pthread_join(renderer_thread, NULL);
    if (dev) vkDeviceWaitIdle(dev);
}

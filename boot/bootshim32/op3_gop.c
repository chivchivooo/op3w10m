/* Native OnePlus 3 Simple Framebuffer EFI_GRAPHICS_OUTPUT_PROTOCOL (GOP).
 * Replaces HP Elite x3 DisplayDxe entry point.
 * On first SetMode/Blt (when UEFI GraphicsConsoleDxe or bootarm.efi takes over),
 * converts OP3's active MDSS MDP5 pipe from LK's 24-bit RGB888 to native 32-bit
 * XRGB8888 (BGRX8888, 1080x1920, stride 4320, 0x83400000) and arms PP0 hardware
 * auto-refresh (60 Hz) so both GOP->Blt() and direct FrameBufferBase writes
 * (bootarm.efi, winload.efi, Windows BasicDisplay.sys after ExitBootServices)
 * render live to the Samsung S6E3FA3 command-mode AMOLED panel.
 */
#include <stdint.h>
#include "op3_oobe_zoom.h"

#define EFI_SUCCESS           0x00000000U
#define EFI_INVALID_PARAMETER 0x80000002U
#define EFI_UNSUPPORTED       0x80000003U
#define EFI_OUT_OF_RESOURCES  0x80000009U

#define OP3_DISPLAY_RES_BASE  0x83400000U
#ifdef OP3_GOP_OOBE_ZOOM
#define OP3_FB_BASE           OP3_ZOOM_FB_BASE
#define OP3_SCANOUT_BASE      OP3_ZOOM_SCANOUT_BASE
#define OP3_SCANOUT_WIDTH     OP3_ZOOM_WIDTH
#define OP3_SCANOUT_HEIGHT    OP3_ZOOM_HEIGHT
#define OP3_SCANOUT_STRIDE    OP3_ZOOM_STRIDE
#else
#define OP3_FB_BASE           OP3_DISPLAY_RES_BASE
#define OP3_SCANOUT_BASE      OP3_FB_BASE
#define OP3_SCANOUT_WIDTH     OP3_FB_WIDTH
#define OP3_SCANOUT_HEIGHT    OP3_FB_HEIGHT
#define OP3_SCANOUT_STRIDE    OP3_FB_STRIDE32
#endif
#define OP3_PANEL_WIDTH       1080U
#define OP3_PANEL_HEIGHT      1920U
#if defined(OP3_GOP_1440P) || defined(OP3_GOP_TEST_WIDTH)
#ifdef OP3_GOP_OOBE_ZOOM
#define OP3_FB_RES_SIZE       OP3_ZOOM_RES_BYTES
#else
#define OP3_FB_RES_SIZE       0x01000000U
#endif
#if defined(OP3_GOP_1440P)
#define OP3_FB_WIDTH          1440U
#define OP3_FB_HEIGHT         2560U
#else
#define OP3_FB_WIDTH          OP3_GOP_TEST_WIDTH
#define OP3_FB_HEIGHT         OP3_GOP_TEST_HEIGHT
#endif
#define OP3_QSEED2_SCALE      1
#if defined(OP3_GOP_DECIMATE) || defined(OP3_GOP_OOBE_ZOOM)
#define OP3_QSEED2_CFG        0x00055503U /* Bilinear upscale on COMP0 (G), COMP1_2 (B/R) and COMP3 (A). */
#else
#define OP3_QSEED2_CFG        0x000AAA03U /* SCALEX|SCALEY + COMP0/1_2/3=PCMN(2) downscale */
#endif
#elif defined(OP3_GOP_720P)
#define OP3_FB_RES_SIZE       0x00C00000U
#define OP3_FB_WIDTH          720U
#define OP3_FB_HEIGHT         1280U
#define OP3_QSEED2_SCALE      1
#define OP3_QSEED2_CFG        0x00055503U /* SCALEX|SCALEY + COMP0/1_2/3=BIL(1) upscale */
#else
#define OP3_FB_RES_SIZE       0x00C00000U
#define OP3_FB_WIDTH          1080U
#define OP3_FB_HEIGHT         1920U
#define OP3_QSEED2_SCALE      0
#endif
#define OP3_FB_STRIDE32       (OP3_FB_WIDTH * 4U)
#define OP3_FB_SIZE32         (OP3_FB_STRIDE32 * OP3_FB_HEIGHT)
#ifdef OP3_GOP_DECIMATE
#define OP3_DECIMATION_SHIFT  1U
#define OP3_DECIMATION_CFG    0x00000101U /* Fetch alternate pixels and lines. */
#else
#define OP3_DECIMATION_SHIFT  0U
#define OP3_DECIMATION_CFG    0U
#endif
#define OP3_QSEED2_WIDTH      (OP3_SCANOUT_WIDTH >> OP3_DECIMATION_SHIFT)
#define OP3_QSEED2_HEIGHT     (OP3_SCANOUT_HEIGHT >> OP3_DECIMATION_SHIFT)
#define OP3_QSEED2_STEP_X     ((uint32_t)(((uint64_t)OP3_QSEED2_WIDTH << 21) / OP3_PANEL_WIDTH))
#define OP3_QSEED2_STEP_Y     ((uint32_t)(((uint64_t)OP3_QSEED2_HEIGHT << 21) / OP3_PANEL_HEIGHT))

_Static_assert(OP3_FB_BASE - OP3_DISPLAY_RES_BASE + OP3_FB_SIZE32 <= OP3_FB_RES_SIZE,
               "GOP buffer must fit in Display Reserved");
#ifdef OP3_GOP_OOBE_ZOOM
_Static_assert(OP3_SCANOUT_BASE + OP3_SCANOUT_STRIDE * OP3_SCANOUT_HEIGHT <= OP3_FB_BASE,
               "GOP and scanout buffers must not overlap");
#endif

#define MDSS_BASE             0x00900000U
#define MDP_INTR_STATUS       ((volatile uint32_t *)0x00901014U)
#define MDP_INTR_CLEAR        ((volatile uint32_t *)0x00901018U)
#define MDP_PP0_DONE          0x00000100U

#define MDP_CTL0_BASE         0x00902000U
#define CTL_LAYER(lm)         ((lm) * 4U)
#define CTL_OP_MODE           0x14U
#define CTL_FLUSH             0x18U
#define CTL_START             0x1CU
#define CTL_OP_CMD_MODE       (1U << 17)

#define SSPP_SRC_SIZE         0x00U
#define SSPP_SRC_IMG_SIZE     0x04U
#define SSPP_SRC_XY           0x08U
#define SSPP_OUT_SIZE         0x0CU
#define SSPP_OUT_XY           0x10U
#define SSPP_SRC0_ADDR        0x14U
#define SSPP_SRC_STRIDE_A     0x24U
#define SSPP_SRC_SW_STATUS    0x2CU
#define SSPP_SRC_FORMAT       0x30U
#define SSPP_SRC_UNPACK       0x34U
#define SSPP_SRC_OP_MODE      0x38U
#define SSPP_DECIMATION       0xB4U
#define SSPP_SW_PIX_EXT_0     0x100U
#define SSPP_SW_PIX_EXT_1_2   0x110U
#define SSPP_SW_PIX_EXT_3     0x120U
#define SSPP_SCALE_CONFIG     0x204U
#define SSPP_PHASE_STEP_X     0x210U
#define SSPP_PHASE_STEP_Y     0x214U
#define SSPP_CR_PHASE_STEP_X  0x218U
#define SSPP_CR_PHASE_STEP_Y  0x21CU
#define SSPP_INIT_PHASE_X     0x220U
#define SSPP_INIT_PHASE_Y     0x224U
#define SRC_FORMAT_XRGB8888   0x000236FFU
#define SRC_UNPACK_BGRX       0x03020001U
#define SRC_OP_SW_PIX_EXT     0x80000000U

#define MDP_PP0_BASE          0x00971000U
#define PP_TEAR_CHECK_EN      0x00U
#define PP_SYNC_CONFIG_VSYNC  0x04U
#define PP_SYNC_CONFIG_HEIGHT 0x08U
#define PP_SYNC_WRCOUNT       0x0CU
#define PP_VSYNC_INIT_VAL     0x10U
#define PP_SYNC_THRESH        0x18U
#define PP_START_POS          0x1CU
#define PP_RD_PTR_IRQ         0x20U
#define PP_AUTOREFRESH_CONFIG 0x30U

#define SEC_EXT     __attribute__((section(".dxe_ext.text")))
#define SEC_EXT_RO  __attribute__((section(".dxe_ext.rodata")))
#define SEC_EXT_RW  __attribute__((section(".dxe_ext.data")))

extern volatile uint32_t sec_fb_draw;
extern void dxe_log_record(const char *line);

typedef struct {
    uint32_t d1;
    uint16_t d2;
    uint16_t d3;
    uint8_t  d4[8];
} efi_guid_t;

typedef struct {
    uint32_t red_mask;
    uint32_t green_mask;
    uint32_t blue_mask;
    uint32_t reserved_mask;
} efi_pixel_bitmask_t;

typedef struct {
    uint32_t version;
    uint32_t horizontal_resolution;
    uint32_t vertical_resolution;
    uint32_t pixel_format; /* 1 = PixelBlueGreenRedReserved8BitPerColor */
    efi_pixel_bitmask_t pixel_information;
    uint32_t pixels_per_scan_line;
} efi_gop_mode_info_t;

typedef struct {
    uint32_t max_mode;
    uint32_t mode;
    efi_gop_mode_info_t *info;
    uint32_t size_of_info;
    uint64_t frame_buffer_base;
    uint32_t frame_buffer_size;
} efi_gop_mode_t;

typedef struct {
    uint8_t blue;
    uint8_t green;
    uint8_t red;
    uint8_t reserved;
} efi_gop_blt_pixel_t;

typedef struct efi_gop_s efi_gop_t;

typedef uint32_t (*efi_gop_query_mode_fn)(
    efi_gop_t *self,
    uint32_t mode_number,
    uint32_t *size_of_info,
    efi_gop_mode_info_t **info
);

typedef uint32_t (*efi_gop_set_mode_fn)(
    efi_gop_t *self,
    uint32_t mode_number
);

typedef uint32_t (*efi_gop_blt_fn)(
    efi_gop_t *self,
    efi_gop_blt_pixel_t *blt_buffer,
    uint32_t blt_operation,
    uint32_t src_x,
    uint32_t src_y,
    uint32_t dst_x,
    uint32_t dst_y,
    uint32_t width,
    uint32_t height,
    uint32_t delta
);

struct efi_gop_s {
    efi_gop_query_mode_fn query_mode;
    efi_gop_set_mode_fn   set_mode;
    efi_gop_blt_fn        blt;
    efi_gop_mode_t       *mode;
};

typedef uint32_t (*efi_allocate_pool_fn)(uint32_t pool_type, uint32_t size, void **buffer);
typedef uint32_t (*efi_install_multi_proto_fn)(void **handle, ...);

typedef struct __attribute__((packed)) {
    uint8_t  type;
    uint8_t  sub_type;
    uint16_t length;
    efi_guid_t guid;
    uint8_t  end_type;
    uint8_t  end_sub_type;
    uint16_t end_length;
} op3_vendor_dp_t;

static const efi_guid_t g_gop_guid SEC_EXT_RO = {
    0x9042A9DEU, 0x23DCU, 0x4A38U,
    { 0x96U, 0xFBU, 0x7AU, 0xDEU, 0xD0U, 0x80U, 0x51U, 0x6AU }
};

static const efi_guid_t g_dp_guid SEC_EXT_RO = {
    0x09576E91U, 0x6D3FU, 0x11D2U,
    { 0x8EU, 0x39U, 0x00U, 0xA0U, 0xC9U, 0x69U, 0x72U, 0x3BU }
};

static const op3_vendor_dp_t g_vendor_dp SEC_EXT_RO = {
    0x01U, 0x04U, 20U,
    { 0x9042A9DEU, 0x23DCU, 0x4A38U,
      { 0x96U, 0xFBU, 0x7AU, 0xDEU, 0xD0U, 0x80U, 0x51U, 0x6AU } },
    0x7FU, 0xFFU, 4U
};

static const uint32_t g_pipe_offs[10] SEC_EXT_RO = {
    0x05000U, 0x07000U, 0x09000U, 0x0B000U, /* VIG0..3 */
    0x15000U, 0x17000U, 0x19000U, 0x1B000U, /* RGB0..3 */
    0x25000U, 0x27000U                      /* DMA0..1 */
};

static const uint32_t g_pipe_flush[10] SEC_EXT_RO = {
    (1U << 0),  (1U << 1),  (1U << 2),  (1U << 18),
    (1U << 3),  (1U << 4),  (1U << 5),  (1U << 19),
    (1U << 11), (1U << 12)
};

#if defined(OP3_GOP_1440P)
static const char msg_gop_ok[]   SEC_EXT_RO = "OP3 GOP INSTALLED (1440X2560->1080P)";
static const char msg_32bpp[]    SEC_EXT_RO = "OP3 MDP5 1440P QSEED2 + PP0 AUTO ON";
#elif defined(OP3_GOP_TEST_WIDTH)
static const char msg_gop_ok[]   SEC_EXT_RO = "OP3 GOP INSTALLED (TEST MODE->1080P)";
static const char msg_32bpp[]    SEC_EXT_RO = "OP3 MDP5 TEST MODE QSEED2 + PP0 AUTO ON";
#elif defined(OP3_GOP_720P)
static const char msg_gop_ok[]   SEC_EXT_RO = "OP3 GOP INSTALLED (720X1280->1080P)";
static const char msg_32bpp[]    SEC_EXT_RO = "OP3 MDP5 720P QSEED2 + PP0 AUTO ON";
#else
static const char msg_gop_ok[]   SEC_EXT_RO = "OP3 GOP INSTALLED (1080X1920 32BPP)";
static const char msg_32bpp[]    SEC_EXT_RO = "OP3 MDP5 32BPP + PP0 AUTOREFRESH ON";
#endif
static const char msg_gop_fail[] SEC_EXT_RO = "OP3 GOP INSTALL FAILED";

static uint8_t *g_bs SEC_EXT_RW = 0;
static void *g_gop_handle SEC_EXT_RW = 0;
static uint32_t g_mdp32_ready SEC_EXT_RW = 0;
static uint32_t g_autorefresh_on SEC_EXT_RW = 0;

static efi_gop_mode_info_t g_mode_info SEC_EXT_RW = {
    0U,
    OP3_FB_WIDTH,
    OP3_FB_HEIGHT,
    1U, /* PixelBlueGreenRedReserved8BitPerColor */
    { 0U, 0U, 0U, 0U },
    OP3_FB_WIDTH
};

static efi_gop_mode_t g_mode SEC_EXT_RW = {
    1U,
    0U,
    &g_mode_info,
    sizeof(efi_gop_mode_info_t),
    (uint64_t)OP3_FB_BASE,
    OP3_FB_SIZE32
};

static inline void mmio_w32(uint32_t addr, uint32_t val) {
    *(volatile uint32_t *)addr = val;
}

static inline uint32_t mmio_r32(uint32_t addr) {
    return *(volatile uint32_t *)addr;
}

static SEC_EXT void gop_clean_rows32(uint32_t y, uint32_t h) {
    if (y >= OP3_FB_HEIGHT || h == 0U) {
        return;
    }
    if (y + h > OP3_FB_HEIGHT) {
        h = OP3_FB_HEIGHT - y;
    }
    uint32_t start = (OP3_FB_BASE + y * OP3_FB_STRIDE32) & ~63U;
    uint32_t end   = OP3_FB_BASE + (y + h) * OP3_FB_STRIDE32;
    for (uint32_t a = start; a < end; a += 64U) {
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static SEC_EXT void gop_wait_pp0_and_kick(void) {
    for (uint32_t i = 0; i < 0x100000U; i++) {
        if ((*MDP_INTR_STATUS & MDP_PP0_DONE) != 0U) {
            break;
        }
    }
    *MDP_INTR_CLEAR = MDP_PP0_DONE;
    __asm__ volatile("dsb sy" ::: "memory");
    mmio_w32(MDP_CTL0_BASE + CTL_START, 1U);
    __asm__ volatile("dsb sy" ::: "memory");
}

static SEC_EXT void gop_ensure_32bpp(void) {
    if (g_mdp32_ready) {
        return;
    }
    g_mdp32_ready = 1U;
    sec_fb_draw = 0U;

    uint32_t flush_mask = 0U;
    for (uint32_t i = 0; i < 10U; i++) {
        uint32_t pipe = MDSS_BASE + g_pipe_offs[i];
        uint32_t addr = mmio_r32(pipe + SSPP_SRC0_ADDR);
        uint32_t fmt  = mmio_r32(pipe + SSPP_SRC_FORMAT);
        uint32_t stride = mmio_r32(pipe + SSPP_SRC_STRIDE_A) & 0xFFFFU;
        uint32_t cpp = ((fmt >> 9) & 3U) + 1U;
        if (addr < OP3_DISPLAY_RES_BASE || addr >= OP3_DISPLAY_RES_BASE + OP3_FB_RES_SIZE) {
            continue;
        }
        if (cpp != 3U || stride == 0U) {
            continue;
        }
        uint32_t new_stride = OP3_SCANOUT_STRIDE;
        mmio_w32(pipe + SSPP_SRC0_ADDR, OP3_SCANOUT_BASE);
        mmio_w32(pipe + SSPP_SRC_STRIDE_A, (mmio_r32(pipe + SSPP_SRC_STRIDE_A) & 0xFFFF0000U) | new_stride);
        mmio_w32(pipe + SSPP_SRC_FORMAT, SRC_FORMAT_XRGB8888);
        mmio_w32(pipe + SSPP_SRC_UNPACK, SRC_UNPACK_BGRX);
#if OP3_QSEED2_SCALE
        if (i < 8U) {
            /* VIG0..3 / RGB0..3: MSM8996 MDP5 v1.7 QSEED2 scaling to 1080x1920 panel
             * matching Linux drivers/gpu/drm/msm/disp/mdp5/mdp5_plane.c (mdp5_hwpipe_mode_set). */
            uint32_t src_dim = (OP3_SCANOUT_HEIGHT << 16) | OP3_SCANOUT_WIDTH;
            uint32_t out_dim = (OP3_PANEL_HEIGHT << 16) | OP3_PANEL_WIDTH;
            uint32_t req_dim = ((OP3_QSEED2_HEIGHT + 1U) << 16) | (OP3_QSEED2_WIDTH + 1U);
            mmio_w32(pipe + SSPP_SRC_IMG_SIZE, src_dim);
            mmio_w32(pipe + SSPP_SRC_SIZE, src_dim);
            mmio_w32(pipe + SSPP_SRC_XY, 0U);
            mmio_w32(pipe + SSPP_OUT_SIZE, out_dim);
            mmio_w32(pipe + SSPP_OUT_XY, 0U);
            mmio_w32(pipe + SSPP_SRC_OP_MODE, SRC_OP_SW_PIX_EXT);
            mmio_w32(pipe + SSPP_SRC_SW_STATUS, 0U);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_0 + 0U, 0x00010000U);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_0 + 4U, 0x00010000U);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_0 + 8U, req_dim);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_1_2 + 0U, 0x00010000U);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_1_2 + 4U, 0x00010000U);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_1_2 + 8U, req_dim);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_3 + 0U, 0x00010000U);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_3 + 4U, 0x00010000U);
            mmio_w32(pipe + SSPP_SW_PIX_EXT_3 + 8U, req_dim);
            mmio_w32(pipe + SSPP_DECIMATION, OP3_DECIMATION_CFG);
            mmio_w32(pipe + SSPP_PHASE_STEP_X, OP3_QSEED2_STEP_X);
            mmio_w32(pipe + SSPP_PHASE_STEP_Y, OP3_QSEED2_STEP_Y);
            mmio_w32(pipe + SSPP_CR_PHASE_STEP_X, OP3_QSEED2_STEP_X);
            mmio_w32(pipe + SSPP_CR_PHASE_STEP_Y, OP3_QSEED2_STEP_Y);
            mmio_w32(pipe + SSPP_INIT_PHASE_X, 0U);
            mmio_w32(pipe + SSPP_INIT_PHASE_Y, 0U);
            mmio_w32(pipe + SSPP_SCALE_CONFIG, OP3_QSEED2_CFG);
        }
#endif
        flush_mask |= g_pipe_flush[i];
    }

    /* Zero full 32-bit framebuffer to black */
    uint32_t *fb = (uint32_t *)OP3_FB_BASE;
    for (uint32_t i = 0; i < OP3_FB_WIDTH * OP3_FB_HEIGHT; i++) {
        fb[i] = 0U;
        __asm__ volatile("" ::: "memory");
    }
    gop_clean_rows32(0U, OP3_FB_HEIGHT);
#ifdef OP3_GOP_OOBE_ZOOM
    // LK's splash can remain in the scanout buffer until the guard starts.
    volatile uint32_t *scanout = (volatile uint32_t *)OP3_SCANOUT_BASE;
    for (uint32_t i = 0; i < (OP3_SCANOUT_STRIDE / 4U) * OP3_SCANOUT_HEIGHT; ++i) {
        scanout[i] = 0U;
    }
    uint32_t s_start = OP3_SCANOUT_BASE & ~63U;
    uint32_t s_end   = OP3_SCANOUT_BASE + OP3_SCANOUT_STRIDE * OP3_SCANOUT_HEIGHT;
    for (uint32_t a = s_start; a < s_end; a += 64U) {
        __asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(a) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
#endif

    if (flush_mask != 0U) {
#ifdef OP3_GUARD_PANEL_KICK
        /* When the reserved CPU panel-kick guard owns CTL0_START, keep PP0 hardware
         * auto-refresh disabled so manual CTL_START never collides with 60 Hz auto-refresh. */
        mmio_w32(MDP_PP0_BASE + PP_AUTOREFRESH_CONFIG, 0U);
        mmio_w32(MDP_PP0_BASE + PP_TEAR_CHECK_EN, 0U);
        __asm__ volatile("dsb sy" ::: "memory");
#endif
        mmio_w32(MDP_CTL0_BASE + CTL_FLUSH, flush_mask);
        __asm__ volatile("dsb sy" ::: "memory");
        gop_wait_pp0_and_kick();

        /* Wait for the 32bpp flush frame to finish */
        for (uint32_t i = 0; i < 0x100000U; i++) {
            if ((*MDP_INTR_STATUS & MDP_PP0_DONE) != 0U) {
                break;
            }
        }

#ifndef OP3_GUARD_PANEL_KICK
        /* Arm PP0 hardware auto-refresh (60 Hz) so direct FrameBufferBase writes
         * keep refreshing the command-mode AMOLED panel even after ExitBootServices. */
        if ((mmio_r32(MDP_PP0_BASE + PP_TEAR_CHECK_EN) & 1U) == 0U) {
            uint32_t vclks_per_line = 166U; /* 19200000 / (60 * 1920) */
            mmio_w32(MDP_PP0_BASE + PP_TEAR_CHECK_EN, 0U);
            mmio_w32(MDP_PP0_BASE + PP_SYNC_CONFIG_VSYNC, (1U << 19) | vclks_per_line);
            mmio_w32(MDP_PP0_BASE + PP_SYNC_CONFIG_HEIGHT, 0xFFF0U);
            mmio_w32(MDP_PP0_BASE + PP_VSYNC_INIT_VAL, OP3_PANEL_HEIGHT);
            mmio_w32(MDP_PP0_BASE + PP_RD_PTR_IRQ, OP3_PANEL_HEIGHT + 1U);
            mmio_w32(MDP_PP0_BASE + PP_START_POS, OP3_PANEL_HEIGHT);
            mmio_w32(MDP_PP0_BASE + PP_SYNC_THRESH, (4U << 16) | 4U);
            mmio_w32(MDP_PP0_BASE + PP_SYNC_WRCOUNT, 0U);
            mmio_w32(MDP_PP0_BASE + PP_TEAR_CHECK_EN, 1U);
        }
        mmio_w32(MDP_PP0_BASE + PP_AUTOREFRESH_CONFIG, (1U << 31) | 1U);
        __asm__ volatile("dsb sy" ::: "memory");
        *MDP_INTR_CLEAR = MDP_PP0_DONE;
        __asm__ volatile("dsb sy" ::: "memory");
        mmio_w32(MDP_CTL0_BASE + CTL_START, 1U);
        __asm__ volatile("dsb sy" ::: "memory");
        g_autorefresh_on = 1U;
#endif
        dxe_log_record(msg_32bpp);
    }
}

static SEC_EXT uint32_t op3_gop_query_mode(
    efi_gop_t *self,
    uint32_t mode_number,
    uint32_t *size_of_info,
    efi_gop_mode_info_t **info
) {
    (void)self;
    if (!size_of_info || !info || mode_number != 0U) {
        return EFI_INVALID_PARAMETER;
    }
    efi_allocate_pool_fn alloc_pool =
        *(efi_allocate_pool_fn *)(g_bs + 0x2CU);
    void *buf = 0;
    uint32_t st = alloc_pool(4U /* EfiBootServicesData */, sizeof(efi_gop_mode_info_t), &buf);
    if (st != EFI_SUCCESS || !buf) {
        return EFI_OUT_OF_RESOURCES;
    }
    const uint8_t *src = (const uint8_t *)&g_mode_info;
    uint8_t *dst = (uint8_t *)buf;
    for (uint32_t i = 0; i < sizeof(efi_gop_mode_info_t); i++) {
        dst[i] = src[i];
        __asm__ volatile("" ::: "memory");
    }
    *size_of_info = sizeof(efi_gop_mode_info_t);
    *info = (efi_gop_mode_info_t *)buf;
    return EFI_SUCCESS;
}

static SEC_EXT uint32_t op3_gop_set_mode(efi_gop_t *self, uint32_t mode_number) {
    (void)self;
    if (mode_number != 0U) {
        return EFI_UNSUPPORTED;
    }
    gop_ensure_32bpp();
    uint32_t *fb = (uint32_t *)OP3_FB_BASE;
    for (uint32_t i = 0; i < OP3_FB_WIDTH * OP3_FB_HEIGHT; i++) {
        fb[i] = 0U;
        __asm__ volatile("" ::: "memory");
    }
    gop_clean_rows32(0U, OP3_FB_HEIGHT);
    if (!g_autorefresh_on) {
        gop_wait_pp0_and_kick();
    }
    return EFI_SUCCESS;
}

static SEC_EXT uint32_t op3_gop_blt(
    efi_gop_t *self,
    efi_gop_blt_pixel_t *blt_buffer,
    uint32_t blt_operation,
    uint32_t src_x,
    uint32_t src_y,
    uint32_t dst_x,
    uint32_t dst_y,
    uint32_t width,
    uint32_t height,
    uint32_t delta
) {
    (void)self;
    if (blt_operation >= 4U) {
        return EFI_INVALID_PARAMETER;
    }
    if (width == 0U || height == 0U) {
        return EFI_SUCCESS;
    }
    gop_ensure_32bpp();
    if (delta == 0U) {
        delta = width * 4U;
    }

    uint32_t *fb = (uint32_t *)OP3_FB_BASE;
    if (blt_operation == 0U) {
        /* EfiBltVideoFill */
        if (!blt_buffer || dst_x + width > OP3_FB_WIDTH || dst_y + height > OP3_FB_HEIGHT) {
            return EFI_INVALID_PARAMETER;
        }
        uint32_t px = *(const uint32_t *)&blt_buffer[0] & 0x00FFFFFFU;
        for (uint32_t y = 0; y < height; y++) {
            uint32_t *row = fb + (dst_y + y) * OP3_FB_WIDTH + dst_x;
            for (uint32_t x = 0; x < width; x++) {
                row[x] = px;
            }
        }
        gop_clean_rows32(dst_y, height);
        if (!g_autorefresh_on) {
            gop_wait_pp0_and_kick();
        }
        return EFI_SUCCESS;
    }

    if (blt_operation == 1U) {
        /* EfiBltVideoToBltBuffer */
        if (!blt_buffer || src_x + width > OP3_FB_WIDTH || src_y + height > OP3_FB_HEIGHT) {
            return EFI_INVALID_PARAMETER;
        }
        for (uint32_t y = 0; y < height; y++) {
            const uint32_t *srow = fb + (src_y + y) * OP3_FB_WIDTH + src_x;
            uint32_t *drow =
                (uint32_t *)((uint8_t *)blt_buffer + (dst_y + y) * delta) + dst_x;
            for (uint32_t x = 0; x < width; x++) {
                drow[x] = srow[x] & 0x00FFFFFFU;
            }
        }
        return EFI_SUCCESS;
    }

    if (blt_operation == 2U) {
        /* EfiBltBufferToVideo */
        if (!blt_buffer || dst_x + width > OP3_FB_WIDTH || dst_y + height > OP3_FB_HEIGHT) {
            return EFI_INVALID_PARAMETER;
        }
        for (uint32_t y = 0; y < height; y++) {
            const uint32_t *srow =
                (const uint32_t *)((const uint8_t *)blt_buffer + (src_y + y) * delta) + src_x;
            uint32_t *drow = fb + (dst_y + y) * OP3_FB_WIDTH + dst_x;
            for (uint32_t x = 0; x < width; x++) {
                drow[x] = srow[x] & 0x00FFFFFFU;
            }
        }
        gop_clean_rows32(dst_y, height);
        if (!g_autorefresh_on) {
            gop_wait_pp0_and_kick();
        }
        return EFI_SUCCESS;
    }

    /* blt_operation == 3U: EfiBltVideoToVideo (handle overlapping scroll) */
    if (src_x + width > OP3_FB_WIDTH || src_y + height > OP3_FB_HEIGHT ||
        dst_x + width > OP3_FB_WIDTH || dst_y + height > OP3_FB_HEIGHT) {
        return EFI_INVALID_PARAMETER;
    }
    if (dst_y <= src_y) {
        for (uint32_t y = 0; y < height; y++) {
            const uint32_t *s = fb + (src_y + y) * OP3_FB_WIDTH + src_x;
            uint32_t *d       = fb + (dst_y + y) * OP3_FB_WIDTH + dst_x;
            for (uint32_t x = 0; x < width; x++) {
                d[x] = s[x];
                __asm__ volatile("" ::: "memory");
            }
        }
    } else {
        for (uint32_t y = height; y > 0U; y--) {
            const uint32_t *s = fb + (src_y + y - 1U) * OP3_FB_WIDTH + src_x;
            uint32_t *d       = fb + (dst_y + y - 1U) * OP3_FB_WIDTH + dst_x;
            for (uint32_t x = 0; x < width; x++) {
                d[x] = s[x];
                __asm__ volatile("" ::: "memory");
            }
        }
    }
    gop_clean_rows32(dst_y, height);
    if (!g_autorefresh_on) {
        gop_wait_pp0_and_kick();
    }
    return EFI_SUCCESS;
}

static efi_gop_t g_gop SEC_EXT_RW = {
    op3_gop_query_mode,
    op3_gop_set_mode,
    op3_gop_blt,
    &g_mode
};

#ifdef OP3_BOOT_TRACE
extern const uint8_t con_font[];
extern uint32_t op3_boot_trace_install(uint8_t *bs);
static const char msg_boot_trace[] SEC_EXT_RO = "OP3 BOOT TRACE READY";
static const char msg_boot_trace_fail[] SEC_EXT_RO = "OP3 BOOT TRACE FAILED";
static const char trace_image_label[] SEC_EXT_RO = "IMAGES=";
static const char trace_value_label[] SEC_EXT_RO = "VALUE=";
static const char trace_digits[] SEC_EXT_RO = "0123456789ABCDEF";

static SEC_EXT void trace_glyph(uint32_t x, uint32_t y, uint32_t glyph) {
    const uint8_t *rows = con_font+(glyph-' ')*8U;
    volatile uint32_t *fb = (volatile uint32_t *)OP3_FB_BASE;
    for (uint32_t j = 0; j < 8U; ++j) {
        for (uint32_t i = 0; i < 8U; ++i) {
            if ((rows[j] & (1U << i)) != 0U) {
                for (uint32_t dy = 0; dy < 4U; ++dy) {
                    for (uint32_t dx = 0; dx < 4U; ++dx) {
                        fb[(y+j*4U+dy)*OP3_FB_WIDTH+x+i*4U+dx] = 0x00909090U;
                    }
                }
            }
        }
    }
}

static SEC_EXT uint32_t trace_text(uint32_t y, const char *line) {
    uint32_t x = 20U;
    for (; *line; ++line, x += 32U) {
        trace_glyph(x, y, (uint8_t)*line);
    }
    return x;
}

static SEC_EXT void trace_hex(uint32_t y, const char *label, uint32_t value) {
    uint32_t x = trace_text(y, label);
    for (uint32_t shift = 32U; shift > 0U; x += 32U) {
        shift -= 4U;
        trace_glyph(x, y, (uint8_t)trace_digits[(value >> shift) & 15U]);
    }
}

SEC_EXT void op3_boot_trace_card(const char *line, uint32_t images, uint32_t value) {
    gop_ensure_32bpp();
    volatile uint32_t *fb = (volatile uint32_t *)OP3_FB_BASE;
    for (uint32_t i = 0; i < OP3_FB_WIDTH*128U; ++i) {
        fb[i] = 0U;
    }
    trace_text(8U, line);
    trace_hex(44U, trace_image_label, images);
    trace_hex(80U, trace_value_label, value);
    gop_clean_rows32(0U, 128U);
    gop_wait_pp0_and_kick();
}

/* Multi-line diagnostic screen: 40 px per row, up to 47 rows. */
SEC_EXT void op3_trace_screen_begin(void) {
    gop_ensure_32bpp();
    volatile uint32_t *fb = (volatile uint32_t *)OP3_FB_BASE;
    for (uint32_t i = 0; i < OP3_FB_WIDTH*OP3_FB_HEIGHT; ++i) {
        fb[i] = 0U;
    }
    for (uint32_t i = OP3_FB_WIDTH*200U; i < OP3_FB_WIDTH*260U; ++i) {
        fb[i] = 0x00FFFFFFU;                 /* white bar: display path check */
    }
    gop_clean_rows32(0U, OP3_FB_HEIGHT);
    gop_wait_pp0_and_kick();
}

SEC_EXT void op3_trace_line(uint32_t row, const char *label, uint32_t value) {
    uint32_t y = 300U+row*40U;
    trace_hex(y, label, value);
    gop_clean_rows32(y, 40U);
    gop_wait_pp0_and_kick();
}

SEC_EXT void op3_trace_screen_end(uint32_t rows) {
    gop_clean_rows32(0U, 300U+rows*40U);
    gop_wait_pp0_and_kick();
}
#endif

SEC_EXT uint32_t op3_gop_entry(void *image_handle, uint8_t *system_table) {
    (void)image_handle;
    if (!system_table) {
        return EFI_INVALID_PARAMETER;
    }
#if defined(OP3_ACPI_AUDIT) || defined(OP3_WINDOWS_ACPI)
    extern void op3_acpi_audit_set_table(const uint8_t *);
    op3_acpi_audit_set_table(system_table);
#endif
    g_bs = *(uint8_t **)(system_table + 60U); /* EFI_SYSTEM_TABLE.BootServices */
    if (!g_bs) {
        return EFI_INVALID_PARAMETER;
    }
    g_gop_handle = 0;
    g_mdp32_ready = 0U;
    g_autorefresh_on = 0U;
    efi_install_multi_proto_fn install_multi =
        *(efi_install_multi_proto_fn *)(g_bs + 0xB0U);
    uint32_t st = install_multi(
        &g_gop_handle,
        &g_gop_guid, &g_gop,
        &g_dp_guid,  &g_vendor_dp,
        (void *)0
    );
    dxe_log_record((st == EFI_SUCCESS) ? msg_gop_ok : msg_gop_fail);
#ifdef OP3_BOOT_TRACE
    if (st == EFI_SUCCESS) {
        dxe_log_record(op3_boot_trace_install(g_bs) ? msg_boot_trace : msg_boot_trace_fail);
    }
#endif
    return st;
}

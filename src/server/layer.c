/* Copyright (C) 2026 ravindu644 <droidcasts@protonmail.com>
 * SPDX-License-Identifier: GPL-3.0-or-later */
/* SurfaceFlinger shows the guest's own memory.
 *
 * Android has no call for that, and its GL and Vulkan drivers do not import
 * foreign dma-bufs. But a buffer is a handle with file descriptors in it, and
 * whoever gets one looks at those. So we let Android allocate one of the same
 * shape, and put the guest's dma-buf into a copy of its handle. */
#include "layer.h"
#include "draw.h"
#include "ring.h"

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/api-level.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "zygone", __VA_ARGS__)
#define FORMAT_BGRA                                                            \
  5 /* HAL_PIXEL_FORMAT_BGRA_8888, the NDK has no name for it */
/* HAL_PIXEL_FORMAT_IMPLEMENTATION_DEFINED: gralloc's handle says what it is. */
#define FORMAT_ANY 0x22
#define FORMAT_RGBX 2  /* AHARDWAREBUFFER_FORMAT_R8G8B8X8_UNORM */
#define METHOD_CLONE 3 /* of AHardwareBuffer_createFromHandle */
/* As wait_fence(): a GPU that takes longer hangs. */
#define FENCE_NS 1000000000ull
#define MAX_LINES 16384

/* android/surface_control.h is C++ only, whatever it says. */
typedef struct ASurfaceControl ASurfaceControl;
typedef struct ASurfaceTransaction ASurfaceTransaction;
typedef struct ASurfaceTransactionStats ASurfaceTransactionStats;
typedef void (*on_complete)(void *context, ASurfaceTransactionStats *stats);
ASurfaceControl *ASurfaceControl_createFromWindow(ANativeWindow *window,
                                                  const char *name);
ASurfaceTransaction *ASurfaceTransaction_create(void);
void ASurfaceTransaction_delete(ASurfaceTransaction *t);
void ASurfaceTransaction_apply(ASurfaceTransaction *t);
void ASurfaceTransaction_setVisibility(ASurfaceTransaction *t,
                                       ASurfaceControl *layer, int8_t show);
void ASurfaceTransaction_setZOrder(ASurfaceTransaction *t,
                                   ASurfaceControl *layer, int32_t z);
void ASurfaceTransaction_setBufferTransparency(ASurfaceTransaction *t,
                                               ASurfaceControl *layer,
                                               int8_t transparency);
void ASurfaceTransaction_setGeometry(ASurfaceTransaction *t,
                                     ASurfaceControl *layer, const ARect *from,
                                     const ARect *to, int32_t transform);
void ASurfaceTransaction_setBuffer(ASurfaceTransaction *t,
                                   ASurfaceControl *layer,
                                   AHardwareBuffer *buffer, int fence);
void ASurfaceTransaction_setOnComplete(ASurfaceTransaction *t, void *context,
                                       on_complete done);
void ASurfaceTransactionStats_getASurfaceControls(
    ASurfaceTransactionStats *stats, ASurfaceControl ***layers, size_t *count);
void ASurfaceTransactionStats_releaseASurfaceControls(ASurfaceControl **layers);
int ASurfaceTransactionStats_getPreviousReleaseFenceFd(
    ASurfaceTransactionStats *stats, ASurfaceControl *layer);
enum { TRANSPARENT = 0, TRANSLUCENT = 1, OPAQUE = 2 };

/* cutils/native_handle.h */
struct handle {
  int version, fds, ints, data[];
};
static const struct handle *(*get_handle)(const AHardwareBuffer *buffer);
static int (*from_handle)(const AHardwareBuffer_Desc *desc,
                          const struct handle *handle, int32_t method,
                          AHardwareBuffer **out);

/* One panel in this process. */
static ANativeWindow *window;
static ASurfaceControl *pixels_layer;
static bool pixels_shown;
/* The guest's pictures, bottom first, one layer each: made when a stack first
 * needs that many. */
static ASurfaceControl *picture_layers[MAX_SHOWN];
static AHardwareBuffer *on_layer[MAX_SHOWN]; /* what each was last given */
/* and which of the guest's pictures that was: a client may draw into a buffer
 * and attach it again, and Android's buffer for it is the same one */
static uint64_t on_serial[MAX_SHOWN];
static int pictures_shown; /* layers the last show() used */
/* Given to a layer we take away. A hidden layer keeps its buffer, and Android
 * gives one back only when another replaces it (surface_control.h, at
 * ASurfaceTransactionStats_getPreviousReleaseFenceFd): with this one the
 * guest's comes back with a fence, as when a picture follows it. */
static AHardwareBuffer *blank;
/* From the bottom: our own pictures, the guest's, then Zygone's own. */
enum {
  Z_PIXELS,
  Z_PICTURES,
  Z_KEYBOARD = Z_PICTURES + MAX_SHOWN,
  Z_CURSOR,
  Z_MENU,
  Z_BUTTON,
  Z_POINTER,
  Z_END
};
static const struct panel *the_panel;

/* Where a rectangle of the turned and zoomed picture is on the glass, below the
 * camera's lines. The touchscreen's way back is in seat.c. */
static ARect on_glass(const struct panel *panel, int x1, int y1, int x2,
                      int y2) {
  const double zoom = (panel->zoom > 0 ? panel->zoom : 100) / 100.0;
  const bool side = panel->turn % 180 != 0;
  /* The glass as the picture sees it: turned. */
  const int w = side ? panel->glass.height : panel->glass.width,
            h = side ? panel->glass.width : panel->glass.height,
            top = panel->top;
  x1 = (int)lround(x1 * zoom);
  y1 = (int)lround(y1 * zoom);
  x2 = (int)lround(x2 * zoom);
  y2 = (int)lround(y2 * zoom);
  switch (panel->turn) {
  case 90:
    return (ARect){h - y2, x1 + top, h - y1, x2 + top};
  case 180:
    return (ARect){w - x2, h - y2 + top, w - x1, h - y1 + top};
  case 270:
    return (ARect){y1, w - x2 + top, y2, w - x1 + top};
  default:
    return (ARect){x1, y1 + top, x2, y2 + top};
  }
}

/* Android's transforms (window.h's NATIVE_WINDOW_TRANSFORM_ROT_*), which turn
 * a picture clockwise. */
static int32_t transform(const struct panel *panel) {
  return panel->turn == 90    ? 4
         : panel->turn == 180 ? 3
         : panel->turn == 270 ? 7
                              : 0;
}

/* Puts the part of from that lands on the panel where to says, and hides the
 * layer when none does. Given a place past the glass's edge, a turned layer was
 * squeezed onto the glass instead of cut, on the A16: a mouse's cursor stopped
 * short of the bottom of a panel turned 90. And a rectangle the wrong way round
 * ends this process (CHECK_VALID_RECT in surface_control.cpp). */
static bool place(ASurfaceTransaction *t, ASurfaceControl *layer,
                  const struct panel *panel, struct rect from, struct rect to,
                  int z) {
  const int x1 = to.x1 < 0 ? 0 : to.x1, y1 = to.y1 < 0 ? 0 : to.y1,
            x2 = to.x2 > panel->width ? panel->width : to.x2,
            y2 = to.y2 > panel->height ? panel->height : to.y2;
  bool seen = x1 < x2 && y1 < y2 && from.x1 < from.x2 && from.y1 < from.y2;
  if (seen) {
    /* Outward, so a sliver of a stretched layer keeps a pixel: an empty crop
     * is no crop to Android, and the whole buffer would be squeezed in. */
    const int64_t fw = from.x2 - from.x1, fh = from.y2 - from.y1,
                  tw = (int64_t)to.x2 - to.x1, th = (int64_t)to.y2 - to.y1;
    const ARect cut = {
        (int)(from.x1 + (x1 - (int64_t)to.x1) * fw / tw),
        (int)(from.y1 + (y1 - (int64_t)to.y1) * fh / th),
        (int)(from.x1 + ((x2 - (int64_t)to.x1) * fw + tw - 1) / tw),
        (int)(from.y1 + ((y2 - (int64_t)to.y1) * fh + th - 1) / th)};
    const ARect glass = on_glass(panel, x1, y1, x2, y2);
    seen = cut.left < cut.right && cut.top < cut.bottom;
    if (seen) {
      ASurfaceTransaction_setGeometry(t, layer, &cut, &glass, transform(panel));
      ASurfaceTransaction_setZOrder(t, layer, z);
    }
  }
  ASurfaceTransaction_setVisibility(t, layer, seen);
  return seen;
}
static int released_write = -1;

/* The GPU's end */

static EGLDisplay display;
static PFNEGLCREATESYNCKHRPROC create_sync;
static PFNEGLDESTROYSYNCKHRPROC destroy_sync;
static PFNEGLDUPNATIVEFENCEFDANDROIDPROC dup_fence;
static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client_buffer;
static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_texture;
static PFNEGLWAITSYNCKHRPROC wait_sync; /* may be missing */
static PFNEGLCLIENTWAITSYNCKHRPROC client_wait;

static bool gpu_init(void) {
  const EGLint want[] = {EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE,
                         EGL_OPENGL_ES2_BIT, EGL_NONE},
               size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE},
               version[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
  EGLConfig config;
  EGLint count;
  display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
  if (!eglInitialize(display, NULL, NULL) ||
      !eglChooseConfig(display, want, &config, 1, &count) || count < 1)
    return false;
  const EGLSurface surface = eglCreatePbufferSurface(display, config, size);
  const EGLContext context =
      eglCreateContext(display, config, EGL_NO_CONTEXT, version);
  create_sync =
      (PFNEGLCREATESYNCKHRPROC)(void *)eglGetProcAddress("eglCreateSyncKHR");
  destroy_sync =
      (PFNEGLDESTROYSYNCKHRPROC)(void *)eglGetProcAddress("eglDestroySyncKHR");
  dup_fence = (PFNEGLDUPNATIVEFENCEFDANDROIDPROC)(void *)eglGetProcAddress(
      "eglDupNativeFenceFDANDROID");
  client_buffer =
      (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)(void *)eglGetProcAddress(
          "eglGetNativeClientBufferANDROID");
  create_image =
      (PFNEGLCREATEIMAGEKHRPROC)(void *)eglGetProcAddress("eglCreateImageKHR");
  destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)(void *)eglGetProcAddress(
      "eglDestroyImageKHR");
  image_texture =
      (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)(void *)eglGetProcAddress(
          "glEGLImageTargetTexture2DOES");
  wait_sync =
      (PFNEGLWAITSYNCKHRPROC)(void *)eglGetProcAddress("eglWaitSyncKHR");
  client_wait = (PFNEGLCLIENTWAITSYNCKHRPROC)(void *)eglGetProcAddress(
      "eglClientWaitSyncKHR");
  return eglMakeCurrent(display, surface, surface, context) && create_sync &&
         destroy_sync && dup_fence;
}

/* A job of our own is mostly done when older ones are. But kgsl takes turns
 * between programs, and on a busy GPU ours overtook KWin's in 125 of 276
 * pictures. So this is only for clients whose own fences nobody can get. */
static int any_fence(struct panel *panel) {
  (void)panel;
  glClear(GL_COLOR_BUFFER_BIT);
  const EGLSyncKHR sync =
      create_sync(display, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
  if (sync == EGL_NO_SYNC_KHR)
    return -1;
  glFlush();
  const int fence = dup_fence(display, sync);
  destroy_sync(display, sync);
  return fence;
}

static void wait_fence(int fence) {
  struct pollfd ready = {.fd = fence, .events = POLLIN};
  if (fence < 0)
    return;
  poll(&ready, 1, 1000);
  close(fence);
}

/* Pictures */

/* The guest's memory as Android takes it. With a texture, Android takes it only
 * as a format whose red and blue are the other way round, and our GPU draws it
 * into a picture of our own instead (adopt()). */
struct picture {
  AHardwareBuffer *buffer;
  uint32_t width, height; /* of buffer */
  EGLImageKHR image;
  GLuint texture; /* made when our GPU first draws it */
  unsigned way;   /* how Android took it: adopt()'s 2, 4, 8 or 16, or 32 for
                   * our GPU alone, with no buffer of Android's */
};

/* A buffer made after one that went can have its address: then show() would
 * think the layer has it already. */
static void gone(const AHardwareBuffer *buffer) {
  for (int i = 0; i < MAX_SHOWN; i++)
    if (on_layer[i] == buffer)
      on_layer[i] = NULL;
}

static void forget(struct panel *panel, void *picture) {
  (void)panel;
  struct picture *p = picture;
  if (p->texture) {
    glDeleteTextures(1, &p->texture);
    destroy_image(display, p->image);
  }
  if (p->buffer) {
    gone(p->buffer);
    AHardwareBuffer_release(p->buffer);
  }
  free(p);
}

/* Android's EGL does not list EGL_EXT_image_dma_buf_import, but passes it on
 * to the driver. The S10's Mali-G76 takes rows of a multiple of 64 bytes and
 * reads the memory as it is (findings.md, 20 Dec). As ARGB8888, so a picture
 * with alpha keeps it; an opaque one's layer leaves it out. */
static GLuint imported(int fd, int width, int height, int stride,
                       EGLImageKHR *image) {
  const EGLint memory[] = {EGL_WIDTH,
                           width,
                           EGL_HEIGHT,
                           height,
                           EGL_LINUX_DRM_FOURCC_EXT,
                           0x34325241, /* drm_fourcc.h's ARGB8888 */
                           EGL_DMA_BUF_PLANE0_FD_EXT,
                           fd,
                           EGL_DMA_BUF_PLANE0_OFFSET_EXT,
                           0,
                           EGL_DMA_BUF_PLANE0_PITCH_EXT,
                           stride,
                           EGL_NONE};
  while (glGetError() != GL_NO_ERROR)
    ;
  *image = create_image(display, EGL_NO_CONTEXT, EGL_LINUX_DMA_BUF_EXT, NULL,
                        memory);
  if (*image == EGL_NO_IMAGE_KHR)
    return 0;
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
  image_texture(GL_TEXTURE_EXTERNAL_OES, *image);
  if (texture && glGetError() == GL_NO_ERROR)
    return texture;
  glDeleteTextures(1, &texture);
  destroy_image(display, *image);
  return 0;
}

static EGLImageKHR image_of(AHardwareBuffer *buffer) {
  const EGLint preserved[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE};
  return create_image(display, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID,
                      client_buffer(buffer), preserved);
}

/* SurfaceFlinger makes a texture of every buffer it gets, as Skia's
 * make_gl_backend_texture() does here, and ends itself when that fails
 * (GaneshBackendTexture.cpp in Android 15). Android's UI would restart with it.
 * So the guest's memory goes there only if this driver takes it the same way.
 * This cannot see what Skia then makes of the buffer's format: see adopt(). */
static bool textures(AHardwareBuffer *picture) {
  while (glGetError() != GL_NO_ERROR)
    ;
  const EGLImageKHR image = image_of(picture);
  if (image == EGL_NO_IMAGE_KHR)
    return false;
  GLuint texture = 0;
  glGenTextures(1, &texture);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
  image_texture(GL_TEXTURE_EXTERNAL_OES, image);
  const bool made = texture && glGetError() == GL_NO_ERROR;
  glDeleteTextures(1, &texture);
  destroy_image(display, image);
  return made;
}

/* The guest's handle, as format. */
static AHardwareBuffer *cloned(const AHardwareBuffer_Desc *shape,
                               const struct handle *handle, uint32_t format,
                               const char **why) {
  AHardwareBuffer_Desc desc = *shape;
  desc.format = format;
  AHardwareBuffer *picture = NULL;
  if (from_handle(&desc, handle, METHOD_CLONE, &picture) != 0) {
    *why = "the mapper refused the guest's memory in gralloc's handle";
    return NULL;
  }
  if (!textures(picture)) {
    *why = "GLES made no texture of it";
    AHardwareBuffer_release(picture);
    return NULL;
  }
  return picture;
}

/* Which int of this gralloc's handles holds the format it was asked for, or -1.
 * ARM's Mali gralloc as MediaTek ships it lets a handle pass for the format it
 * says it was asked for, while its memory stays as allocated (the mapper's
 * common::validateBufferSize); Google's own build of it does not. The int is
 * found by asking the mapper: of the ints that say BGRA_8888, only that one
 * makes a handle pass as FORMAT_ANY, which every other check refuses for BGRA
 * memory. Its offset differs from one gralloc to another. */
static int requested_at(const AHardwareBuffer_Desc *shape,
                        const struct handle *ours) {
  static int at = -2; /* not looked for yet */
  if (at != -2)
    return at;
  at = -1;
  const size_t bytes =
      sizeof(*ours) + sizeof(int) * (size_t)(ours->fds + ours->ints);
  struct handle *trial = malloc(bytes);
  if (!trial)
    return at;
  AHardwareBuffer_Desc desc = *shape;
  desc.format = FORMAT_ANY;
  for (int i = ours->fds; at < 0 && i < ours->fds + ours->ints; i++) {
    if (ours->data[i] != FORMAT_BGRA)
      continue;
    memcpy(trial, ours, bytes);
    trial->data[i] = FORMAT_ANY;
    AHardwareBuffer *picture = NULL;
    if (from_handle(&desc, trial, METHOD_CLONE, &picture) == 0) {
      AHardwareBuffer_release(picture);
      at = i;
    }
  }
  free(trial);
  return at;
}

/* Which of the files in this gralloc's handles has the pixels, or -1. The
 * others are gralloc's own notes, which SurfaceFlinger and the display believe:
 * a guest's buffer that has just their size must never take their place. Asked
 * once, with a buffer larger than any notes are. */
static int pixels_at(void) {
  static int at = -2; /* not looked for yet */
  const AHardwareBuffer_Desc desc = {
      .width = 1024,
      .height = 1024,
      .layers = 1,
      .format = FORMAT_BGRA,
      .usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
               AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY |
               AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN};
  AHardwareBuffer *large = NULL;
  if (at != -2)
    return at;
  if (AHardwareBuffer_allocate(&desc, &large) != 0)
    return -1; /* no memory now: asked again for the next buffer */
  const struct handle *handle = get_handle(large);
  at = -1;
  for (int i = 0; handle && at < 0 && i < handle->fds; i++)
    if (lseek(handle->data[i], 0, SEEK_END) >= (off_t)1024 * 1024 * 4)
      at = i;
  AHardwareBuffer_release(large);
  return at;
}

/* Which of the shell's files has its pixels, if it is as large as the guest's
 * buffer, or its number of files when it is not, with the reason in why. Fills
 * desc and handle. With min_bytes, a smaller file that still holds them does
 * too: the guest's buffer goes in its place, and gralloc's handle only ever
 * reaches as far as its own file, all of which is then the guest's memory. A
 * guest's buffer smaller than the file never does: that would be read past its
 * end. */
static int pixels_in(AHardwareBuffer *shell, off_t size, off_t min_bytes,
                     int stride, AHardwareBuffer_Desc *desc,
                     const struct handle **handle, char *why, size_t room) {
  AHardwareBuffer_describe(shell, desc);
  *handle = get_handle(shell);
  int pixels = *handle ? (*handle)->fds : 0;
  const int at = pixels_at();
  if (at >= 0 && at < pixels) {
    const off_t fsize = lseek((*handle)->data[at], 0, SEEK_END);
    if (fsize == size || (min_bytes > 0 && fsize >= min_bytes && fsize <= size))
      pixels = at;
  }
  if (!*handle) {
    snprintf(why, room, "gralloc's handle could not be read");
  } else if (desc->stride * 4 != (uint32_t)stride) {
    snprintf(why, room, "gralloc's rows are %u pixels, the guest's %d",
             desc->stride, stride / 4);
  } else if (pixels == (*handle)->fds) {
    int used = snprintf(why, room,
                        "the pixels of gralloc's %ux%u buffer are not the "
                        "guest's %lld bytes, its files are:",
                        desc->width, desc->height, (long long)size);
    for (int i = 0; i < (*handle)->fds && used < (int)room; i++)
      used += snprintf(why + used, room - (size_t)used, " %lld",
                       (long long)lseek((*handle)->data[i], 0, SEEK_END));
  }
  return pixels;
}

/* Android checks that the memory is as large as it expects, and GPU drivers
 * round up. So ours gets as many lines as fit, and show() cuts them off.
 *
 * The guest's XRGB8888 is BGRA_8888 in memory, and that is what the shell is.
 * But Android 16's first Skia (android-16.0.0_r1 and r2) aborts SurfaceFlinger
 * whenever it draws a BGRA_8888 buffer with GL, as for a screenshot
 * (findings.md, 20 Dec), and nothing safe tells that Skia from a fixed one. So
 * from Android 16 the buffer is described as FORMAT_ANY, and where the mapper
 * refuses that, with the handle saying it was asked for FORMAT_ANY too. Skia
 * takes it as RGBA, and the memory's own format in the handle tells the display
 * and the GPU the truth. Where gralloc sizes FORMAT_ANY differently from the
 * shell, RGBX_8888 next. Before Android 16, BGRA_8888 as always. */
static void *adopt(struct panel *panel, int fd, bool whole, int width,
                   int height, int stride) {
  (void)panel;
  const off_t size = lseek(fd, 0, SEEK_END);
  const off_t lines = size / stride;
  /* As wide as the guest's rows, not as its picture: gralloc rounds a row up
   * to its own step, 16 pixels on the A16 and more elsewhere, while the guest's
   * GPU rounded to its own, and 2340 became 2352 against the guest's 2368. A
   * width that already is the guest's row is a whole number of either step.
   * show() cuts the picture to its width. */
  AHardwareBuffer_Desc desc = {.width = (uint32_t)(stride / 4),
                               .height = (uint32_t)lines,
                               .layers = 1,
                               .format = FORMAT_BGRA,
                               /* To be read by the CPU keeps it linear. */
                               .usage =
                                   AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                                   AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY |
                                   AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN};
  AHardwareBuffer *shell = NULL, *picture = NULL;
  /* Why a picture gets copied, said with its numbers: each phone that copies
   * has its own reason, and the log is all a report brings. */
  char why[160] = "";
  const char *refused = NULL;
  if (!whole)
    snprintf(why, sizeof(why), "the picture starts inside its buffer");
  else if (stride % 4 || stride / 4 < width || lines < height ||
           lines > MAX_LINES)
    snprintf(why, sizeof(why), "rows of %d bytes, %lld of them, for %dx%d",
             stride, (long long)lines, width, height);
  else if (AHardwareBuffer_allocate(&desc, &shell) != 0)
    snprintf(why, sizeof(why), "gralloc refused a %ux%u buffer", desc.width,
             desc.height);
  const struct handle *handle = NULL;
  int pixels = 0; /* which of its files has them */
  if (shell) {
    pixels =
        pixels_in(shell, size, 0, stride, &desc, &handle, why, sizeof(why));
    /* gralloc may pad past the rows it is asked for. Samsung's Exynos gralloc
     * (S10, A13) rounds them to 16 and adds 256 to 768 bytes, and the kernel
     * rounds that to a page. A 720x1600 picture padded that way has 4,612,096
     * bytes, which fit 1601 rows, and 1601 rows make a file of 4,657,152. So
     * once more at the picture's own height, which makes the guest's size. The
     * A13's guest has more lines still: 4,669,440 bytes against gralloc's
     * 4,517,888, which holds its 1562 rows. */
    AHardwareBuffer *again = NULL;
    if (handle && pixels == handle->fds && lines > height) {
      desc.width = (uint32_t)(stride / 4);
      desc.height = (uint32_t)height;
      if (AHardwareBuffer_allocate(&desc, &again) == 0) {
        AHardwareBuffer_release(shell);
        shell = again;
        why[0] = '\0';
        pixels = pixels_in(shell, size, (off_t)height * stride, stride, &desc,
                           &handle, why, sizeof(why));
      }
    }
  }
  unsigned way = 1; /* copied */
  if (shell && !why[0]) {
    const size_t bytes =
        sizeof(*handle) + sizeof(int) * (size_t)(handle->fds + handle->ints);
    struct handle *ours = malloc(bytes);
    if (ours) {
      memcpy(ours, handle, bytes);
      ours->data[pixels] = fd;
      if (android_get_device_api_level() < 36) {
        if ((picture = cloned(&desc, ours, FORMAT_BGRA, &refused)))
          way = 2;
      } else if ((picture = cloned(&desc, ours, FORMAT_ANY, &refused))) {
        way = 4;
      } else {
        const int at = requested_at(&desc, ours);
        if (at >= 0) {
          ours->data[at] = FORMAT_ANY;
          if ((picture = cloned(&desc, ours, FORMAT_ANY, &refused)))
            way = 8;
          else
            ours->data[at] = FORMAT_BGRA;
        }
        if (!picture &&
            (picture = cloned(&desc, ours, FORMAT_RGBX, &refused))) {
          /* Qualcomm's gralloc on the POCO F6 takes FORMAT_ANY with
           * COMPOSER_OVERLAY for RGBA_8888 (gr_utils.cpp:1592) and pads that to
           * video alignment (gr_utils.cpp:1253), so it is larger than the shell
           * and validateBufferSize, which compares only sizes, refuses it. RGBX
           * is not padded, and the mapper takes it. But the GPU and the display
           * then read the guest's B, G, R as R, G, B, so it is not shown as it
           * is: our GPU draws it, red and blue swapped back, into a picture of
           * our own (gpu_copy()). */
          way = 16;
        }
      }
      free(ours);
    }
    if (!picture)
      snprintf(why, sizeof(why), "%s", refused ? refused : "out of memory");
  }
  if (shell)
    AHardwareBuffer_release(shell);
  struct picture *made = picture ? calloc(1, sizeof(*made)) : NULL;
  if (made) {
    *made = (struct picture){picture, desc.width, desc.height, NULL, 0, way};
    if (way == 16) {
      made->image = image_of(picture);
      if (made->image != EGL_NO_IMAGE_KHR) {
        glGenTextures(1, &made->texture);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, made->texture);
        image_texture(GL_TEXTURE_EXTERNAL_OES, made->image);
      }
      if (!made->texture) {
        if (made->image != EGL_NO_IMAGE_KHR)
          destroy_image(display, made->image);
        free(made);
        made = NULL;
      }
    }
  }
  if (picture && !made) {
    AHardwareBuffer_release(picture);
    snprintf(why, sizeof(why), "%s",
             way == 16 ? "GLES could not draw it" : "out of memory");
    way = 1;
  }
  /* Where gralloc refused it, as on the S10, our GPU may still take it, and
   * draws it into pictures of ours: for stacks only, see show(). */
  struct picture *drawn = NULL;
  if (!made && whole && (drawn = calloc(1, sizeof(*drawn)))) {
    EGLImageKHR image = EGL_NO_IMAGE_KHR;
    const GLuint texture = imported(fd, width, height, stride, &image);
    if (texture) {
      *drawn = (struct picture){NULL,  (uint32_t)width, (uint32_t)height,
                                image, texture,         32};
      made = drawn;
      way = 32;
    } else {
      free(drawn);
    }
  }
  static unsigned told; /* each way once, not for each of the guest's buffers */
  static char told_why[sizeof(why)]; /* and each new reason for a copy */
  if (way == 1 && strcmp(why, told_why) != 0) {
    snprintf(told_why, sizeof(told_why), "%s", why);
    LOGE("this phone does not show the guest's memory, so it gets copied: %s",
         why);
  } else if (way != 1 && !(told & way)) {
    told |= way;
    if (way == 2)
      LOGE("the guest's memory is shown as BGRA_8888");
    else if (way == 4)
      LOGE("the guest's memory is shown as gralloc's own format");
    else if (way == 16)
      LOGE("the guest's memory is copied by the GPU, as Android takes it only "
           "as RGBX_8888");
    else if (way == 32)
      LOGE("the guest's memory is drawn by our GPU from its dma-buf in a "
           "stack, as gralloc refused it: %s",
           why);
    else
      LOGE("the guest's memory is shown as gralloc's own format, as its handle "
           "says");
  }
  return made;
}

/* On a thread of Android's. The pictures before are free once their fences are.
 * Only the layers that Android names: asked about another one it ends us, and a
 * busy Android 10 names none now and then. */
static void wait_before(ASurfaceTransactionStats *stats) {
  ASurfaceControl **layers = NULL;
  size_t count = 0;
  ASurfaceTransactionStats_getASurfaceControls(stats, &layers, &count);
  for (size_t i = 0; i < count; i++)
    wait_fence(
        ASurfaceTransactionStats_getPreviousReleaseFenceFd(stats, layers[i]));
  ASurfaceTransactionStats_releaseASurfaceControls(layers);
}

/* Every layer of show()'s: the guest's pictures, and our own pixels, which it
 * only hides and so has none to give back. */
static void completed(void *context, ASurfaceTransactionStats *stats) {
  (void)context;
  wait_before(stats);
  const char done = 1;
  if (write(released_write, &done, 1) != 1)
    LOGE("a picture is never given back");
}

/* Behind the pictures, for the line next to the camera and for where a
 * picture ends a pixel short. Once: the window keeps it. */
static bool blackened;
static bool black(void) {
  ANativeWindow_Buffer buffer;
  if (blackened)
    return true;
  if (ANativeWindow_lock(window, &buffer, NULL) != 0)
    return false;
  uint32_t *pixels = buffer.bits;
  for (size_t i = 0; i < (size_t)buffer.stride * (size_t)buffer.height; i++)
    pixels[i] = 0xff000000u;
  return blackened = ANativeWindow_unlockAndPost(window) == 0;
}

void layer_size(int width, int height) {
  ANativeWindow_setBuffersGeometry(window, width, height,
                                   WINDOW_FORMAT_RGBA_8888);
  if (!blackened)
    return;
  blackened = false;
  if (!black())
    LOGE("the pictures are cut to the size of the screen before");
}

/* Android shows the newest picture it has when a refresh starts, and one that
 * came before it in the same refresh is never seen: 47 of 1,075 on the A16.
 * With backpressure on a layer, SurfaceFlinger keeps the later one for the next
 * refresh instead, as for Android's own windows (Android 12 and newer). Both
 * layers: our own pictures and the guest's, shown without a copy. Not by
 * waiting for an answer of ours: ASurfaceTransaction_setOnCommit()'s froze
 * SurfaceFlinger for good under a screenshot, and the one that comes after the
 * picture was shown came a refresh late now and then (findings.md, 20 Dec). */
static void (*back_pressure)(ASurfaceTransaction *t, ASurfaceControl *layer,
                             bool on);

/* Pictures our GPU draws, RGBA_8888, alpha kept, for each picture layer: of
 * guest memory Android takes only with red and blue the other way round, and
 * of any with alpha. Composers are made for alpha in RGBA_8888, as Android's
 * apps have it; the A16's MediaTek blends BGRA_8888 with alpha red and
 * see-through on its UI path, while it shows our RGBA layers right there.
 * Three for each layer: the one shown and the two that direct.c lets
 * SurfaceFlinger read still (MAX_LEAVING), so the next one is free once
 * released_fd said so. */
#define COPIES 3
static struct copies {
  struct {
    AHardwareBuffer *buffer;
    EGLImageKHR image;
    GLuint texture, framebuffer;
  } at[COPIES];
  int width, height, next;
  int failed_width, failed_height; /* tried once at each size */
  uint64_t serial;                 /* of what was drawn last, 0 for none */
  struct rect from;                /* and the part of it */
} copies[MAX_SHOWN];
static GLuint copy_program;
static GLint copy_scale, copy_offset, copy_swap;
/* swaps_red()'s answer for each of adopt()'s ways: 0 not asked yet, 1 as it
 * is, 2 swapped back, -1 no answer. */
static int swaps[4];
static int way_at(unsigned way) {
  return way == 2 ? 0 : way == 4 ? 1 : way == 8 ? 2 : 3;
}
static int copy_ready; /* 0 not tried, 1 ready, -1 broken for good */

static GLuint shader(GLenum kind, const char *source) {
  const GLuint made = glCreateShader(kind);
  glShaderSource(made, 1, &source, NULL);
  glCompileShader(made);
  return made;
}

/* Which way round this GPU reads memory whose handle says BGRA when Android
 * was told what adopt()'s way tells it: by that, as the M14's Adreno did with
 * RGBX in Android 16, or by the handle. Asked with a red picture of our own
 * drawn as copies are. 1: red and blue need swapping back, 0: not, -1: no
 * answer. */
static int swaps_red(unsigned way) {
  AHardwareBuffer_Desc desc = {.width = 16,
                               .height = 16,
                               .layers = 1,
                               .format = FORMAT_BGRA,
                               .usage =
                                   AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
                                   AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY |
                                   AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN};
  AHardwareBuffer *red = NULL, *told = NULL;
  uint32_t *pixels = NULL;
  int answer = -1;
  if (AHardwareBuffer_allocate(&desc, &red) != 0)
    return -1;
  AHardwareBuffer_describe(red, &desc);
  if (AHardwareBuffer_lock(red, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, NULL,
                           (void **)&pixels) == 0) {
    for (size_t i = 0; i < (size_t)desc.stride * desc.height; i++)
      pixels[i] = 0xffff0000u; /* B 0, G 0, R 255, A 255 in memory */
    AHardwareBuffer_unlock(red, NULL);
    desc.format = way == 16 ? FORMAT_RGBX : way == 2 ? FORMAT_BGRA : FORMAT_ANY;
    const struct handle *handle = get_handle(red);
    /* Way 8: the handle says it was asked for FORMAT_ANY too, as adopt()'s. */
    struct handle *asked = NULL;
    if (handle && way == 8) {
      const size_t bytes =
          sizeof(*handle) + sizeof(int) * (size_t)(handle->fds + handle->ints);
      AHardwareBuffer_Desc shape = desc;
      shape.format = FORMAT_BGRA;
      const int at = requested_at(&shape, handle);
      if (at >= 0 && (asked = malloc(bytes))) {
        memcpy(asked, handle, bytes);
        asked->data[at] = FORMAT_ANY;
      }
      handle = asked;
    }
    if (handle && from_handle(&desc, handle, METHOD_CLONE, &told) == 0) {
      const EGLImageKHR image = image_of(told);
      GLuint texture = 0, target = 0, framebuffer = 0;
      GLubyte seen[4] = {0};
      glGenTextures(1, &texture);
      glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
      image_texture(GL_TEXTURE_EXTERNAL_OES, image);
      glGenTextures(1, &target);
      glBindTexture(GL_TEXTURE_2D, target);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA,
                   GL_UNSIGNED_BYTE, NULL);
      glGenFramebuffers(1, &framebuffer);
      glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                             GL_TEXTURE_2D, target, 0);
      glViewport(0, 0, 1, 1);
      glUniform2f(copy_scale, 1, 1);
      glUniform2f(copy_offset, 0, 0);
      glUniform1f(copy_swap, 0);
      glActiveTexture(GL_TEXTURE0);
      glBindTexture(GL_TEXTURE_EXTERNAL_OES, texture);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
      glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, seen);
      if (image != EGL_NO_IMAGE_KHR && seen[0] > 192 && seen[2] < 64)
        answer = 0;
      else if (image != EGL_NO_IMAGE_KHR && seen[2] > 192 && seen[0] < 64)
        answer = 1;
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      glDeleteFramebuffers(1, &framebuffer);
      glDeleteTextures(1, &target);
      glDeleteTextures(1, &texture);
      if (image != EGL_NO_IMAGE_KHR)
        destroy_image(display, image);
      AHardwareBuffer_release(told);
    }
    free(asked);
  }
  AHardwareBuffer_release(red);
  return answer;
}

static bool copy_init(void) {
  static const char *const vertex =
      "attribute vec2 at;\n"
      "uniform vec2 scale, offset;\n"
      "varying highp vec2 from;\n"
      "void main() {\n"
      "  from = offset + (at + 1.0) * 0.5 * scale;\n"
      "  gl_Position = vec4(at, 0.0, 1.0);\n"
      "}\n";
  /* highp: at mediump, 16 bits, a picture of 2,400 rows has none to spare. */
  static const char *const fragment =
      "#extension GL_OES_EGL_image_external : require\n"
      "precision highp float;\n"
      "uniform samplerExternalOES picture;\n"
      "uniform float swap;\n"
      "varying highp vec2 from;\n"
      "void main() {\n"
      "  vec4 c = texture2D(picture, from);\n"
      "  gl_FragColor = vec4(mix(c.rgb, c.bgr, swap), c.a);\n"
      "}\n";
  static const GLfloat corners[] = {-1, -1, 1, -1, -1, 1, 1, 1};
  GLint linked = 0;
  const GLuint shaders[] = {shader(GL_VERTEX_SHADER, vertex),
                            shader(GL_FRAGMENT_SHADER, fragment)};
  copy_program = glCreateProgram();
  for (int i = 0; i < 2; i++)
    glAttachShader(copy_program, shaders[i]);
  glBindAttribLocation(copy_program, 0, "at");
  glLinkProgram(copy_program);
  for (int i = 0; i < 2; i++)
    glDeleteShader(shaders[i]); /* the program keeps what it needs */
  glGetProgramiv(copy_program, GL_LINK_STATUS, &linked);
  if (!linked) {
    LOGE("the GPU copy's shaders do not build");
    return false;
  }
  glUseProgram(copy_program);
  copy_scale = glGetUniformLocation(copy_program, "scale");
  copy_offset = glGetUniformLocation(copy_program, "offset");
  copy_swap = glGetUniformLocation(copy_program, "swap");
  glUniform1i(glGetUniformLocation(copy_program, "picture"), 0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, corners);
  glEnableVertexAttribArray(0);
  return true;
}

/* Frees a layer's pictures. */
static void copies_free(struct copies *c) {
  for (int i = 0; i < COPIES; i++) {
    glDeleteFramebuffers(1, &c->at[i].framebuffer); /* 0 is let be */
    glDeleteTextures(1, &c->at[i].texture);
    if (c->at[i].image != EGL_NO_IMAGE_KHR)
      destroy_image(display, c->at[i].image);
    if (c->at[i].buffer) {
      gone(c->at[i].buffer);
      AHardwareBuffer_release(c->at[i].buffer);
    }
    c->at[i].framebuffer = c->at[i].texture = 0;
    c->at[i].image = EGL_NO_IMAGE_KHR;
    c->at[i].buffer = NULL;
  }
  c->width = c->height = 0;
  c->serial = 0;
}

/* A layer's pictures at the size it shows, made again when that changes.
 * shortcut: by the layer's place in the stack, so a stack that grows under it
 * or a layer that changes size makes them again; keep them by picture if that
 * shows up in a frame's time. */
static bool copies_at(struct copies *c, int width, int height) {
  if (width == c->width && height == c->height)
    return true;
  if (width == c->failed_width && height == c->failed_height)
    return false;
  copies_free(c);
  const AHardwareBuffer_Desc desc = {
      .width = (uint32_t)width,
      .height = (uint32_t)height,
      .layers = 1,
      .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
      .usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
               AHARDWAREBUFFER_USAGE_GPU_FRAMEBUFFER |
               AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY};
  for (int i = 0; i < COPIES; i++) {
    if (AHardwareBuffer_allocate(&desc, &c->at[i].buffer) != 0)
      c->at[i].buffer = NULL;
    c->at[i].image = c->at[i].buffer ? image_of(c->at[i].buffer) : NULL;
    glGenTextures(1, &c->at[i].texture);
    glBindTexture(GL_TEXTURE_2D, c->at[i].texture);
    if (c->at[i].image != EGL_NO_IMAGE_KHR)
      image_texture(GL_TEXTURE_2D, c->at[i].image);
    glGenFramebuffers(1, &c->at[i].framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, c->at[i].framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                           c->at[i].texture, 0);
    if (!c->at[i].buffer || c->at[i].image == EGL_NO_IMAGE_KHR ||
        glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
      glBindFramebuffer(GL_FRAMEBUFFER, 0);
      c->failed_width = width;
      c->failed_height = height;
      LOGE("the GPU cannot draw into a %dx%d picture of ours, so the guest's "
           "memory gets copied by the CPU",
           width, height);
      return false;
    }
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  c->width = width;
  c->height = height;
  return true;
}

/* Whether our GPU can draw p: made ready the first time. */
static bool drawable(struct picture *p) {
  if (!copy_ready)
    copy_ready = copy_init() ? 1 : -1;
  if (copy_ready < 0)
    return false;
  if (p->way == 32)
    return true; /* imported as the guest's own format: read as it is */
  /* Which way round the GPU reads memory under the label Android was told:
   * the POCO F6's read RGBX by the label, not by the handle. Asked once for
   * each of adopt()'s ways, with a red picture of our own labelled the same
   * way. On the A16 the mapper refuses the RGBX question, and only pictures
   * taken that way are lost. */
  int *swap = &swaps[way_at(p->way)];
  if (!*swap) {
    const int answer = swaps_red(p->way);
    *swap = answer < 0 ? -1 : answer + 1;
    if (answer < 0)
      LOGE("our GPU cannot tell which way round red and blue come in memory "
           "taken its way %u, so the CPU copies those",
           p->way);
    else
      LOGE("our GPU reads memory taken its way %u %s", p->way,
           answer ? "with red and blue the other way: swapped back"
                  : "as it is");
  }
  if (*swap < 0)
    return false;
  if (p->texture)
    return true;
  p->image = image_of(p->buffer);
  if (p->image == EGL_NO_IMAGE_KHR)
    return false;
  glGenTextures(1, &p->texture);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, p->texture);
  image_texture(GL_TEXTURE_EXTERNAL_OES, p->image);
  return p->texture != 0;
}

/* Draws from, a part of p, into the next of c's pictures, after fence. Returns
 * that one, with *fence set to when it is drawn. copies_at() made c ready. */
static AHardwareBuffer *gpu_copy(struct copies *c, const struct picture *p,
                                 struct rect from, int *fence) {
  /* The guest's GPU may still be drawing it: ours waits, the CPU does not. */
  const EGLint attributes[] = {EGL_SYNC_NATIVE_FENCE_FD_ANDROID, *fence,
                               EGL_NONE};
  const EGLSyncKHR guest =
      *fence >= 0 && wait_sync && client_wait
          ? create_sync(display, EGL_SYNC_NATIVE_FENCE_ANDROID, attributes)
          : EGL_NO_SYNC_KHR;
  if (guest != EGL_NO_SYNC_KHR) { /* it owns the fence now */
    static bool said;
    if (wait_sync(display, guest, 0) != EGL_TRUE) {
      if (!said)
        LOGE("our GPU cannot wait for the guest's: the CPU waits for it");
      said = true;
      client_wait(display, guest, 0, FENCE_NS);
    }
    destroy_sync(display, guest);
  } else {
    wait_fence(*fence);
  }
  const int at = c->next;
  c->next = (c->next + 1) % COPIES;
  glBindFramebuffer(GL_FRAMEBUFFER, c->at[at].framebuffer);
  glViewport(0, 0, c->width, c->height);
  glUseProgram(copy_program);
  glUniform2f(copy_scale, (GLfloat)(from.x2 - from.x1) / (GLfloat)p->width,
              (GLfloat)(from.y2 - from.y1) / (GLfloat)p->height);
  glUniform2f(copy_offset, (GLfloat)from.x1 / (GLfloat)p->width,
              (GLfloat)from.y1 / (GLfloat)p->height);
  glUniform1f(copy_swap, p->way != 32 && swaps[way_at(p->way)] == 2);
  glActiveTexture(GL_TEXTURE0);
  glBindTexture(GL_TEXTURE_EXTERNAL_OES, p->texture);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  const EGLSyncKHR done =
      create_sync(display, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
  glFlush();
  *fence = done != EGL_NO_SYNC_KHR ? dup_fence(display, done) : -1;
  if (done != EGL_NO_SYNC_KHR)
    destroy_sync(display, done);
  if (*fence < 0)
    glFinish(); /* no fence to hand over: it is drawn before it goes */
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  return c->at[at].buffer;
}

static bool show(struct panel *panel, struct shown *stack, int count,
                 int *read) {
  *read = -1;
  if (count && !pictures_shown && !black())
    return false;
  /* All that can fail, before any fence is taken. */
  int64_t copying = 0; /* pixels of our copies, for each of three */
  for (int i = 0; i < count; i++) {
    struct picture *p = stack[i].picture;
    const struct rect from = stack[i].from;
    const bool rgbx = p->way == 16;
    /* Alone, a picture Android cannot take is copied by the CPU: only what
     * changed, and given back at once, which beat every way of our GPU on
     * the S10 (findings.md, 20 Dec). */
    if (!p->buffer && count == 1)
      return false;
    stack[i].copied = rgbx || !stack[i].opaque || !p->buffer;
    if (rgbx && !stack[i].opaque) {
      static bool said;
      if (!said)
        LOGE("a picture with alpha that Android takes only as RGBX_8888 is "
             "copied by the CPU: RGBX has no alpha");
      said = true;
      return false;
    }
    /* The guest picks how large our copies are, three of each, for up to
     * MAX_SHOWN layers: all of them together no more than the panel or the
     * glass drawn at scale 2, as a sharp client draws it. */
    if (stack[i].copied)
      copying += (int64_t)(from.x2 - from.x1) * (from.y2 - from.y1);
    const int64_t seen = (int64_t)panel->width * panel->height,
                  glass = (int64_t)panel->glass.width * panel->glass.height;
    if (copying > (seen > glass ? seen : glass) * 4) {
      static bool said;
      if (!said)
        LOGE("pictures of %lld pixels to copy, more than the panel at scale 2: "
             "the CPU copies them",
             (long long)copying);
      said = true;
      return false;
    }
    if (stack[i].copied &&
        (!drawable(p) ||
         !copies_at(&copies[i], from.x2 - from.x1, from.y2 - from.y1)))
      return false;
    if (!picture_layers[i]) {
      char name[32];
      snprintf(name, sizeof(name), "zygone picture %d", i + 1);
      if (!(picture_layers[i] = ASurfaceControl_createFromWindow(window, name)))
        return false;
    }
  }
  AHardwareBuffer *buffers[MAX_SHOWN];
  int fences[MAX_SHOWN];
  for (int i = 0; i < count; i++) {
    struct copies *c = &copies[i];
    const struct rect from = stack[i].from;
    buffers[i] = ((struct picture *)stack[i].picture)->buffer;
    fences[i] = stack[i].fence;
    if (!stack[i].copied) {
      c->serial = 0; /* the layer gets the guest's, not a copy */
      continue;
    }
    const bool again = c->serial == stack[i].serial && on_layer[i] &&
                       c->from.x1 == from.x1 && c->from.y1 == from.y1 &&
                       c->from.x2 == from.x2 && c->from.y2 == from.y2;
    if (again) { /* the layer has it drawn already */
      buffers[i] = on_layer[i];
      continue;
    }
    buffers[i] = gpu_copy(c, stack[i].picture, from, &fences[i]);
    c->serial = stack[i].serial;
    c->from = from;
    if (fences[i] >= 0) {
      if (*read >= 0)
        close(*read);
      *read = dup(fences[i]); /* our GPU draws in order: the last is enough */
    }
  }
  ASurfaceTransaction *t = ASurfaceTransaction_create();
  for (int i = 0; i < count; i++) {
    ASurfaceControl *layer = picture_layers[i];
    if (buffers[i] != on_layer[i] ||
        (!stack[i].copied && stack[i].serial != on_serial[i])) {
      ASurfaceTransaction_setBuffer(t, layer, buffers[i], fences[i]);
      on_layer[i] = buffers[i];
      on_serial[i] = stack[i].serial;
    } else if (fences[i] >= 0) {
      close(fences[i]);
    }
    /* A copy of ours holds the part only. */
    const struct rect from =
        stack[i].copied
            ? (struct rect){0, 0, stack[i].from.x2 - stack[i].from.x1,
                            stack[i].from.y2 - stack[i].from.y1}
            : stack[i].from;
    place(t, layer, panel, from, stack[i].to, Z_PICTURES + i);
    ASurfaceTransaction_setBufferTransparency(
        t, layer, stack[i].opaque ? OPAQUE : TRANSLUCENT);
    if (back_pressure)
      back_pressure(t, layer, true);
  }
  for (int i = count; i < pictures_shown; i++) {
    if (blank)
      ASurfaceTransaction_setBuffer(t, picture_layers[i], blank, -1);
    ASurfaceTransaction_setVisibility(t, picture_layers[i], false);
    on_layer[i] = blank;
    /* A guest could stack eight large pictures once and keep that much of
     * Android's memory: a layer taken away gives its copies back. */
    copies_free(&copies[i]);
  }
  if (count && pixels_shown) {
    /* Else what was drawn last shows where a picture is a pixel short. */
    ASurfaceTransaction_setVisibility(t, pixels_layer, false);
    pixels_shown = false;
  }
  /* Not used, but Android 10 and 11 end a program that gives NULL. */
  ASurfaceTransaction_setOnComplete(t, &released_write, completed);
  ASurfaceTransaction_apply(t);
  ASurfaceTransaction_delete(t);
  pictures_shown = count;
  return true;
}

/* What is drawn here goes into memory of our own, not into the window's.
 * Android makes the window's agree with the CPU's cache at each lock and each
 * post, all of it, for every device that reads it: on the Galaxy M14 that was
 * 16 ms of the 22 a frame took. Memory that is "written rarely" is not cached
 * at all there, and we never read it. */
static struct ring ring;
static AHardwareBuffer *own[RING_SIZE];
static pthread_mutex_t ring_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ring_freed; /* made by layer_init() */
static int drawn = -1;
static int own_stride;
static unsigned int set; /* counts own_again()'s, under the mutex */

static uint32_t *lock(struct panel *panel, struct rect *damage, int *stride) {
  struct timespec until;
  clock_gettime(CLOCK_MONOTONIC, &until);
  until.tv_sec++;
  pthread_mutex_lock(&ring_mutex);
  while ((drawn = ring_take(&ring, damage)) < 0)
    if (pthread_cond_timedwait(&ring_freed, &ring_mutex, &until) != 0)
      break;
  pthread_mutex_unlock(&ring_mutex);
  if (drawn < 0) {
    LOGE("the panel gives none of our pictures back");
    return NULL;
  }
  const struct rect in = picture_rect(panel, *damage);
  const ARect area = {in.x1, in.y1, in.x2, in.y2};
  void *pixels = NULL;
  if (!own[drawn] ||
      AHardwareBuffer_lock(own[drawn], AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY,
                           -1, &area, &pixels) != 0) {
    LOGE("cannot draw into our own picture");
    return NULL;
  }
  *stride = own_stride;
  return pixels;
}

static int given = -1; /* the last one Android got */
#define NONE_BEFORE UINTPTR_MAX
/* What a context has for a set, until the numbers begin again. From 1: Android
 * 10 and 11 end a program that gives NULL. */
#define SET_NUMBER(set) ((set) % 1024 + 1)

/* On a thread of Android's. context is the picture that was shown before, and
 * the set it is of: one of an old set is not ours to draw into any more. */
static void posted_done(void *context, ASurfaceTransactionStats *stats) {
  const uintptr_t before = (uintptr_t)context;
  wait_before(stats);
  if (before == NONE_BEFORE)
    return;
  pthread_mutex_lock(&ring_mutex);
  if (before / RING_SIZE == SET_NUMBER(set))
    ring_back(&ring, (int)(before % RING_SIZE));
  pthread_cond_signal(&ring_freed);
  pthread_mutex_unlock(&ring_mutex);
}

/* Without the mutex: this talks to Android. */
static void give(int which, uintptr_t before, const struct panel *first) {
  ASurfaceTransaction *t = ASurfaceTransaction_create();
  ASurfaceTransaction_setBuffer(t, pixels_layer, own[which], -1);
  /* Every time: the panel may have turned since the last one. */
  const ARect from = {0, 0, panel_pixels(the_panel->width, the_panel->density),
                      panel_pixels(the_panel->height, the_panel->density)},
              to = on_glass(the_panel, 0, 0, the_panel->width,
                            the_panel->height);
  ASurfaceTransaction_setGeometry(t, pixels_layer, &from, &to,
                                  transform(the_panel));
  if (first) {
    ASurfaceTransaction_setZOrder(t, pixels_layer, Z_PIXELS);
    ASurfaceTransaction_setBufferTransparency(t, pixels_layer, OPAQUE);
    ASurfaceTransaction_setVisibility(t, pixels_layer, true);
    if (back_pressure)
      back_pressure(t, pixels_layer, true);
  }
  ASurfaceTransaction_setOnComplete(t, (void *)before, posted_done);
  ASurfaceTransaction_apply(t);
  ASurfaceTransaction_delete(t);
}

static void post(struct panel *panel) {
  AHardwareBuffer_unlock(own[drawn], NULL);
  if (!pixels_shown && !black())
    LOGE("the line next to the camera is not black");
  pthread_mutex_lock(&ring_mutex);
  const uintptr_t before =
      given < 0 ? NONE_BEFORE
                : (uintptr_t)SET_NUMBER(set) * RING_SIZE + (uintptr_t)given;
  given = drawn;
  pthread_mutex_unlock(&ring_mutex);
  give(drawn, before, pixels_shown ? NULL : panel);
  pixels_shown = true;
}

static void own_free(void) {
  for (int i = 0; i < RING_SIZE; i++) {
    if (own[i])
      AHardwareBuffer_release(own[i]);
    own[i] = NULL;
  }
}

/* The pictures before are kept when there is no memory for these. */
static bool own_init(struct panel *panel) {
  AHardwareBuffer_Desc desc = {
      .width = (uint32_t)panel_pixels(panel->width, panel->density),
      .height = (uint32_t)panel_pixels(panel->height, panel->density),
      .layers = 1,
      .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
      .usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
               AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY |
               AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY};
  AHardwareBuffer *made[RING_SIZE];
  for (int i = 0; i < RING_SIZE; i++)
    if (AHardwareBuffer_allocate(&desc, &made[i]) != 0) {
      while (i--)
        AHardwareBuffer_release(made[i]);
      return false;
    }
  own_free();
  memcpy(own, made, sizeof(own));
  AHardwareBuffer_describe(own[0], &desc);
  own_stride = (int)desc.stride;
  ring_init(&ring, (struct rect){0, 0, panel->width, panel->height});
  return true;
}

/* The layers above the picture, by their Z less Z_KEYBOARD. Each has pictures
 * of its own that take turns while it is shown: a new one for each redraw took
 * 3 ms more on the A16. */
#define OVERLAYS (Z_END - Z_KEYBOARD)
static struct overlay {
  ASurfaceControl *layer;
  bool shown;
  int width, height; /* of made */
  AHardwareBuffer *made[RING_SIZE];
  struct ring ring;        /* under ring_mutex, and set too */
  unsigned int set;        /* counts the sizes they had */
  int given;               /* the one Android got last, or -1 */
  bool said;               /* that Android held them all, once a set */
  uint32_t has[RING_SIZE]; /* Z_MENU: the number of the sheet that is in it */
} overlays[OVERLAYS];

/* As posted_done(): context is the picture before, of which layer and set. */
static void overlay_done(void *context, ASurfaceTransactionStats *stats) {
  const uintptr_t before = (uintptr_t)context, which = before / RING_SIZE;
  struct overlay *o = &overlays[which % OVERLAYS];
  wait_before(stats);
  pthread_mutex_lock(&ring_mutex);
  if (which / OVERLAYS == SET_NUMBER(o->set))
    ring_back(&o->ring, (int)(before % RING_SIZE));
  pthread_mutex_unlock(&ring_mutex);
}

/* Android keeps the one it shows. */
static void overlay_free(struct overlay *o) {
  for (int i = 0; i < RING_SIZE; i++) {
    if (o->made[i])
      AHardwareBuffer_release(o->made[i]);
    o->made[i] = NULL;
    o->has[i] = 0;
  }
  o->width = o->height = 0;
  o->given = -1;
  o->said = false;
  pthread_mutex_lock(&ring_mutex);
  ring_init(&o->ring, (struct rect){0});
  o->set++;
  pthread_mutex_unlock(&ring_mutex);
}

/* The pixels of a picture for Android, until overlay_unlock(), or NULL. It is
 * allocated if *buffer is NULL. cpu is what they are for: read too, they are in
 * memory that the CPU reads fast. */
static uint32_t *overlay_lock(AHardwareBuffer **buffer, int width, int height,
                              uint64_t cpu, int *stride) {
  AHardwareBuffer_Desc desc = {
      .width = (uint32_t)width,
      .height = (uint32_t)height,
      .layers = 1,
      .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
      .usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
               AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY | cpu};
  uint32_t *to = NULL;
  if ((!*buffer && AHardwareBuffer_allocate(&desc, buffer) != 0) ||
      AHardwareBuffer_lock(*buffer, cpu, -1, NULL, (void **)&to) != 0) {
    LOGE("no %dx%d picture for a layer of Zygone's own", width, height);
    return NULL;
  }
  AHardwareBuffer_describe(*buffer, &desc);
  *stride = (int)desc.stride;
  return to;
}

/* One of the layer's pictures of that size that is not away, or -1. */
static int overlay_take(struct overlay *o, int width, int height) {
  if (o->width != width || o->height != height) {
    overlay_free(o);
    o->width = width;
    o->height = height;
  }
  pthread_mutex_lock(&ring_mutex);
  const int which = ring_take(&o->ring, &(struct rect){0});
  pthread_mutex_unlock(&ring_mutex);
  return which;
}
/* Not given to Android after all. */
static void overlay_back(struct overlay *o, int which) {
  if (which < 0)
    return;
  pthread_mutex_lock(&ring_mutex);
  ring_back(&o->ring, which);
  pthread_mutex_unlock(&ring_mutex);
}

/* The guest's frames would wait for one to come back: up to 30 ms on the S10
 * while the menu scrolled. With which -1, buffer is a new one instead. */
static void overlay_give(ASurfaceTransaction *t, struct overlay *o, int which,
                         AHardwareBuffer *buffer) {
  if (which < 0 && !o->said) {
    LOGE("Android holds all %d pictures of Zygone's layer %d, %dx%d: a new one "
         "for each redraw until one is back",
         RING_SIZE, (int)(o - overlays), o->width, o->height);
    o->said = true;
  }
  pthread_mutex_lock(&ring_mutex);
  const uintptr_t set = SET_NUMBER(o->set);
  pthread_mutex_unlock(&ring_mutex);
  ASurfaceTransaction_setBuffer(t, o->layer, buffer, -1);
  if (o->given >= 0)
    ASurfaceTransaction_setOnComplete(
        t,
        (void *)((set * OVERLAYS + (uintptr_t)(o - overlays)) * RING_SIZE +
                 (uintptr_t)o->given),
        overlay_done);
  o->given = which;
}

static void overlay_draw(ASurfaceTransaction *t, struct overlay *o,
                         const uint32_t *pixels, int width, int height) {
  const int which = overlay_take(o, width, height);
  int stride;
  AHardwareBuffer *extra = NULL,
                  **buffer = which < 0 ? &extra : &o->made[which];
  uint32_t *const to = overlay_lock(
      buffer, width, height, AHARDWAREBUFFER_USAGE_CPU_WRITE_RARELY, &stride);
  if (to) {
    for (int row = 0; row < height; row++)
      memcpy(to + (size_t)row * (size_t)stride,
             pixels + (size_t)row * (size_t)width, (size_t)width * 4);
    AHardwareBuffer_unlock(*buffer, NULL);
    overlay_give(t, o, which, *buffer);
  } else {
    overlay_back(o, which);
  }
  if (extra)
    AHardwareBuffer_release(extra); /* the transaction has its own hold */
}

/* A layer of premultiplied pixels above the picture: Zygone's keyboard, the
 * mouse's cursor above it, and the menu above that. Moving it moves the layer,
 * and nothing is drawn. Hidden, it keeps the picture it had, for a cursor that
 * comes back as it was. */
static void overlay(int z, struct panel *panel, const uint32_t *pixels,
                    int width, int height, int x, int y, double density) {
  struct overlay *o = &overlays[z - Z_KEYBOARD];
  const bool visible = width > 0 && height > 0;
  if (!visible && !o->shown)
    return;
  ASurfaceTransaction *t = ASurfaceTransaction_create();
  if (visible && pixels)
    overlay_draw(t, o, pixels, width, height);
  else if (!visible)
    overlay_free(o);
  const int w = (int)lround(width / density), h = (int)lround(height / density);
  if (visible && place(t, o->layer, panel, (struct rect){0, 0, width, height},
                       (struct rect){x, y, x + w, y + h}, z))
    ASurfaceTransaction_setBufferTransparency(t, o->layer, TRANSLUCENT);
  else
    ASurfaceTransaction_setVisibility(t, o->layer, false);
  ASurfaceTransaction_apply(t);
  ASurfaceTransaction_delete(t);
  o->shown = visible;
}

static void cursor(struct panel *panel, const uint32_t *pixels, int width,
                   int height, int x, int y, double density) {
  overlay(Z_CURSOR, panel, pixels, width, height, x, y, density);
}

/* The menu draws where Android shows it: a copy of a whole page took longer
 * than most of the rest of a tap. Between these two calls it is this one's. */
static struct {
  int which;
  AHardwareBuffer *extra;
} sheet_in;

static bool menu_canvas(struct panel *panel, int width, int height, bool spare,
                        struct canvas *canvas, uint32_t *has) {
  (void)panel;
  struct overlay *o = &overlays[Z_MENU - Z_KEYBOARD];
  const int which = overlay_take(o, width, height);
  if (which < 0 && spare)
    return false;
  int stride;
  uint32_t *const pixels =
      overlay_lock(which < 0 ? &sheet_in.extra : &o->made[which], width, height,
                   AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN |
                       AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,
                   &stride);
  if (!pixels) {
    overlay_back(o, which);
    if (sheet_in.extra)
      AHardwareBuffer_release(sheet_in.extra);
    sheet_in.extra = NULL;
    return false;
  }
  sheet_in.which = which;
  *has = which < 0 ? 0 : o->has[which];
  *canvas = (struct canvas){pixels, stride, height};
  return true;
}

static void menu(struct panel *panel, const struct sheet *sheet) {
  struct overlay *o = &overlays[Z_MENU - Z_KEYBOARD];
  if (!sheet) {
    overlay(Z_MENU, panel, NULL, 0, 0, 0, 0, 1);
    return;
  }
  const int which = sheet_in.which;
  AHardwareBuffer *const buffer = which < 0 ? sheet_in.extra : o->made[which];
  if (sheet->number) {
    AHardwareBuffer_unlock(buffer, NULL);
    if (which >= 0)
      o->has[which] = sheet->number;
  }
  if (sheet->spare) {
    overlay_back(o, which);
    return;
  }
  ASurfaceTransaction *t = ASurfaceTransaction_create();
  if (sheet->number)
    overlay_give(t, o, which, buffer);
  const ARect from = {0, 0, sheet->width, sheet->height},
              to = {0, panel->top, panel->glass.width,
                    panel->top + panel->glass.height};
  ASurfaceTransaction_setGeometry(t, o->layer, &from, &to, transform(panel));
  ASurfaceTransaction_setZOrder(t, o->layer, Z_MENU);
  ASurfaceTransaction_setBufferTransparency(
      t, o->layer, sheet->opaque ? OPAQUE : TRANSLUCENT);
  ASurfaceTransaction_setVisibility(t, o->layer, !sheet->hidden);
  ASurfaceTransaction_apply(t);
  ASurfaceTransaction_delete(t);
  o->shown = true;
  if (sheet_in.extra)
    AHardwareBuffer_release(sheet_in.extra); /* the transaction holds it */
  sheet_in.extra = NULL;
}

static void button(struct panel *panel, const uint32_t *pixels, int width,
                   int height, int x, int y, double density) {
  overlay(Z_BUTTON, panel, pixels, width, height, x, y, density);
}

static void pointer(struct panel *panel, const uint32_t *pixels, int width,
                    int height, int x, int y, double density) {
  overlay(Z_POINTER, panel, pixels, width, height, x, y, density);
}

static void keyboard(struct panel *panel, const uint32_t *pixels, int width,
                     int height, int x, int y, double density) {
  overlay(Z_KEYBOARD, panel, pixels, width, height, x, y, density);
}

/* Our own pictures again, at the panel's size now. Android holds the ones it
 * shows. */
static bool own_again(struct panel *panel) {
  pthread_mutex_lock(&ring_mutex);
  const bool made = own_init(panel);
  if (made) {
    given = -1;
    set++;
  }
  pthread_cond_broadcast(&ring_freed);
  pthread_mutex_unlock(&ring_mutex);
  return made;
}

static bool dense(struct panel *panel, int density) {
  const int before = panel->density;
  panel->density = density;
  if (own_again(panel))
    return true;
  panel->density = before;
  return false;
}

void layer_view(struct panel *panel, int turn, int zoom) {
  const struct panel before = *panel;
  if (panel->lock != lock) {
    panel_view(panel, 0, 100); /* the window's own pictures do not turn */
    return;
  }
  panel_view(panel, turn, zoom);
  if (own_again(panel))
    return;
  LOGE("no pictures of our own at the new size");
  /* The ones before are still there: with the turn and zoom they are for, the
   * guest goes on. Not when the camera's lines came or went, which is another
   * size too. lock() fails without any then, and the server ends. */
  panel_view(panel, before.turn, before.zoom);
  panel->density = before.density;
  if (panel->width == before.width && panel->height == before.height)
    return;
  pthread_mutex_lock(&ring_mutex);
  own_free();
  pthread_mutex_unlock(&ring_mutex);
}

void layer_init(struct panel *panel, ANativeWindow *on) {
  window = on;
  the_panel = panel;
  /* Not by the wall clock, which also counts while the phone sleeps, and which
   * the network or a guest sets: a jump there would end the visit in lock(). */
  pthread_condattr_t clock;
  pthread_condattr_init(&clock);
  pthread_condattr_setclock(&clock, CLOCK_MONOTONIC);
  pthread_cond_init(&ring_freed, &clock);
  pthread_condattr_destroy(&clock);
  pixels_layer = ASurfaceControl_createFromWindow(window, "zygone pixels");
  void *android = dlopen("libandroid.so", RTLD_NOW);
  if (android)
    back_pressure =
        (void (*)(ASurfaceTransaction *, ASurfaceControl *, bool))dlsym(
            android, "ASurfaceTransaction_setEnableBackPressure");
  if (!back_pressure)
    LOGE("no backpressure before Android 12: a picture is lost now and then");
  if (pixels_layer && own_init(panel)) {
    panel->lock = lock;
    panel->post = post;
    panel->dense = dense;
  } else {
    LOGE("no pictures of our own: drawing into the window's");
    panel_view(panel, 0, 100); /* which do not turn, and have its size */
  }
  static const char *const names[OVERLAYS] = {
      "zygone keyboard", "zygone cursor", "zygone menu", "zygone button",
      "zygone pointer"};
  for (int i = 0; i < OVERLAYS; i++)
    overlays[i].layer = ASurfaceControl_createFromWindow(window, names[i]);
  if (overlays[Z_KEYBOARD - Z_KEYBOARD].layer &&
      overlays[Z_MENU - Z_KEYBOARD].layer &&
      overlays[Z_BUTTON - Z_KEYBOARD].layer &&
      overlays[Z_POINTER - Z_KEYBOARD].layer) {
    panel->menu_canvas = menu_canvas;
    panel->menu = menu;
    panel->button = button;
    panel->pointer = pointer;
    panel->keyboard = keyboard;
  }
  if (!panel->gpu)
    return;
  if (!gpu_init()) {
    LOGE("no GPU to wait for");
    return;
  }
  panel->any_fence = any_fence;

  void *library = dlopen("libnativewindow.so", RTLD_NOW);
  if (library) {
    get_handle = (const struct handle *(*)(const AHardwareBuffer *))dlsym(
        library, "AHardwareBuffer_getNativeHandle");
    from_handle =
        (int (*)(const AHardwareBuffer_Desc *, const struct handle *, int32_t,
                 AHardwareBuffer **))dlsym(library,
                                           "AHardwareBuffer_createFromHandle");
  }
  int ends[2];
  if (!get_handle || !from_handle || !client_buffer || !create_image ||
      !destroy_image || !image_texture ||
      pipe2(ends, O_CLOEXEC | O_NONBLOCK) < 0)
    return;
  picture_layers[0] =
      ASurfaceControl_createFromWindow(window, "zygone picture");
  if (!picture_layers[0] || !overlays[Z_CURSOR - Z_KEYBOARD].layer) {
    close(ends[0]);
    close(ends[1]);
    return;
  }
  const AHardwareBuffer_Desc one = {
      .width = 1,
      .height = 1,
      .layers = 1,
      .format = AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
      .usage = AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE |
               AHARDWAREBUFFER_USAGE_COMPOSER_OVERLAY};
  if (AHardwareBuffer_allocate(&one, &blank) != 0) {
    blank = NULL;
    LOGE("no 1x1 buffer to take a picture away with: the guest gets it back "
         "without Android's fence");
  }
  panel->released_fd = ends[0];
  released_write = ends[1];
  panel->adopt = adopt;
  panel->forget = forget;
  panel->show = show;
  panel->cursor = cursor;
}

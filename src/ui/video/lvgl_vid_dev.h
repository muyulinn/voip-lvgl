#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#include <pjmedia/videodev.h>
#include <pjmedia-videodev/videodev.h>
#include <pjmedia-videodev/videodev_imp.h>

/* Slot indices for the dual frame buffer. */
#define LVGL_VID_SLOT_REMOTE 0   /* decoded remote video (PJSIP call stream) */
#define LVGL_VID_SLOT_LOCAL  1   /* local camera preview                     */

/* Factory create function — pass to pjmedia_vid_dev_register_factory().
 * Registers two devices:
 *   idx 0 — "LVGL Canvas Renderer"  → SLOT_REMOTE
 *   idx 1 — "LVGL Local Preview"    → SLOT_LOCAL
 */
pjmedia_vid_dev_factory* lvgl_vid_dev_factory_create(pj_pool_factory* pf);

/* Call after pjmedia_vid_dev_lookup for "LVGL Local Preview" so that
 * create_stream can assign the correct slot based on rend_id. */
void lvgl_vid_dev_set_local_dev_idx(int global_idx);

/* ── Slot-aware frame access ────────────────────────────────────────────── */

/* Acquire frame from the given slot.  Returns 1 if a new frame is ready;
 * caller must call lvgl_vid_dev_release_frame_slot() when done.
 * slot must be LVGL_VID_SLOT_REMOTE or LVGL_VID_SLOT_LOCAL. */
int  lvgl_vid_dev_acquire_frame_slot(int slot, const uint8_t** buf, int* w, int* h);
void lvgl_vid_dev_release_frame_slot(int slot);

/* Write an 8-colour EBU colorbar (BGRA8888) into the given slot. */
void lvgl_vid_dev_put_colorbar(int slot, int w, int h);

/* ── Legacy SLOT_REMOTE wrappers (used by VideoCanvas remote tick and CLI) ─ */

int  lvgl_vid_dev_acquire_frame(const uint8_t** buf, int* w, int* h);
void lvgl_vid_dev_release_frame(void);

/* Copy frame without consuming the dirty flag (snapshot thread safety). */
int  lvgl_vid_dev_copy_frame(uint8_t* dst, int dst_size, int* w, int* h);

#ifdef __cplusplus
}
#endif

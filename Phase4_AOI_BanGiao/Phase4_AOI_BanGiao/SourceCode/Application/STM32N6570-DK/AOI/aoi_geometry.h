/* aoi_geometry.h - M3 geometry for the STM32N6 (Cortex-M55), grown from a C
 * port of src/aoi_pad/geometry.py (Phase3_ML_training). Pure float math on box
 * lists + two small image scans of the grayscale strip (the printed-mark NCC
 * and the bond-wire test). No dynamic allocation, no libraries beyond libm.
 *
 * Pipeline position:  Model 1 detections (per tile) --> merge (seam rules) -->
 *                     fit lattice --> which FOV --> anchor slot #1 -->
 *                     21 numbered slots + MISSING flags --> fitted slot boxes.
 *
 * The merge seam rules, the FOV decision, the mark anchor and the fitted boxes
 * are Phase 4 additions that the Python does not have; Phase 3's host test
 * (deploy/geometry/test_aoi_geometry.c) predates them. They were validated by
 * the one-off scripts in AOI/ (fov_offline.py, mark_offset.py, box_vs_pad.py).
 */
#ifndef AOI_GEOMETRY_H
#define AOI_GEOMETRY_H

#include <stdint.h>

#define AOI_N_WIRED       21
#define AOI_MAX_DETS      96      /* 3 tiles * ~26 pads, pre-merge */

/* Global pad numbering. One capture always inspects a row of AOI_N_WIRED pads,
 * but the die has more than one such window and the operator needs the pad's
 * number on the DIE, not its index in the strip. FOV 1 is pads 1..21; FOV 2 is
 * the second window, whose first pad is number 33 (so 33..53). Only the labels
 * differ - the geometry, the models and the slot indices are identical, so the
 * whole thing is a per-report offset, chosen by aoi_padrow_t.fov. */
#define AOI_FOV1_PAD_BASE 1
#define AOI_FOV2_PAD_BASE 33

/* strip geometry (config/project.yaml : strip / tiling) */
#define AOI_STRIP_W       1732
#define AOI_STRIP_H       256
#define AOI_TILE_W        640
#define AOI_N_TILES       3
/* tiling.x_positions */
extern const int aoi_tile_x[AOI_N_TILES];

/* Rows searched for the printed fiducial ("L" / "+") on either side of the pad
 * row (geometry.py : PLUS_SEARCH_Y). */
#define AOI_PLUS_Y0       60
#define AOI_PLUS_Y1       200

#define AOI_PITCH_HINT    66.0f  /* pad.pitch_px */

/* Which lattice node is wired pad 1.
 *  -1  = auto: the first detection that starts a run of pads carrying a bond
 *        wire (dummy pads at the left of the FOV have bare substrate below
 *        them and are skipped). Works for any FOV along the pad row.
 *  >=0 = force wired pad 1 = lattice node_min + this value (manual override
 *        for a scene where the wire test misfires); skips the wire scan.
 * Tune the override against the LCD: if the slot-1 box sits on real pad N,
 * subtract (N-1); if pads run off the right, subtract more. */
#ifndef AOI_WIRED_PAD1_NODE_OFFSET
#define AOI_WIRED_PAD1_NODE_OFFSET  (-1)
#endif

typedef struct {
    float x1, y1, x2, y2, score;
} aoi_box_t;

typedef struct {
    float x0, pitch, y0, slope;   /* centre of node n = (x0 + n*pitch, y0 + n*slope) */
    int   inliers;
    int   node_min, node_max;
    int   valid;
} aoi_lattice_t;

typedef struct {
    int       present;            /* 0 / 1 */
    aoi_box_t box;                 /* valid only when present */
} aoi_slot_t;

/* How slot 1 was located - printed as `anchor=N` in the AOI log, so the values
 * are fixed (PRIOR2 is Phase 3's, no longer produced but kept for the numbering). */
enum { AOI_ANCHOR_NONE = 0,
       AOI_ANCHOR_PLUS,      /* 1: from the printed mark ("L" / "+")                */
       AOI_ANCHOR_PRIOR2,    /* 2: (retired) fixed offset from the leftmost pad     */
       AOI_ANCHOR_LEFTMOST,  /* 3: leftmost detected pad (last resort / override)   */
       AOI_ANCHOR_WIRE,      /* 4: first pad of the bond-wire run, walking in from the left */
       AOI_ANCHOR_FOV_END    /* 5: the dummy-side end of the wired run              */ };

typedef struct {
    aoi_slot_t    slots[AOI_N_WIRED];   /* slots[i] is wired pad i+1 */
    aoi_lattice_t lattice;
    int           rejected;             /* 0 / 1 */
    const char   *reason;               /* NULL unless rejected */
    int           anchor_kind;          /* AOI_ANCHOR_* */
    int           anchor_node;          /* lattice node of slot 1 (node of slot k = anchor_node + k-1) */
    int           n_present;

    /* Which window of the die this strip shows (classify_fov in aoi_geometry.c):
     * 1 = pads 1..21, 2 = pads 33..53, 0 = undecided. Two independent cues:
     *   wire - dummy (no-wire) pads TRAIL the wired run in FOV 1, LEAD it in FOV 2
     *   mark - the printed fiducial is LEFT of the row in FOV 1 (an "L"),
     *          RIGHT of it in FOV 2 (a "+")
     * Offline on the 387 training strips they agreed 309/309 where both
     * decided, and together decided 382/387. Disagreement -> 0, never a guess. */
    int           fov;
    int           fov_wire;             /* verdict of the wire cue alone (0/1/2) */
    int           fov_mark;             /* verdict of the mark cue alone (0/1/2) */
    int           fov_lead;             /* dummy pads before the wired run (-1 = no run) */
    int           fov_trail;            /* dummy pads after it */
    float         fov_mark_left;        /* best fiducial NCC score left of the row  */
    float         fov_mark_right;       /* ... and right of it (-1 = no room) */
    float         fov_run_first_x;      /* centre x of the first / last pad of the */
    float         fov_run_last_x;       /* wired run (strip px, -1 = no run)       */
    float         fov_mark_left_x;      /* centre x of the best mark match on each */
    float         fov_mark_right_x;     /* side (strip px, -1 = side not searched) */

    /* Where each slot's pad really is. The pads are lithographic: on the board
     * their centres sit on a straight equal-pitch line to 1.4 px and their
     * widths agree to ~2 px, while Model 1's individual boxes are off by up to
     * 8 px in position and 13 px in width. A least-squares line through all the
     * present slots' box centres (x and y, so die tilt is kept) plus the median
     * box size averages that jitter out: 3.3 / 3.9 px worst case measured on
     * the same capture. fit_valid = 0 when too few slots are present. */
    int           fit_valid;
    float         fit_cx0, fit_dcx;     /* centre x of slot i = fit_cx0 + i*fit_dcx */
    float         fit_cy0, fit_dcy;     /* centre y of slot i = fit_cy0 + i*fit_dcy */
    float         fit_w, fit_h;         /* median box width / height            */
} aoi_padrow_t;

/* Box of slot i (0-based) for drawing and for Model 2's crop: the fitted box
 * when the fit is valid (for present AND missing slots), else the raw Model-1
 * box of a present slot. Returns 0 when there is nothing to give. */
int aoi_slot_box(const aoi_padrow_t *row, int i, aoi_box_t *out);

/* ---- box utilities ---- */

/* Non-max suppression in place-ish: reads `in` (n boxes), writes kept boxes to
 * `out` sorted by x1 ascending, returns the kept count. `out` must hold >= n. */
int aoi_nms(const aoi_box_t *in, int n, float iou_thr, aoi_box_t *out);

/* Offset each tile's boxes by aoi_tile_x[i] then NMS-merge. tile_dets[i] holds
 * tile_n[i] boxes in that tile's local coords. Returns merged count into out. */
int aoi_merge_tiles(const aoi_box_t *const tile_dets[AOI_N_TILES],
                    const int tile_n[AOI_N_TILES], float iou_thr, aoi_box_t *out);

/* ---- lattice + slots ---- */

/* Fit an equal-pitch lattice to the box centres. Returns lattice.valid = 0 on
 * failure (too few boxes / no consensus). */
aoi_lattice_t aoi_fit_lattice(const aoi_box_t *boxes, int n, float pitch_hint);

float aoi_lattice_cx(const aoi_lattice_t *L, int node);
float aoi_lattice_cy(const aoi_lattice_t *L, int node);

/* bond-wire anchor debug (last aoi_solve): index into the merged box list that
 * became wired pad 1 (-1 = wire scan failed / disabled), and how many leading
 * no-wire (dummy) pads were skipped to reach it. */
extern int   aoi_wire_dbg_first;
extern int   aoi_wire_dbg_ndummy;

/* Full solve: merged boxes (strip coords) + the grayscale strip (for the FOV
 * cues and the mark / wire anchors; NULL skips them and anchors on the leftmost
 * pad). Fills *row. */
void aoi_solve(const aoi_box_t *boxes, int n, float pitch_hint,
               const uint8_t *strip, int W, int H, aoi_padrow_t *row);

#endif /* AOI_GEOMETRY_H */

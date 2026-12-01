/* aoi_geometry.c - see aoi_geometry.h. C port of src/aoi_pad/geometry.py. */
#include "aoi_geometry.h"
#include "plus_template.h"

#include <math.h>
#include <string.h>

const int aoi_tile_x[AOI_N_TILES] = {0, 546, 1092};

int   aoi_wire_dbg_first  = -1;     /* merged-box index chosen as wired pad 1 */
int   aoi_wire_dbg_ndummy = 0;      /* leading no-wire pads skipped to reach it */

/* geometry.py constants */
#define PLUS_MIN_SCORE          0.60f   /* printed-mark NCC acceptance */
#define LAT_TOL_FRAC            0.30f
#define LAT_MIN_INLIERS         10
#define SLOT_TOL_FRAC           0.45f

/* ------------------------------------------------------------------ small helpers */

static float fmaxf3(float a, float b) { return a > b ? a : b; }
static float fminf3(float a, float b) { return a < b ? a : b; }

static float box_cx(const aoi_box_t *b) { return 0.5f * (b->x1 + b->x2); }
static float box_cy(const aoi_box_t *b) { return 0.5f * (b->y1 + b->y2); }
static float box_area(const aoi_box_t *b) { return (b->x2 - b->x1) * (b->y2 - b->y1); }

static float iou(const aoi_box_t *a, const aoi_box_t *b)
{
    float ix1 = fmaxf3(a->x1, b->x1), iy1 = fmaxf3(a->y1, b->y1);
    float ix2 = fminf3(a->x2, b->x2), iy2 = fminf3(a->y2, b->y2);
    float iw = ix2 - ix1, ih = iy2 - iy1;
    if (iw < 0.0f) iw = 0.0f;
    if (ih < 0.0f) ih = 0.0f;
    float inter = iw * ih;
    float ua = box_area(a) + box_area(b) - inter;
    return ua > 0.0f ? inter / ua : 0.0f;
}

/* insertion sort of an index array by key[], descending or ascending */
static void argsort(int *idx, const float *key, int n, int ascending)
{
    for (int i = 0; i < n; ++i) idx[i] = i;
    for (int i = 1; i < n; ++i) {
        int cur = idx[i];
        float k = key[cur];
        int j = i - 1;
        while (j >= 0 && (ascending ? key[idx[j]] > k : key[idx[j]] < k)) {
            idx[j + 1] = idx[j];
            --j;
        }
        idx[j + 1] = cur;
    }
}

/* median of a[] (a is modified: partially sorted). numpy semantics: mean of the
 * two middle elements for even n. */
static float median_inplace(float *a, int n)
{
    if (n <= 0) return 0.0f;
    for (int i = 1; i < n; ++i) {
        float v = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; --j; }
        a[j + 1] = v;
    }
    if (n & 1) return a[n / 2];
    return 0.5f * (a[n / 2 - 1] + a[n / 2]);
}

/* least-squares fit  y = a + b*x  (closed form, replaces np.linalg.lstsq) */
static void linfit2(const float *x, const float *y, int n, float *a, float *b)
{
    float Sx = 0, Sy = 0, Sxx = 0, Sxy = 0;
    for (int i = 0; i < n; ++i) {
        Sx += x[i]; Sy += y[i];
        Sxx += x[i] * x[i]; Sxy += x[i] * y[i];
    }
    float den = n * Sxx - Sx * Sx;
    if (fabsf(den) < 1e-6f) { *b = 0.0f; *a = n ? Sy / n : 0.0f; return; }
    *b = (n * Sxy - Sx * Sy) / den;
    *a = (Sy - *b * Sx) / n;
}

/* ------------------------------------------------------------------ NMS */

int aoi_nms(const aoi_box_t *in, int n, float iou_thr, aoi_box_t *out)
{
    if (n <= 0) return 0;
    if (n > AOI_MAX_DETS) n = AOI_MAX_DETS;

    /* key: score if any box carries one, else area (geometry.py behaviour) */
    int has_score = 0;
    for (int i = 0; i < n; ++i) if (in[i].score != 0.0f) { has_score = 1; break; }

    float key[AOI_MAX_DETS];
    for (int i = 0; i < n; ++i)
        key[i] = has_score ? in[i].score : box_area(&in[i]);

    int order[AOI_MAX_DETS];
    argsort(order, key, n, /*ascending=*/0);

    aoi_box_t keep[AOI_MAX_DETS];
    int nk = 0;
    for (int oi = 0; oi < n; ++oi) {
        const aoi_box_t *b = &in[order[oi]];
        int ok = 1;
        for (int k = 0; k < nk; ++k)
            if (iou(b, &keep[k]) >= iou_thr) { ok = 0; break; }
        if (ok) keep[nk++] = *b;
    }

    /* sort kept by x1 ascending */
    float kx[AOI_MAX_DETS];
    for (int i = 0; i < nk; ++i) kx[i] = keep[i].x1;
    int kord[AOI_MAX_DETS];
    argsort(kord, kx, nk, /*ascending=*/1);
    for (int i = 0; i < nk; ++i) out[i] = keep[kord[i]];
    return nk;
}

/* A pad cut by a tile's inner edge gives a cut-off box in that tile (the model
 * can only box the half it sees), and NMS keeps whichever box scores higher -
 * sometimes the cut one. Measured on the board (FOV 2, 2026-09-18): the box of
 * the pad straddling x=640 was 22 px wide for a 45 px pad and ended at x=637,
 * and the worst other misfits sat on the 546 / 1186 seams too. The tiles
 * overlap by 94 px, more than a pad (~46 px) plus both margins, so a pad cut by
 * one tile's edge is always whole inside its neighbour. Such boxes are
 * therefore demoted, not dropped: the whole box from the neighbour wins
 * whenever it exists, the cut one still stands in if the neighbour missed the
 * pad. */
#define SEAM_MARGIN      4.0f
#define SEAM_SCORE_MULT  0.1f
#define SEAM_OVERLAP     94.0f   /* tile overlap: 640 - 546 */

int aoi_merge_tiles(const aoi_box_t *const tile_dets[AOI_N_TILES],
                    const int tile_n[AOI_N_TILES], float iou_thr, aoi_box_t *out)
{
    aoi_box_t buf[AOI_MAX_DETS];
    int m = 0;
    for (int t = 0; t < AOI_N_TILES; ++t) {
        float dx = (float)aoi_tile_x[t];
        for (int i = 0; i < tile_n[t] && m < AOI_MAX_DETS; ++i) {
            aoi_box_t b = tile_dets[t][i];
            if (b.score == 0.0f) b.score = 1.0f;
            int cut_left  = (t > 0)               && (b.x1 <= SEAM_MARGIN);
            int cut_right = (t < AOI_N_TILES - 1) && (b.x2 >= (float)AOI_TILE_W - SEAM_MARGIN);
            if (cut_left || cut_right) b.score *= SEAM_SCORE_MULT;

            /* Whole pads in the overlap are seen by both tiles, and the box
             * from the tile where the pad sits nearer the edge is the worse
             * one (a CNN is least accurate near its input border): on the
             * board those boxes came out ~10 px high, pads 7 and 15 of FOV 1.
             * Rank by distance to the inner edge so the more central copy
             * wins: x0.5 at the edge rising to x1 at one overlap width in. */
            float c  = 0.5f * (b.x1 + b.x2);
            float de = 1e9f;
            if (t > 0)               de = c;
            if (t < AOI_N_TILES - 1) de = fminf3(de, (float)AOI_TILE_W - c);
            if (de < SEAM_OVERLAP)   b.score *= 0.5f + 0.5f * (de / SEAM_OVERLAP);
            b.x1 += dx; b.x2 += dx;
            buf[m++] = b;
        }
    }
    return aoi_nms(buf, m, iou_thr, out);
}

/* ------------------------------------------------------------------ lattice */

float aoi_lattice_cx(const aoi_lattice_t *L, int node) { return L->x0 + node * L->pitch; }
float aoi_lattice_cy(const aoi_lattice_t *L, int node) { return L->y0 + node * L->slope; }

aoi_lattice_t aoi_fit_lattice(const aoi_box_t *boxes, int n, float pitch_hint)
{
    aoi_lattice_t L;
    memset(&L, 0, sizeof L);
    if (n < LAT_MIN_INLIERS) return L;
    if (n > AOI_MAX_DETS) n = AOI_MAX_DETS;

    float cx[AOI_MAX_DETS], cy[AOI_MAX_DETS], key[AOI_MAX_DETS];
    for (int i = 0; i < n; ++i) { cx[i] = box_cx(&boxes[i]); cy[i] = box_cy(&boxes[i]); key[i] = cx[i]; }
    int ord[AOI_MAX_DETS];
    argsort(ord, key, n, /*ascending=*/1);
    float sx[AOI_MAX_DETS], sy[AOI_MAX_DETS];
    for (int i = 0; i < n; ++i) { sx[i] = cx[ord[i]]; sy[i] = cy[ord[i]]; }

    /* pitch = median of gaps below 1.5*median-gap, clamped to [0.6,1.6]*hint */
    float gaps[AOI_MAX_DETS];
    int ng = n - 1;
    for (int i = 0; i < ng; ++i) gaps[i] = sx[i + 1] - sx[i];
    float pitch = pitch_hint;
    if (ng > 0) {
        float tmp[AOI_MAX_DETS];
        memcpy(tmp, gaps, ng * sizeof(float));
        float med = median_inplace(tmp, ng);
        float small[AOI_MAX_DETS];
        int ns = 0;
        for (int i = 0; i < ng; ++i) if (gaps[i] < 1.5f * med) small[ns++] = gaps[i];
        pitch = ns ? median_inplace(small, ns) : pitch_hint;
    }
    if (!(0.6f * pitch_hint < pitch && pitch < 1.6f * pitch_hint)) pitch = pitch_hint;

    /* RANSAC over anchor candidates = every box centre */
    float best_nodes[AOI_MAX_DETS];
    int best_inl[AOI_MAX_DETS];
    int best_count = -1;
    for (int a = 0; a < n; ++a) {
        float anchor = sx[a];
        int cnt = 0;
        float nodes[AOI_MAX_DETS];
        int inl[AOI_MAX_DETS];
        for (int i = 0; i < n; ++i) {
            float k = roundf((sx[i] - anchor) / pitch);
            float resid = fabsf(sx[i] - (anchor + k * pitch));
            nodes[i] = k;
            inl[i] = resid < LAT_TOL_FRAC * pitch;
            if (inl[i]) ++cnt;
        }
        if (cnt > best_count) {
            best_count = cnt;
            memcpy(best_nodes, nodes, n * sizeof(float));
            memcpy(best_inl, inl, n * sizeof(int));
        }
    }
    if (best_count < LAT_MIN_INLIERS) return L;

    /* shift inlier node numbers so the minimum is 0, LS-refine x0/pitch, y0/slope */
    float nmin = 1e9f;
    for (int i = 0; i < n; ++i) if (best_inl[i] && best_nodes[i] < nmin) nmin = best_nodes[i];
    float fx[AOI_MAX_DETS], fy[AOI_MAX_DETS], fs[AOI_MAX_DETS];
    int m = 0;
    float smax = 0;
    for (int i = 0; i < n; ++i) {
        if (!best_inl[i]) continue;
        float s = best_nodes[i] - nmin;
        fs[m] = s; fx[m] = sx[i]; fy[m] = sy[i];
        if (s > smax) smax = s;
        ++m;
    }
    float x0, p2, y0, sl;
    linfit2(fs, fx, m, &x0, &p2);
    linfit2(fs, fy, m, &y0, &sl);

    L.x0 = x0; L.pitch = p2; L.y0 = y0; L.slope = sl;
    L.inliers = best_count;
    L.node_min = 0;
    L.node_max = (int)smax;
    L.valid = 1;
    return L;
}

/* ------------------------------------------------------------------ printed fiducial */

/* geometry.py::find_plus_mark - OpenCV matchTemplate(TM_CCOEFF_NORMED). The one
 * 32x32 "+" template also matches the printed "L" left of pad 1 (~0.86 on both),
 * which is what lets classify_fov() tell the two windows apart. */

static float s_tc[AOI_TMPL_W * AOI_TMPL_H];   /* centred template */
static float s_tnorm = 0.0f;                  /* sqrt(sum tc^2) */

/* Normalised cross-correlation of the template against the strip window whose
 * top-left is (x,y). Two-pass (subtract mean before squaring) for float32
 * accuracy near the ~0.60 threshold. */
static float ncc_at(const uint8_t *strip, int W, int x, int y)
{
    const int TW = AOI_TMPL_W, TH = AOI_TMPL_H, N = TW * TH;
    float sI = 0.0f;
    for (int ty = 0; ty < TH; ++ty) {
        const uint8_t *row = &strip[(y + ty) * W + x];
        for (int tx = 0; tx < TW; ++tx) sI += (float)row[tx];
    }
    float im = sI / N, iss = 0.0f, sti = 0.0f;
    for (int ty = 0; ty < TH; ++ty) {
        const uint8_t *row = &strip[(y + ty) * W + x];
        const float *trow = &s_tc[ty * TW];
        for (int tx = 0; tx < TW; ++tx) {
            float d = (float)row[tx] - im;
            iss += d * d;
            sti += trow[tx] * d;
        }
    }
    if (iss < 1e-3f) return -2.0f;
    return sti / (s_tnorm * sqrtf(iss));
}

static void plus_tmpl_init(void)
{
    const int TW = AOI_TMPL_W, TH = AOI_TMPL_H;
    if (s_tnorm != 0.0f) return;
    double s = 0.0;
    for (int i = 0; i < TW * TH; ++i) s += aoi_plus_tmpl[i];
    float tmean = (float)(s / (TW * TH));
    double ss = 0.0;
    for (int i = 0; i < TW * TH; ++i) {
        s_tc[i] = (float)aoi_plus_tmpl[i] - tmean;
        ss += (double)s_tc[i] * s_tc[i];
    }
    s_tnorm = (float)sqrt(ss);
    if (s_tnorm < 1e-6f) s_tnorm = 1e-6f;
}

/* Best template NCC with the template's top-left anywhere in x [xa, xb - TW],
 * y [ya, yb - TH]. Coarse step 4 then step 1 in a +-4 box around the peak
 * (the offline check used an exhaustive search; step 4 is well inside the
 * ~15 px mark). -1 when the window cannot hold the template. */
static float plus_best_in(const uint8_t *strip, int W, int H, int xa, int xb, int ya, int yb,
                          float *best_cx)
{
    const int TW = AOI_TMPL_W, TH = AOI_TMPL_H;
    plus_tmpl_init();
    *best_cx = -1.0f;
    if (xa < 0) xa = 0;
    if (xb > W) xb = W;
    if (ya < 0) ya = 0;
    if (yb > H) yb = H;
    int rx1 = xb - TW, ry1 = yb - TH;
    if (rx1 < xa || ry1 < ya) return -1.0f;

    float best = -2.0f; int bx = xa, by = ya;
    for (int y = ya; y <= ry1; y += 4)
        for (int x = xa; x <= rx1; x += 4) {
            float r = ncc_at(strip, W, x, y);
            if (r > best) { best = r; bx = x; by = y; }
        }
    int fx0 = bx - 4 < xa ? xa : bx - 4, fx1 = bx + 4 > rx1 ? rx1 : bx + 4;
    int fy0 = by - 4 < ya ? ya : by - 4, fy1 = by + 4 > ry1 ? ry1 : by + 4;
    int cx = bx;
    for (int y = fy0; y <= fy1; ++y)
        for (int x = fx0; x <= fx1; ++x) {
            float r = ncc_at(strip, W, x, y);
            if (r > best) { best = r; cx = x; }
        }
    *best_cx = (float)(cx + TW / 2);
    return best;
}

/* ------------------------------------------------- bond-wire presence test
 * A wired pad has a thin bright bond-wire trace that continues well below the
 * pad body; a dummy pad ends at the pad body with only dark substrate below.
 * For each pad column we walk top-to-bottom: once we have seen the pad body
 * (a row with many bright px), count the rows further down that carry a thin
 * bright streak (a wire). Adapts to pad height and strip tilt - no fixed band.
 * Tuned on real aoi_strip_gray dumps: dummy -> 0..3 streak rows, wired -> 14+. */
#define WIRE_HALF_W        30      /* +-px around the pad centre to scan       */
#define WIRE_MARGIN        50.0f   /* "bright" = substrate + this              */
#define WIRE_BODY_MIN      22      /* >= this many bright px in a row => body  */
#define WIRE_THIN_LO       1
#define WIRE_THIN_HI       16      /* 1..16 bright px in a row => a wire streak */
#define WIRE_MIN_STREAK    10      /* >= this many streak rows below body => wired */
#define WIRE_RUN_WINDOW    5       /* confirm the run start over this many pads */
#define WIRE_RUN_CONFIRM   3       /* ... at least this many of them wired      */

/* substrate = median brightness of the strip's bottom rows, sampled midway
 * between consecutive pad centres (sx sorted ascending). */
static float wire_substrate(const uint8_t *strip, int W, int H,
                            const float *sx, int n)
{
    int y0 = H - 24, y1 = H - 4;
    if (y0 < 0) y0 = 0;
    float samp[AOI_MAX_DETS];
    int m = 0;
    for (int i = 0; i + 1 < n && m < AOI_MAX_DETS; ++i) {
        int gx = (int)(0.5f * (sx[i] + sx[i + 1]));
        if (gx < 1 || gx >= W - 1) continue;
        float s = 0.0f; int cnt = 0;
        for (int y = y0; y <= y1; ++y)
            for (int x = gx - 1; x <= gx + 1; ++x) { s += (float)strip[(uint32_t)y * W + x]; ++cnt; }
        samp[m++] = cnt ? s / (float)cnt : 0.0f;
    }
    if (m == 0) return 60.0f;
    return median_inplace(samp, m);
}

/* 1 if a bond-wire streak runs below the pad centred at cx; 0 for a dummy pad
 * (bare substrate below the body). Row-major - aoi_strip_gray is in PSRAM. */
static int pad_has_wire(const uint8_t *strip, int W, int H, float cx, float sub)
{
    int xa = (int)(cx + 0.5f) - WIRE_HALF_W;
    int xb = (int)(cx + 0.5f) + WIRE_HALF_W;
    if (xa < 0) xa = 0;
    if (xb > W - 1) xb = W - 1;
    int thr = (int)(sub + WIRE_MARGIN);
    int y0  = H / 6;                     /* nothing of interest above ~y42 */

    int seen_body = 0, streak = 0;
    for (int y = y0; y < H; ++y) {
        const uint8_t *r = &strip[(uint32_t)y * W + xa];
        int bw = 0;
        for (int x = xa; x <= xb; ++x) if (*r++ > thr) ++bw;
        if (bw >= WIRE_BODY_MIN) {
            seen_body = 1;
        } else if (seen_body && bw >= WIRE_THIN_LO && bw <= WIRE_THIN_HI) {
            if (++streak >= WIRE_MIN_STREAK) return 1;
        }
    }
    return 0;
}

/* Scan the detections for the first one that begins a run of wired pads.
 * Returns its index into boxes[], or -1 (no strip / no clear run). */
static int find_wired_first(const uint8_t *strip, int W, int H,
                            const aoi_box_t *boxes, int n)
{
    aoi_wire_dbg_ndummy = 0;
    if (!strip || n < WIRE_RUN_CONFIRM) return -1;
    if (n > AOI_MAX_DETS) n = AOI_MAX_DETS;

    float cx[AOI_MAX_DETS];
    int   ord[AOI_MAX_DETS];
    for (int i = 0; i < n; ++i) cx[i] = box_cx(&boxes[i]);
    argsort(ord, cx, n, /*ascending=*/1);
    float sx[AOI_MAX_DETS];
    for (int i = 0; i < n; ++i) sx[i] = cx[ord[i]];

    float sub = wire_substrate(strip, W, H, sx, n);

    /* lazy + memoised: usually only a handful of pads get tested */
    signed char wm[AOI_MAX_DETS];
    for (int i = 0; i < n; ++i) wm[i] = -1;
    #define WIRED_AT(k) (wm[k] >= 0 ? wm[k] \
                         : (wm[k] = (signed char)pad_has_wire(strip, W, H, sx[k], sub)))

    for (int i = 0; i < n; ++i) {
        if (!WIRED_AT(i)) continue;
        int hit = 0;
        for (int j = i; j < n && j < i + WIRE_RUN_WINDOW; ++j)
            if (WIRED_AT(j)) ++hit;
        if (hit >= WIRE_RUN_CONFIRM) {
            aoi_wire_dbg_ndummy = i;
            return ord[i];
        }
    }
    #undef WIRED_AT
    return -1;
}

/* ------------------------------------------------------------------ which FOV */

#define FOV_ROW_TOL      40.0f   /* keep boxes within this of the row's median cy */
#define FOV_MARK_Y0      AOI_PLUS_Y0
#define FOV_MARK_Y1      AOI_PLUS_Y1
#define FOV_MARK_MIN     PLUS_MIN_SCORE
#define FOV_MARK_TO_PAD  0.80f   /* mark centre <-> nearest wired pad centre, pitches */

/* Decide which window of the die the strip shows. Two cues, each of which can
 * abstain; a disagreement is reported as undecided rather than resolved.
 *
 * wire: classify every pad in the row wired / dummy (pad_has_wire, the same
 *       test the anchor uses), then find where the wired run starts (3 of the
 *       next 5 pads wired - find_wired_first's rule) and, mirrored, where it
 *       ends. FOV 2 shows its 2 dummy pads before the run, FOV 1 its dummies
 *       after it (2-4 depending on how far right the die sits).
 * mark: the "+" template matches the printed "+" right of pad 53 AND the "L"
 *       left of pad 1 (~0.86 on both, noted in geometry.py). Search left of the
 *       first pad and right of the last; whichever side alone clears the
 *       threshold names the window.
 *
 * Boxes far from the row's median height are dropped first: Model 1 now and
 * then fires on the bond-wire routing below the pads, and those would count as
 * extra pads. `boxes` must be x-sorted (dedup_sorted's output). */
static void classify_fov(const uint8_t *strip, int W, int H,
                         const aoi_box_t *boxes, int n, aoi_padrow_t *row)
{
    row->fov = row->fov_wire = row->fov_mark = 0;
    row->fov_lead = row->fov_trail = -1;
    row->fov_mark_left = row->fov_mark_right = -1.0f;
    row->fov_run_first_x = row->fov_run_last_x = -1.0f;
    row->fov_mark_left_x = row->fov_mark_right_x = -1.0f;
    if (!strip || n < WIRE_RUN_CONFIRM) return;
    if (n > AOI_MAX_DETS) n = AOI_MAX_DETS;

    float tmp[AOI_MAX_DETS];
    for (int i = 0; i < n; ++i) tmp[i] = box_cy(&boxes[i]);
    float med = median_inplace(tmp, n);

    float sx[AOI_MAX_DETS];
    float x_first = 1e9f, x_last = -1e9f;
    int m = 0;
    for (int i = 0; i < n; ++i) {
        if (fabsf(box_cy(&boxes[i]) - med) > FOV_ROW_TOL) continue;
        sx[m++] = box_cx(&boxes[i]);
        if (boxes[i].x1 < x_first) x_first = boxes[i].x1;
        if (boxes[i].x2 > x_last)  x_last  = boxes[i].x2;
    }
    if (m < WIRE_RUN_CONFIRM) return;

    /* --- wire cue --- */
    float sub = wire_substrate(strip, W, H, sx, m);
    signed char wm[AOI_MAX_DETS];
    for (int i = 0; i < m; ++i) wm[i] = (signed char)pad_has_wire(strip, W, H, sx[i], sub);

    int lead = -1, last = -1;
    for (int i = 0; i < m && lead < 0; ++i) {
        if (!wm[i]) continue;
        int hit = 0;
        for (int j = i; j < m && j < i + WIRE_RUN_WINDOW; ++j) hit += wm[j];
        if (hit >= WIRE_RUN_CONFIRM) lead = i;
    }
    for (int i = m - 1; i >= 0 && last < 0; --i) {
        if (!wm[i]) continue;
        int hit = 0;
        for (int j = i; j >= 0 && j > i - WIRE_RUN_WINDOW; --j) hit += wm[j];
        if (hit >= WIRE_RUN_CONFIRM) last = i;
    }
    if (lead >= 0 && last >= lead) {
        row->fov_lead  = lead;
        row->fov_trail = m - 1 - last;
        row->fov_run_first_x = sx[lead];
        row->fov_run_last_x  = sx[last];
        if (row->fov_lead >= 2 && row->fov_trail <= 1)      row->fov_wire = 2;
        else if (row->fov_trail >= 2 && row->fov_lead <= 1) row->fov_wire = 1;
    }

    /* --- mark cue --- */
    row->fov_mark_left  = plus_best_in(strip, W, H, 0, (int)x_first + 4,
                                       FOV_MARK_Y0, FOV_MARK_Y1, &row->fov_mark_left_x);
    row->fov_mark_right = plus_best_in(strip, W, H, (int)x_last - 4, W,
                                       FOV_MARK_Y0, FOV_MARK_Y1, &row->fov_mark_right_x);
    int l_ok = row->fov_mark_left  >= FOV_MARK_MIN;
    int r_ok = row->fov_mark_right >= FOV_MARK_MIN;
    if (l_ok && !r_ok)      row->fov_mark = 1;
    else if (r_ok && !l_ok) row->fov_mark = 2;

    /* --- combine: agreement or a single voice; conflict -> undecided --- */
    if (row->fov_wire && row->fov_mark)
        row->fov = (row->fov_wire == row->fov_mark) ? row->fov_wire : 0;
    else
        row->fov = row->fov_wire ? row->fov_wire : row->fov_mark;
}

/* ------------------------------------------------------------------ fitted slot boxes */

#define FIT_MIN_SLOTS    6
#define FIT_REJECT_FRAC  0.25f   /* drop centres further than this x pitch from the line */

/* Least-squares line through the present slots' box centres (slot index ->
 * x, and -> y for tilt), one pass of outlier rejection, median box size. */
static void fit_slot_boxes(aoi_padrow_t *row)
{
    float si[AOI_N_WIRED], cx[AOI_N_WIRED], cy[AOI_N_WIRED];
    float w[AOI_N_WIRED], h[AOI_N_WIRED];
    int m = 0;

    row->fit_valid = 0;
    for (int i = 0; i < AOI_N_WIRED; ++i) {
        if (!row->slots[i].present) continue;
        const aoi_box_t *b = &row->slots[i].box;
        si[m] = (float)i; cx[m] = box_cx(b); cy[m] = box_cy(b);
        w[m] = b->x2 - b->x1; h[m] = b->y2 - b->y1;
        ++m;
    }
    if (m < FIT_MIN_SLOTS) return;

    float ax, bx, ay, by;
    linfit2(si, cx, m, &ax, &bx);
    linfit2(si, cy, m, &ay, &by);

    /* One rejection pass: a merged/split detection must not bend the line. */
    int k = 0;
    for (int j = 0; j < m; ++j) {
        if (fabsf(cx[j] - (ax + bx * si[j])) > FIT_REJECT_FRAC * bx) continue;
        si[k] = si[j]; cx[k] = cx[j]; cy[k] = cy[j]; w[k] = w[j]; h[k] = h[j];
        ++k;
    }
    if (k >= FIT_MIN_SLOTS && k < m) {
        linfit2(si, cx, k, &ax, &bx);
        linfit2(si, cy, k, &ay, &by);
        m = k;
    }
    if (bx < 40.0f || bx > 100.0f) return;   /* nonsense pitch: keep raw boxes */

    row->fit_cx0 = ax; row->fit_dcx = bx;
    row->fit_cy0 = ay; row->fit_dcy = by;
    row->fit_w = median_inplace(w, m);
    row->fit_h = median_inplace(h, m);
    row->fit_valid = 1;
}

int aoi_slot_box(const aoi_padrow_t *row, int i, aoi_box_t *out)
{
    if (i < 0 || i >= AOI_N_WIRED) return 0;
    if (row->fit_valid) {
        float cx = row->fit_cx0 + (float)i * row->fit_dcx;
        float cy = row->fit_cy0 + (float)i * row->fit_dcy;
        out->x1 = cx - 0.5f * row->fit_w;  out->x2 = cx + 0.5f * row->fit_w;
        out->y1 = cy - 0.5f * row->fit_h;  out->y2 = cy + 0.5f * row->fit_h;
        out->score = row->slots[i].present ? row->slots[i].box.score : 0.0f;
        return 1;
    }
    if (!row->slots[i].present) return 0;
    *out = row->slots[i].box;
    return 1;
}

/* ------------------------------------------------------------------ anchor + solve */

static int anchor_slot1(const aoi_lattice_t *L, const uint8_t *strip, int W, int H,
                        const aoi_box_t *boxes, int n, int *kind)
{
    aoi_wire_dbg_first = -1;

    /* Primary: first detection that starts a bond-wire run. Skips the dummy
     * pads that lead a mid-die FOV (e.g. pads 33..53). Always run for the
     * debug counters even when a manual override is in force. */
    int fj = find_wired_first(strip, W, H, boxes, n);

#if (AOI_WIRED_PAD1_NODE_OFFSET) >= 0
    (void)fj;
    *kind = AOI_ANCHOR_LEFTMOST;
    {
        int n1 = L->node_min + (AOI_WIRED_PAD1_NODE_OFFSET);
        if (n1 > L->node_max) n1 = L->node_max;
        return n1;
    }
#else
    if (fj >= 0) {
        aoi_wire_dbg_first = fj;
        int node = (int)floorf((box_cx(&boxes[fj]) - L->x0) / L->pitch + 0.5f);
        if (node < L->node_min) node = L->node_min;
        if (node > L->node_max) node = L->node_max;
        *kind = AOI_ANCHOR_WIRE;
        return node;
    }
    /* Fallback: leftmost detected pad is wired pad 1. */
    *kind = AOI_ANCHOR_LEFTMOST;
    return L->node_min;
#endif
}

static void reject(aoi_padrow_t *row, const aoi_lattice_t *L, const char *why)
{
    memset(row, 0, sizeof *row);
    for (int i = 0; i < AOI_N_WIRED; ++i) row->slots[i].present = 0;
    if (L) row->lattice = *L;
    row->rejected = 1;
    row->reason = why;
}

/* Collapse split detections of one pad: x-sort, then merge any two centres
 * closer than DEDUP_FRAC*pitch_hint, keeping the higher-score box. */
#define DEDUP_FRAC 0.45f
static int dedup_sorted(const aoi_box_t *in, int n, float pitch_hint, aoi_box_t *out)
{
    if (n > AOI_MAX_DETS) n = AOI_MAX_DETS;
    float k[AOI_MAX_DETS];
    int   o[AOI_MAX_DETS];
    for (int i = 0; i < n; ++i) k[i] = box_cx(&in[i]);
    argsort(o, k, n, /*ascending=*/1);

    int m = 0;
    for (int i = 0; i < n; ++i) {
        const aoi_box_t *b = &in[o[i]];
        if (m > 0 && (box_cx(b) - box_cx(&out[m - 1])) < DEDUP_FRAC * pitch_hint) {
            if (b->score > out[m - 1].score) out[m - 1] = *b;
        } else {
            out[m++] = *b;
        }
    }
    return m;
}

void aoi_solve(const aoi_box_t *boxes_in, int n_in, float pitch_hint,
               const uint8_t *strip, int W, int H, aoi_padrow_t *row)
{
    memset(row, 0, sizeof *row);
    if (n_in < 12) { reject(row, NULL, "too few detections"); return; }

    aoi_box_t boxes[AOI_MAX_DETS];
    int n = dedup_sorted(boxes_in, n_in, pitch_hint, boxes);
    if (n < 12) { reject(row, NULL, "too few detections"); return; }

    aoi_lattice_t L = aoi_fit_lattice(boxes, n, pitch_hint);
    if (!L.valid) { reject(row, NULL, "lattice fit failed"); return; }

    int span = L.node_max - L.node_min + 1;
    if (span < 18 || span > 32) { reject(row, &L, "node span out of range"); return; }
    if (L.pitch < 55.0f || L.pitch > 80.0f) { reject(row, &L, "pitch out of range"); return; }

    /* Which window first: it decides which END of the wired run to trust.
     * Each window's pads next to its dummies carry straight traces and are
     * unambiguous (FOV 1: pad 21 then 4 dummies; FOV 2: 2 dummies then pad
     * 33), while its other end has traces bent sideways right under the pad
     * (FOV 1 pads 1-3, FOV 2 pads 51-53) that the wire test only sometimes
     * sees. anchor_slot1() walks in from the left, so in FOV 1 a missed bend
     * shifted every pad number: seen on the board as lead=3 -> pad 4 labelled
     * pad 1, while a capture of the same die a few seconds later got lead=0. */
    classify_fov(strip, W, H, boxes, n, row);

    int kind;
    int n1 = anchor_slot1(&L, strip, W, H, boxes, n, &kind);
    /* Best anchor: the printed mark itself. Measured on the 387 training
     * strips where the numbering was trusted: pad 1's centre sits 0.797 pitch
     * right of the "L" (0.774..0.814, n=142), the "+" sits 0.807 pitch right of
     * pad 53's centre (0.793..0.821 p5..p95, n=162). A pad is 1 pitch, so
     * rounding has ~0.3 pitch of slack either way. Independent of the wire
     * test, which misses bent traces at one end and trailing wires at the
     * other often enough (15 of 158 FOV 1 strips disagreed between the two
     * ends). */
    if (row->fov == 1 && row->fov_mark_left >= FOV_MARK_MIN) {
        float x1 = row->fov_mark_left_x + FOV_MARK_TO_PAD * L.pitch;
        n1 = (int)floorf((x1 - L.x0) / L.pitch + 0.5f);
        kind = AOI_ANCHOR_PLUS;
    } else if (row->fov == 2 && row->fov_mark_right >= FOV_MARK_MIN) {
        float x53 = row->fov_mark_right_x - FOV_MARK_TO_PAD * L.pitch;
        n1 = (int)floorf((x53 - L.x0) / L.pitch + 0.5f) - (AOI_N_WIRED - 1);
        kind = AOI_ANCHOR_PLUS;
    }
    /* Next best: the end of the wired run next to the dummies - only when a
     * dummy is actually seen past that end, otherwise the true pad 21 (or 33)
     * may be out of the strip and the run ends one pad short. */
    else if (row->fov == 1 && row->fov_run_last_x >= 0.0f && row->fov_trail >= 1) {
        int nl = (int)floorf((row->fov_run_last_x - L.x0) / L.pitch + 0.5f);
        n1 = nl - (AOI_N_WIRED - 1);
        kind = AOI_ANCHOR_FOV_END;
    } else if (row->fov == 2 && row->fov_run_first_x >= 0.0f && row->fov_lead >= 1) {
        n1 = (int)floorf((row->fov_run_first_x - L.x0) / L.pitch + 0.5f);
        kind = AOI_ANCHOR_FOV_END;
    }

    float tol = SLOT_TOL_FRAC * L.pitch;
    int used[AOI_MAX_DETS];
    memset(used, 0, sizeof used);

    row->lattice = L;
    row->anchor_kind = kind;
    row->anchor_node = n1;
    int n_present = 0;

    for (int i = 0; i < AOI_N_WIRED; ++i) {
        float exp_x = aoi_lattice_cx(&L, n1 + i);
        int best_j = -1;
        float best_d = tol;
        for (int j = 0; j < n; ++j) {
            if (used[j]) continue;
            float d = fabsf(box_cx(&boxes[j]) - exp_x);
            if (d < best_d) { best_d = d; best_j = j; }
        }
        row->slots[i].present = (best_j >= 0);
        if (best_j >= 0) {
            used[best_j] = 1;
            row->slots[i].box = boxes[best_j];
            ++n_present;
        }
    }
    row->n_present = n_present;
    fit_slot_boxes(row);

    if (L.inliers < 12) { row->rejected = 1; row->reason = "too few lattice inliers"; }
    else if (n_present < 12) { row->rejected = 1; row->reason = "too few slots filled"; }
}

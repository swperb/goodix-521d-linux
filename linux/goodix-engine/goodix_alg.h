/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * goodix_alg.h - calling convention for the Goodix "Milan_v_3.01.09.11"
 * fingerprint algorithm exported by GoodixEngineAdapter.dll (x64, MS ABI).
 *
 * Written from reverse-engineering notes; declarations only. All exports
 * use the Microsoft x64 calling convention. Resolve them by name from the
 * PE loader and cast to the pfn_* types below.
 *
 * Tags used in the comments:
 *   [V] verified from code (decompiler output plus disassembly) and/or Windows logs
 *   [I] inferred: consistent with the code, but not directly proven
 *   [?] unknown or guessed
 *
 * IMPORTANT: every piece of algorithm state is a DLL global (calibration,
 * preprocessor mode, enroll mode, identify feature cache). Nothing is
 * thread-safe and there is no lock. Use one thread and one enroll
 * session at a time.
 */
#ifndef GOODIX_ALG_H
#define GOODIX_ALG_H

#include <stdint.h>
#include <stddef.h>

#ifndef WINAPI
#define WINAPI __attribute__((ms_abi))
#endif

/* ------------------------------------------------------------------ */
/* Sensor constants for 27c6:521d (chip GF5298, id 0x220fa6)           */
/* ------------------------------------------------------------------ */
/* The exact algorithm version this code was reverse-engineered against. All
 * the struct offsets, the sensor-type table and the call signatures here come
 * from this build; a different version may lay them out differently, so the
 * helper refuses to run on anything else. getAlgorithmVersion() returns it. */
#define GX_ALG_VERSION      "Milan_v_3.01.09.11"

#define GX_SENSOR_TYPE      12      /* [V] Windows passes 12 (logs + table) */
#define GX_WIDTH            80      /* [V] cols */
#define GX_HEIGHT           64      /* [V] rows */
#define GX_RAW_BYTES        (GX_WIDTH * GX_HEIGHT * 2)   /* 10240, u16 12-bit */
#define GX_IMG_BYTES        (GX_WIDTH * GX_HEIGHT)       /* 5120, u8 output   */
#define GX_AUX_BYTES        0x4c98  /* preprocessor memsets this many [V]       */
#define GX_AUX_USED         0x4c90  /* bytes the engine keeps and passes on [V] */
#define GX_CALIDATA_LEN     0x224b0 /* preprocess_get_calidata_len() [V]       */
#define GX_CALIB_STATE_LEN  0x3048c /* preprocessor_get_CalibParam() size [V]  */

/* Windows engine configuration for this sensor (engine log) [V] */
#define GX_WIN_MAX_TEMPLATES   50   /* "MaxTmp"; enrolStartEx clamps to 50 */
#define GX_WIN_ENROLL_SAMPLES  18   /* "GeneralSamples" */
#define GX_WIN_MIN_COVERAGE    65   /* "minImageCoverage" */
#define GX_WIN_MIN_QUALITY     25   /* "minImageQuality" */
#define GX_WIN_MAX_OVERLAY     85   /* "maxOverlayRatio": overlap with the whole template */
#define GX_WIN_MAX_PREOVERLAY  75   /* "maxPreoverlayRatio": overlap with the previous sample */

/* ------------------------------------------------------------------ */
/* Image descriptor (0x30 bytes). The same layout is used for:          */
/*   - preprocessor() input  : raw u16 frame (bits=16)                  */
/*   - preprocessor() output : u8 preprocessed image (bits=8)           */
/*   - enrolAddImage()/identifyImage() input (the preprocessor output)  */
/* Field values are what wbdi's _LogicInitPPP (0x18005f297..f332) puts  */
/* into its input (ctx+0x138) and output (ctx+0x168) descriptors. [V]   */
/* ------------------------------------------------------------------ */
typedef struct gx_image {
    uint8_t  *data;       /* 0x00 pixel buffer (u16 raw / u8 processed)       [V] */
    uint16_t  width;      /* 0x08 80                                           [V] */
    uint16_t  height;     /* 0x0a 64                                           [V] */
    uint16_t  rsv_0c;     /* 0x0c 0                                            [V] */
    uint8_t   bits;       /* 0x0e 16 for raw, 8 for processed. enrol/identify
                             reject the image unless this is 8                [V] */
    uint8_t   channels;   /* 0x0f 1 (enrol/identify require 1)                 [V] */
    uint8_t   rsv_10;     /* 0x10 0                                            [V] */
    uint8_t   pad_11[3];
    uint32_t  size;       /* 0x14 byte size of data. For the OUTPUT image the
                             preprocessor copies exactly this many bytes, so
                             set it to 5120 before calling                   [V] */
    uint16_t  frames;     /* 0x18 1; enrol/identify require != 0              [V] */
    uint16_t  pad_1a;
    uint32_t  chip_id;    /* 0x1c OTP/chip id bytes (Windows: b[0x1a] |
                             b[0x1b]<<8 | b[0x1c]<<16). The algorithm does not
                             read it; 0 is fine                               [I] */
    void     *aux_20;     /* 0x20 not read by the algorithm; set NULL          [I] */
    uint8_t   quality;    /* 0x28 written by preprocessor(), read by enrol/identify [V] */
    uint8_t   coverage;   /* 0x29 written by preprocessor(), read by enrol/identify [V] */
    uint8_t   pad_2a[6];
} gx_image;
_Static_assert(sizeof(gx_image) == 0x30, "gx_image size");
_Static_assert(offsetof(gx_image, size) == 0x14, "gx_image.size");
_Static_assert(offsetof(gx_image, quality) == 0x28, "gx_image.quality");

/* preprocessor_init() argument. Only data and the two dims are read:
 * it reads h*w*2 bytes of u16 from data.                            [V] */
typedef struct gx_base_image {
    uint8_t   rsv_00[0x18];
    uint16_t *data;       /* 0x18 empty-finger (base) raw frame, u16 80x64  [V] */
    uint32_t  rsv_20;
    int32_t   height;     /* 0x24 64 (wbdi stores cfg+0x41 here)            [V] */
    int32_t   width;      /* 0x28 80 (wbdi stores cfg+0x40 here)            [V] */
    uint32_t  rsv_2c;
} gx_base_image;
_Static_assert(offsetof(gx_base_image, data) == 0x18, "base.data");
_Static_assert(offsetof(gx_base_image, width) == 0x28, "base.width");

/* preprocessor() quality/coverage output (int[2]). Same order is used by
 * enrolAddImage param 4 and identifyImage param 7.                    [V] */
typedef struct gx_qc {
    int32_t coverage;     /* [0] percent of the area covered by finger */
    int32_t quality;      /* [1] 0..100 (quality is forced to 0 if coverage < 6) */
} gx_qc;

/* Enroll session returned by enrolStartEx (opaque; fields for reading). */
typedef struct gx_enroll_session {
    void   ***tmpl_box;   /* 0x00 -> box -> handle (enrolGetTemplate returns *tmpl_box) [V] */
    int16_t  target;      /* 0x08 samples required (mode 0)                [V] */
    int16_t  count;       /* 0x0a samples accepted so far                  [V] */
    int32_t  progress;    /* 0x0c percent: count*100/target, capped at 100 [V] */
    int32_t  overlap_prev;/* 0x10 overlap with previous sample, %  ("overlapRateToLastTemp") [V] */
    int32_t  overlap_tmpl;/* 0x14 overlap with whole template, % ("overlapRateToBigTemp")    [V] */
    int32_t  m1_a, m1_b;  /* 0x18/0x1c only written in mode 1              [V] */
} gx_enroll_session;

/* A "template handle" is a heap box (8 bytes) holding the pointer to the
 * real template object. enrolGetTemplate, templateUnPack and the
 * identifyImage candidate array all use this type. Free a handle from
 * templateUnPack with templateDelete. Never free the handle from
 * enrolGetTemplate yourself: enrolFinish frees it.                     [V] */
typedef void *gx_template;           /* really: void ** */

/* Return codes from the algorithm (not HRESULTs) */
enum {
    GX_OK                 = 0,
    GX_ERR_STATE          = 0x80,       /* ppp_param_init/preprocessor_init not done, version mismatch, CRC fail */
    GX_ERR_PARAM          = 0x81,       /* NULL ptr or bad image descriptor */
    GX_ERR_NOMEM          = 0x82,
    GX_ERR_UNSUPPORT      = 0x83,       /* identify: matcher failed ("GX_ALGO_UNSUPPORT") */
    GX_ERR_LIVENESS       = 0x84,       /* preprocessor: liveness check failed */
    GX_ERR_FEATURE        = 0x80000001, /* feature extraction failed (bad image) */
    GX_ERR_TMPL_FULL      = 0x80000005, /* enrol: template already holds its max sub-templates */
    GX_ERR_NO_FEATURE     = 0x80000006, /* enrol: [I] no usable features */
    GX_ERR_PP_ALLOC       = 0x80000004, /* preprocessor internal alloc fail */
    /* preprocessor "soft" codes. wbdi's PreProcessorUnify treats these as success: [V] */
    GX_PP_WARN_29AA       = 0x29aa,     /* frame fix-up failed; outputs are NOT written and q/c = 0 */
    GX_PP_WARN_7531       = 0x7531,     /* [?] finger-state flag from the finger-detect stage */
    GX_PP_WARN_C351       = 0xc351,     /* [?] from the sub-pixel/aux stage */
};

/* ------------------------------------------------------------------ */
/* Export prototypes (as function-pointer types)                       */
/* ------------------------------------------------------------------ */

/* sensor_type indexes a 13-row table. Use 12 for this sensor. Sets the
 * dims/flags globals that everything else needs. Returns 0, or 0x81 if
 * type >= 13. Call it first (the engine calls it in CreateContext and wbdi
 * in _LogicInitPPP).                                                  [V] */
typedef int      (WINAPI *pfn_ppp_param_init)(int sensor_type);

typedef int      (WINAPI *pfn_getAlgorithmVersion)(char *out64);   /* "Milan_v_3.01.09.11" */

/* --- calibration ------------------------------------------------- */
typedef uint32_t (WINAPI *pfn_preprocess_get_calidata_len)(void);  /* 0x224b0 */
/* Checks the version string at +0x22490 and two CRCs, then copies the
 * blob into the globals. Returns 0, 0x80 on version/CRC fail, or 0x81 if
 * len < 0x224b0.                                                      [V] */
typedef int      (WINAPI *pfn_preprocess_load_calidata)(const void *buf, uint32_t len);
/* Writes the current calibration to buf; *len must be >= 0x224b0.     [V] */
typedef int      (WINAPI *pfn_preprocess_save_calidata)(void *buf, uint32_t *len);
/* Resets to defaults (kr = 0x2000, base = 0). wbdi uses this when the
 * load fails ("use default calidata").                                [V] */
typedef int      (WINAPI *pfn_preprocess_init_calidata)(void);

/* Sets the preprocessor's internal mode (0 = needs a base frame,
 * 1 = ready). preprocessor_init sets it to 1 itself.                 [V] */
typedef int      (WINAPI *pfn_preprocess_set_mode)(int mode);
/* Returns 0 or 0x80 (ppp_param_init missing). It always rebuilds the
 * "base" half of the calibration from the frame you give it, then sets
 * mode 1, so the next preprocess_save_calidata stores that frame.     [V] */
typedef int      (WINAPI *pfn_preprocessor_init)(gx_base_image *base);
/* Zeroes ALL calibration state and mode. The engine's FreeContext calls it. */
typedef int      (WINAPI *pfn_preprocessor_exit)(void);
typedef int      (WINAPI *pfn_preprocessor_get_CalibParam)(void **state, uint32_t *len);

/* --- per-capture preprocessing ----------------------------------- */
/* One raw frame in, one 8-bit image plus quality/coverage out.
 *  in       : bits=16, data = u16[80*64] (12-bit), size = 10240      [V]
 *  purpose  : int*; *purpose = 1 when enrolling, 0 for verify/identify.
 *             Windows sets it to (WinBio purpose == ENROLL(4)). Some
 *             sensor-specific thresholds are relaxed when it is 1    [V]
 *  aux      : out, GX_AUX_BYTES (0x4c98) zeroed and filled. Keep it: pass
 *             the same buffer to enrolAddImage/identifyImage         [V]
 *  out      : bits=8, data = u8[5120] caller-allocated, size = 5120.
 *             Also gets out->quality and out->coverage               [V]
 *  qc       : out int[2] = {coverage, quality}                       [V]
 *  liveness : 1 runs LivenssDetection and returns 0x84 if it fails.
 *             Windows: isEnableliveness=0 -> pass 0                  [V]/[I]
 *  mode2    : 1 sets an internal flag (=2). Windows always passes 0  [V]
 * Returns 0, or 0x29aa/0x7531/0xc351 (warnings), 0x80 (not initialised),
 * 0x81 (NULL in/out), 0x84 (liveness).                               [V] */
typedef int      (WINAPI *pfn_preprocessor)(gx_image *in, int *purpose, uint8_t *aux,
                                            gx_image *out, gx_qc *qc,
                                            char liveness, char mode2);

/* Recomputes quality/coverage of an 8-bit image into qc and the img fields. */
typedef void     (WINAPI *pfn_getQuality)(gx_image *img, gx_qc *qc);

/* --- enrollment -------------------------------------------------- */
/* max_tmpl : in/out. Clamped to 50, then overwritten with the real
 *            capacity of the template object                          [V]
 * mode     : 0 = fixed sample count (Windows); 1 = adaptive (unused)   [V]
 * nsamples : mode 0: number of samples needed, 0 <= n <= *max_tmpl.
 *            Windows passes 0 and then writes 18 into session->target,
 *            so passing 18 here is equivalent                          [V]
 * a4, a5   : mode-1 parameters only; pass 0                            [V]
 * Returns a session pointer, or NULL if ppp_param_init was not called
 * or the args are bad. Mode is stored in a DLL global.               [V] */
typedef gx_enroll_session *(WINAPI *pfn_enrolStartEx)(uint32_t *max_tmpl, int mode,
                                                      int nsamples, int a4, int a5);
/* img : preprocessed 8-bit image (preprocessor's out)
 * aux : the aux buffer the same preprocessor() call filled
 * qc  : out {coverage, quality} copied from img
 * Returns 0 when the sample is accepted (session->count++ and progress
 * and overlap are updated). Once count >= target it returns 0 without
 * adding anything. Other returns: 0x81/0x82, 0x80000001 (bad features),
 * 0x80000005 (template full), 0x80000006.
 * The engine treats 0x83 as fatal (restart the enroll) and anything else
 * nonzero as a bad sample.                                           [V] */
typedef int      (WINAPI *pfn_enrolAddImage)(gx_enroll_session *s, gx_image *img,
                                             uint8_t *aux, gx_qc *qc);
/* Removes the last sample (mode 0 only). The engine's IsNeedRollback calls
 * it when overlap_tmpl > 85, or when count >= 6 and overlap_tmpl > 85 and
 * overlap_prev > 75.                                                 [V] */
typedef int      (WINAPI *pfn_enrolDeleteImage)(gx_enroll_session *s);
/* *out = the template handle owned by the session. Returns 0 or 0x81. [V] */
typedef int      (WINAPI *pfn_enrolGetTemplate)(gx_enroll_session *s, gx_template *out);
/* Frees the session and its template. Pack the template first.        [V] */
typedef int      (WINAPI *pfn_enrolFinish)(gx_enroll_session *s);

/* --- template persistence ---------------------------------------- */
typedef uint32_t (WINAPI *pfn_templateGetPackedSize)(gx_template t);  /* 0 if t bad [V] */
typedef int      (WINAPI *pfn_templatePack)(gx_template t, void *out);  /* 0 / 0x81 / 0x80 [V] */
/* buf/len : bytes from templatePack. extra: Windows passes NULL [V]/[?] */
typedef int      (WINAPI *pfn_templateUnPack)(const void *buf, uint32_t len,
                                              uint32_t *extra, gx_template *out);
typedef void     (WINAPI *pfn_templateDelete)(gx_template t);

/* --- matching ---------------------------------------------------- */
/* img, aux : as for enrolAddImage (preprocessor outputs)
 * cands    : array of ncand template handles. They are tried in order and
 *            the first with score > 0 wins
 * result   : out, index of the matching candidate, or 0xffffffff
 * score    : out, > 0 means match (Windows logs 101 and 111 for matches,
 *            -100 for a reject). Windows accepts when result >= 0 and
 *            score > 0                                               [V]
 * qc       : out {coverage, quality} copied from img                [V]
 * param8   : passed to the matcher and stored; Windows always passes 0 [V] (meaning [?])
 * study    : Windows passes isEnableStudy (= 1, also set by bit3 of the
 *            sample flags). Lets templateStudy update the template   [V]/[I]
 * Returns 0 (even when nothing matches; check result and score), 0x81,
 * 0x82, 0x80000001 (feature extraction failed), 0x83 (matcher error).
 * Caches the extracted features and the matched template in globals for
 * templateStudy.                                                     [V] */
typedef int      (WINAPI *pfn_identifyImage)(gx_image *img, uint8_t *aux,
                                             gx_template *cands, uint32_t ncand,
                                             uint32_t *result, int32_t *score,
                                             gx_qc *qc, uint32_t param8, uint8_t study);
/* Call after a successful identify. It merges the cached sample into the
 * matched template (cands[result], in place), writes *update_status
 * (0 = no change, >0 = template changed, so re-pack and save it) and
 * frees the cached features. Returns 0 or the error code.            [V] */
typedef int      (WINAPI *pfn_templateStudy)(int *update_status);
/* No-op stub (returns 0). Windows calls it when update_status > 1.    [V] */
typedef int      (WINAPI *pfn_identifyUpdate)(void);
/* Template vs template (duplicate check). a = new template handle,
 * b = handle whose object holds a list of sub-templates, a3 = chip id,
 * *index = matching sub-template or 0xffffffff.                      [I] */
typedef int      (WINAPI *pfn_identifytemplate)(gx_template a, gx_template b,
                                                uint64_t a3, uint32_t *index);

/* ------------------------------------------------------------------ */
/* Calibration blob layout (GX_CALIDATA_LEN bytes) [V from load/save]  */
/* ------------------------------------------------------------------ */
#define GX_CALI_OFF_CRC_KR     0x00000  /* u32 CRC32 over kr[]  (init 0xffffffff) */
#define GX_CALI_OFF_CRC_BASE   0x00004  /* u32 CRC32 over base[]                 */
#define GX_CALI_OFF_KR         0x00008  /* u16[h*w] per-pixel gain, 0x2000 = 1.0  */
#define GX_CALI_OFF_BASE       0x09928  /* u16[h*w] base (empty-finger) frame + offset */
#define GX_CALI_OFF_BLK1       0x13248  /* 0x800 bytes                            */
#define GX_CALI_OFF_BLK2       0x13a48  /* 0x4a60 bytes                           */
#define GX_CALI_OFF_STATE0     0x18488  /* u32 state flag                         */
#define GX_CALI_OFF_BLK3       0x1848c  /* 0xa000 bytes                           */
#define GX_CALI_OFF_U32_END    0x2248c  /* u32                                    */
#define GX_CALI_OFF_VERSION    0x22490  /* char[32] "Milan_v_3.01.09.11"           */

/* ------------------------------------------------------------------ */
/* Windows sensor->engine sample block (0x1aeb0 bytes), what            */
/* EngineAdapterAcceptSampleData consumes. Built by wbdi ConvertFormat  */
/* (0x1800684f4). Not needed when calling the algorithm directly; here  */
/* for reference.                                                [V]    */
/* ------------------------------------------------------------------ */
#define GX_BLK_SIZE            0x1aeb0
#define GX_BLK_FLAGS           0x00000  /* u8: bit0 = ?, bit1 = 1, bit3 = study, bit4 = liveness,
                                           bit6 = preprocess OK. Windows: |= 0x0a        */
#define GX_BLK_IMGDESC         0x00002  /* 12 bytes = out-desc +0x08..+0x13 (w,h,0,8,1,0)  */
#define GX_BLK_IMGSIZE         0x00010  /* u32 = out size (5120) (+ seal overhead)        */
#define GX_BLK_RAWSIZE         0x00014  /* u32 = raw size (10240) (+ seal overhead)       */
#define GX_BLK_FRAMES          0x00018  /* u8 1, u8 0                                      */
#define GX_BLK_CHIPID          0x0001c  /* u32                                             */
#define GX_BLK_QUALITY         0x00020  /* u8                                              */
#define GX_BLK_COVERAGE        0x00021  /* u8                                              */
#define GX_BLK_TAG             0x00024  /* "sgmi"                                          */
#define GX_BLK_RAW             0x00028  /* raw input frame, then the base frame (RAWSIZE each) */
#define GX_BLK_IMG             0x0ec18  /* 8-bit preprocessed image                        */
#define GX_BLK_AUX             0x16210  /* first 0x4c90 bytes of the aux buffer            */
#define GX_BLK_BROKEN_OK       0x1aea0  /* u8 broken-pixel check flag (enroll needs != 0)  */
#define GX_BLK_BROKEN_A        0x1aea8  /* u32 broken-check value (engine stores, alg ignores) */
#define GX_BLK_BROKEN_B        0x1aeac  /* u32                                             */

#endif /* GOODIX_ALG_H */
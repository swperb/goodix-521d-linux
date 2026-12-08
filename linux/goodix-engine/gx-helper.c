/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* goodix-engine-helper: runs Goodix's fingerprint algorithm (from the
 * Windows driver's GoodixEngineAdapter.dll, loaded with our own PE loader)
 * in its own process for libfprint's goodixtls52xd driver.
 *
 * Inputs, in $GOODIX_ENGINE_ROOT (default /var/lib/fprint/goodix-engine):
 *   GoodixEngineAdapter.dll   from this machine's Windows partition
 *   goodix.dat                this sensor's calibration, same place
 *
 * Protocol on stdin/stdout, little-endian:
 *   request  = u32 cmd, u32 len, payload[len]
 *   response = i32 status, u32 len, payload[len]
 * Frames are u16[64*80] in sensor order (64 rows of 80).
 *
 *   GX_CMD_INIT          -> status
 *   GX_CMD_ENROLL_START  u32 samples -> status
 *   GX_CMD_ENROLL_ADD    u32 n, frames[n] -> status (GX_ST_*), i32 count,
 *                        quality, coverage, overlap
 *   GX_CMD_ENROLL_FINISH -> status, packed template
 *   GX_CMD_IDENTIFY      u32 n, frames[n], u32 ntmpl, {u32 len, bytes}[ntmpl]
 *                        -> status, i32 index (-1: none), quality, coverage
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gx-helper-proto.h"
#include "goodix_alg.h"
#include "peloader.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <unistd.h>

#define F(name) static pfn_##name name
F(ppp_param_init); F(preprocess_load_calidata); F(preprocess_set_mode); F(preprocessor);
F(enrolStartEx); F(enrolAddImage); F(enrolDeleteImage); F(enrolGetTemplate); F(enrolFinish);
F(templateGetPackedSize); F(templatePack); F(templateUnPack); F(templateDelete); F(identifyImage);
F(getAlgorithmVersion);
#undef F

static int in_fd = 0, out_fd = 1;

static int read_full(void* buf, size_t n)
{
    for (size_t o = 0; o < n;) {
        ssize_t r = read(in_fd, (char*) buf + o, n - o);
        if (r == 0) return -1;
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        o += (size_t) r;
    }
    return 0;
}

static int write_full(const void* buf, size_t n)
{
    for (size_t o = 0; o < n;) {
        ssize_t r = write(out_fd, (const char*) buf + o, n - o);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        o += (size_t) r;
    }
    return 0;
}

static void reply(int32_t status, const void* payload, uint32_t len)
{
    uint32_t hdr[2] = { (uint32_t) status, len };
    write_full(hdr, sizeof hdr);
    if (len) write_full(payload, len);
}

static void die(const char* msg)
{
    fprintf(stderr, "goodix-engine-helper: %s\n", msg);
    exit(1);
}

static void* need(pe_image* img, const char* n)
{
    void* p = pe_export_by_name(img, n);
    if (!p) { fprintf(stderr, "goodix-engine-helper: missing export %s\n", n); exit(1); }
    return p;
}

static const char* root(void)
{
    const char* r = getenv("GOODIX_ENGINE_ROOT");
    return r ? r : "/var/lib/fprint/goodix-engine";
}

/* goodix.dat: "NLVF", then name[128 UTF-16] | u32 len | u32 crc | data. */
static uint8_t* dat_record(const uint8_t* d, size_t n, const char* want, uint32_t* len)
{
    if (n < 4 || memcmp(d, "NLVF", 4)) return NULL;
    for (size_t o = 4; o + 136 <= n;) {
        char name[65] = {0};
        for (int i = 0; i < 64; i++) name[i] = (char) d[o + 2 * i];
        uint32_t l;
        memcpy(&l, d + o + 128, 4);
        if (o + 136 + l > n) return NULL;
        if (!strcmp(name, want)) { *len = l; return (uint8_t*) d + o + 136; }
        o += 136 + l;
    }
    return NULL;
}

static int engine_init(void)
{
    static int done;
    if (done) return 0;
    char path[4096];
    snprintf(path, sizeof path, "%s/GoodixEngineAdapter.dll", root());
    static pe_image img;
    if (pe_load(&img, path)) return -1;
    win_thread_init();
    if (pe_attach(&img)) return -2;
#define L(name) name = (pfn_##name) need(&img, #name)
    L(ppp_param_init); L(preprocess_load_calidata); L(preprocess_set_mode); L(preprocessor);
    L(enrolStartEx); L(enrolAddImage); L(enrolDeleteImage); L(enrolGetTemplate); L(enrolFinish);
    L(templateGetPackedSize); L(templatePack); L(templateUnPack); L(templateDelete); L(identifyImage);
    L(getAlgorithmVersion);
#undef L

    /* Refuse an engine version we were not reverse-engineered against: the
     * struct offsets and sensor-type table would likely be wrong, and a
     * silently-misbehaving matcher is worse than a clear failure. A developer
     * can opt in to test a new version with GOODIX_ENGINE_ALLOW_ANY_VERSION=1. */
    char ver[128] = {0};
    getAlgorithmVersion(ver);
    if (strcmp(ver, GX_ALG_VERSION) != 0) {
        if (getenv("GOODIX_ENGINE_ALLOW_ANY_VERSION")) {
            fprintf(stderr, "goodix-engine-helper: WARNING: engine version \"%s\" != "
                    "validated \"%s\"; continuing because GOODIX_ENGINE_ALLOW_ANY_VERSION is set\n",
                    ver, GX_ALG_VERSION);
        } else {
            fprintf(stderr, "goodix-engine-helper: GoodixEngineAdapter.dll reports algorithm "
                    "version \"%s\", but this build was reverse-engineered against \"%s\". "
                    "Refusing to use it (the data layouts may differ). If you want to try it "
                    "anyway, set GOODIX_ENGINE_ALLOW_ANY_VERSION=1.\n", ver, GX_ALG_VERSION);
            return -7;
        }
    }

    snprintf(path, sizeof path, "%s/goodix.dat", root());
    FILE* f = fopen(path, "rb");
    if (!f) return -3;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t* dat = malloc((size_t) n);
    if (fread(dat, 1, (size_t) n, f) != (size_t) n) { fclose(f); return -3; }
    fclose(f);
    uint32_t clen = 0;
    uint8_t* cali = dat_record(dat, (size_t) n, "CaliData", &clen);
    if (!cali || clen < GX_CALIDATA_LEN) return -4;
    if (ppp_param_init(GX_SENSOR_TYPE)) return -5;
    if (preprocess_load_calidata(cali, clen)) return -6;
    /* The base frame stored with the calibration is the one Windows uses. */
    preprocess_set_mode(1);
    free(dat);
    done = 1;
    return 0;
}

typedef struct {
    uint8_t img[GX_IMG_BYTES];
    uint8_t aux[GX_AUX_BYTES];
    gx_image out;
    gx_qc qc;
} sample;

/* Preprocess frame `i` of a touch into `out`. Returns 0 on success. */
static int preprocess_one(const uint16_t* frames, uint32_t i, int enrolling, sample* out)
{
    gx_image in = { .data = (uint8_t*) (frames + (size_t) i * GX_WIDTH * GX_HEIGHT),
                    .width = GX_WIDTH, .height = GX_HEIGHT, .bits = 16, .channels = 1,
                    .size = GX_RAW_BYTES, .frames = 1 };
    memset(out, 0, sizeof *out);
    out->out = (gx_image) { .data = out->img, .width = GX_WIDTH, .height = GX_HEIGHT,
                            .bits = 8, .channels = 1, .size = GX_IMG_BYTES, .frames = 1 };
    int purpose = enrolling;
    int r = preprocessor(&in, &purpose, out->aux, &out->out, &out->qc, 0, 0);
    if (r != 0 && r != GX_PP_WARN_7531 && r != GX_PP_WARN_C351)
        return -1;
    out->out.data = out->img;
    return 0;
}

/* Preprocess each frame of a touch and keep the best (for enrollment, which
 * adds one sample per touch). Returns 0 if any frame was usable. */
static int best_frame(const uint16_t* frames, uint32_t n, int enrolling, sample* best)
{
    static sample s;
    int best_score = -1;
    for (uint32_t i = 0; i < n; i++) {
        gx_image in = { .data = (uint8_t*) (frames + (size_t) i * GX_WIDTH * GX_HEIGHT),
                        .width = GX_WIDTH, .height = GX_HEIGHT, .bits = 16, .channels = 1,
                        .size = GX_RAW_BYTES, .frames = 1 };
        memset(&s, 0, sizeof s);
        s.out = (gx_image) { .data = s.img, .width = GX_WIDTH, .height = GX_HEIGHT,
                             .bits = 8, .channels = 1, .size = GX_IMG_BYTES, .frames = 1 };
        int purpose = enrolling;
        int r = preprocessor(&in, &purpose, s.aux, &s.out, &s.qc, 0, 0);
        if (r != 0 && r != GX_PP_WARN_7531 && r != GX_PP_WARN_C351) continue;
        int score = s.qc.quality * s.qc.coverage;
        if (score > best_score) {
            best_score = score;
            *best = s;
            best->out.data = best->img;
        }
    }
    return best_score < 0 ? -1 : 0;
}

static gx_enroll_session* session;
static int similar_in_a_row;

static void cmd_enroll_add(const uint8_t* p, uint32_t len)
{
    static sample s;
    int32_t out[4] = {0};
    uint32_t n;
    if (!session || len < 4) { reply(GX_ST_ERROR, out, sizeof out); return; }
    memcpy(&n, p, 4);
    if (n == 0 || len < 4 + (uint64_t) n * GX_RAW_BYTES) { reply(GX_ST_ERROR, out, sizeof out); return; }
    if (best_frame((const uint16_t*) (p + 4), n, 1, &s)) {
        out[0] = session->count;
        reply(GX_ST_RETRY_BAD, out, sizeof out);
        return;
    }
    out[1] = s.qc.quality;
    out[2] = s.qc.coverage;
    if (s.qc.coverage < GX_WIN_MIN_COVERAGE) {
        out[0] = session->count;
        reply(GX_ST_RETRY_COVERAGE, out, sizeof out);
        return;
    }
    if (s.qc.quality < GX_WIN_MIN_QUALITY) {
        out[0] = session->count;
        reply(GX_ST_RETRY_QUALITY, out, sizeof out);
        return;
    }
    int r = enrolAddImage(session, &s.out, s.aux, &s.qc);
    out[3] = session->overlap_tmpl;
    int status = GX_ST_OK;
    if (r != 0) {
        status = GX_ST_RETRY_BAD;
    } else if (session->count > 1 && similar_in_a_row < 1 &&
               session->overlap_tmpl > GX_WIN_MAX_OVERLAY &&
               (session->count < 6 || session->overlap_prev > GX_WIN_MAX_PREOVERLAY)) {
        /* Same spot as before: roll the sample back and ask the user to
         * move the finger, as Windows does (early on: any big overlap with
         * the template; later, when the small sensor is mostly covered,
         * only if it also repeats the previous touch). After a refusal
         * the next touch is taken anyway: on this small sensor, refusing
         * more just makes enrolment tedious (about half of all touches in
         * testing) without improving the template much. */
        enrolDeleteImage(session);
        status = GX_ST_RETRY_SIMILAR;
    }
    similar_in_a_row = status == GX_ST_RETRY_SIMILAR ? similar_in_a_row + 1 : 0;
    out[0] = session->count;
    reply(status, out, sizeof out);
}

static void cmd_enroll_finish(void)
{
    if (!session) { reply(GX_ST_ERROR, NULL, 0); return; }
    gx_template t = NULL;
    enrolGetTemplate(session, &t);
    uint32_t n = t ? templateGetPackedSize(t) : 0;
    uint8_t* buf = n ? malloc(n) : NULL;
    int r = buf ? templatePack(t, buf) : -1;
    enrolFinish(session);
    session = NULL;
    if (r) { free(buf); reply(GX_ST_ERROR, NULL, 0); return; }
    reply(GX_ST_OK, buf, n);
    free(buf);
}

static void cmd_identify(const uint8_t* p, uint32_t len)
{
    static sample s;
    int32_t out[3] = { -1, 0, 0 };
    uint32_t n, nt;
    const uint8_t* end = p + len;
    if (len < 4) { reply(GX_ST_ERROR, out, sizeof out); return; }
    memcpy(&n, p, 4);
    p += 4;
    if (n == 0 || (uint64_t) (end - p) < (uint64_t) n * GX_RAW_BYTES + 4) { reply(GX_ST_ERROR, out, sizeof out); return; }
    const uint16_t* frames = (const uint16_t*) p;
    p += (size_t) n * GX_RAW_BYTES;
    memcpy(&nt, p, 4);
    p += 4;
    if (nt == 0 || nt > 1000) { reply(GX_ST_ERROR, out, sizeof out); return; }
    gx_template* h = calloc(nt, sizeof *h);
    uint32_t ok = 0;
    int bad = 0;
    for (uint32_t i = 0; i < nt; i++) {
        uint32_t l;
        if (end - p < 4) { bad = 1; break; }
        memcpy(&l, p, 4);
        p += 4;
        if ((uint64_t) (end - p) < l) { bad = 1; break; }
        if (templateUnPack(p, l, NULL, &h[i]) == 0 && h[i]) ok++;
        p += l;
    }
    if (bad || ok == 0) {
        for (uint32_t i = 0; i < nt; i++) if (h[i]) templateDelete(h[i]);
        free(h);
        reply(GX_ST_ERROR, out, sizeof out);
        return;
    }
    /* Try every usable frame of the touch, not just the best one: the sensor
     * window is small, so a single frame is accepted only ~66% of the time,
     * but any-of-N raises that to ~80-90% with no impostor accepts in testing.
     * Each frame still must pass Goodix's own (Windows Hello) threshold.
     * Candidates are tried in order; the first match wins. */
    int status = GX_ST_OK, any_usable = 0;
    int best_q = -1;
    for (uint32_t f = 0; f < n && out[0] < 0; f++) {
        if (preprocess_one(frames, f, 0, &s))
            continue;
        any_usable = 1;
        if (s.qc.quality * s.qc.coverage > best_q) {
            best_q = s.qc.quality * s.qc.coverage;
            out[1] = s.qc.quality;
            out[2] = s.qc.coverage;
        }
        for (uint32_t i = 0; i < nt && out[0] < 0; i++) {
            if (!h[i]) continue;
            uint32_t res = 0xffffffff;
            int32_t score = 0;
            sample q = s;
            q.out.data = q.img;
            int r = identifyImage(&q.out, q.aux, &h[i], 1, &res, &score, &q.qc, 0, 0);
            if (r == 0 && (int32_t) res >= 0 && score > 0)
                out[0] = (int32_t) i;
        }
    }
    if (out[0] < 0 && !any_usable)
        status = GX_ST_RETRY_BAD;
    for (uint32_t i = 0; i < nt; i++) if (h[i]) templateDelete(h[i]);
    free(h);
    reply(status, out, sizeof out);
}

int main(void)
{
    win_debug = getenv("GOODIX_ENGINE_DEBUG") != NULL;
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    /* Keep the protocol stream clean whatever the DLL prints. */
    out_fd = dup(1);
    if (out_fd < 0 || dup2(2, 1) < 0) die("cannot set up stdout");

    for (;;) {
        uint32_t hdr[2];
        if (read_full(hdr, sizeof hdr)) return 0;
        if (hdr[1] > 64u << 20) die("request too large");
        uint8_t* p = hdr[1] ? malloc(hdr[1]) : NULL;
        if (hdr[1] && (!p || read_full(p, hdr[1]))) die("short request");
        switch (hdr[0]) {
        case GX_CMD_INIT: {
            int r = engine_init();
            if (r) fprintf(stderr, "goodix-engine-helper: init failed (%d) in %s\n", r, root());
            reply(r ? GX_ST_ERROR : GX_ST_OK, NULL, 0);
            break;
        }
        case GX_CMD_ENROLL_START: {
            uint32_t samples = GX_WIN_ENROLL_SAMPLES;
            if (hdr[1] >= 4) memcpy(&samples, p, 4);
            if (engine_init()) { reply(GX_ST_ERROR, NULL, 0); break; }
            if (session) { enrolFinish(session); session = NULL; }
            similar_in_a_row = 0;
            uint32_t maxt = GX_WIN_MAX_TEMPLATES;
            if (samples > maxt) samples = maxt;
            session = enrolStartEx(&maxt, 0, (int) samples, 0, 0);
            reply(session ? GX_ST_OK : GX_ST_ERROR, NULL, 0);
            break;
        }
        case GX_CMD_ENROLL_ADD:
            cmd_enroll_add(p, hdr[1]);
            break;
        case GX_CMD_ENROLL_FINISH:
            cmd_enroll_finish();
            break;
        case GX_CMD_IDENTIFY:
            if (engine_init()) { int32_t o[3] = { -1, 0, 0 }; reply(GX_ST_ERROR, o, sizeof o); break; }
            cmd_identify(p, hdr[1]);
            break;
        default:
            reply(GX_ST_ERROR, NULL, 0);
        }
        free(p);
    }
}
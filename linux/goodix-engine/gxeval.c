/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Offline evaluation of Goodix's own algorithm on captured touches.
 *
 *   gxlab DLL CALIDATA BASE ENROLL_N LIST
 *
 * CALIDATA  the CaliData record from goodix.dat
 * BASE      empty-finger frame(s) for preprocessor_init: a directory of
 *           frame-*.pgm (averaged), a raw 80x64 u16 LE .bin (goodix.dat
 *           ImageBase), or "none" (keep the base stored in CALIDATA)
 * ENROLL_N  touches per finger used to enrol; the rest are probes
 * LIST      lines of "<finger> <touch-dir>", each dir holding frame-*.pgm
 *           as dumped by our libfprint driver (64 wide x 80 tall, which is
 *           the sensor's 80x64 transposed)
 *
 * Prints one line per probe x template: probe finger, probe dir, template
 * finger, score, then a summary. */
#include "goodix_alg.h"
#include "peloader.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define F(name) static pfn_##name name
F(ppp_param_init); F(preprocess_load_calidata); F(preprocessor_init); F(preprocess_set_mode);
F(preprocessor); F(enrolStartEx); F(enrolAddImage); F(enrolDeleteImage); F(enrolGetTemplate);
F(enrolFinish); F(templateGetPackedSize); F(templatePack); F(templateUnPack);
F(identifyImage); F(templateStudy);
#undef F

static void* need(pe_image* img, const char* n)
{
    void* p = pe_export_by_name(img, n);
    if (!p) { fprintf(stderr, "missing export %s\n", n); exit(1); }
    return p;
}

/* PGM (64x80, 16-bit BE) -> sensor order u16[64][80]. */
static int read_frame(const char* path, uint16_t* out)
{
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    unsigned char buf[10240 + 64];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    if (n < 10240) return -1;
    const unsigned char* px = buf + n - 10240;
    for (int y = 0; y < 80; y++)          /* dumped row y, col x */
        for (int x = 0; x < 64; x++) {
            int v = px[2 * (y * 64 + x)] << 8 | px[2 * (y * 64 + x) + 1];
            out[x * 80 + y] = (uint16_t) v; /* sensor row x, col y */
        }
    return 0;
}

static int frames_in(const char* dir, char names[][512], int max)
{
    DIR* d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    struct dirent* e;
    while ((e = readdir(d)) && n < max)
        if (!strncmp(e->d_name, "frame-", 6))
            snprintf(names[n++], 512, "%s/%s", dir, e->d_name);
    closedir(d);
    qsort(names, n, 512, (int (*)(const void*, const void*)) strcmp);
    return n;
}

typedef struct {
    uint8_t img[GX_IMG_BYTES];
    uint8_t aux[GX_AUX_BYTES];
    gx_image out;
    gx_qc qc;
    int ok;
} sample;

/* Preprocess every frame of a touch; keep the best one (as Windows uses
 * one frame per touch). */
static void preprocess_touch(const char* dir, int enrolling, sample* best)
{
    char names[32][512];
    int n = frames_in(dir, names, 32);
    static sample s;
    best->ok = 0;
    int best_score = -1;
    for (int i = 0; i < n; i++) {
        uint16_t raw[GX_WIDTH * GX_HEIGHT];
        if (read_frame(names[i], raw)) continue;
        gx_image in = { .data = (uint8_t*) raw, .width = GX_WIDTH, .height = GX_HEIGHT,
                        .bits = 16, .channels = 1, .size = GX_RAW_BYTES, .frames = 1 };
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
            best->ok = 1;
        }
    }
}

#define MAXT 512
static struct { char finger[64]; char dir[512]; } touches[MAXT];
static int ntouch;

int main(int argc, char** argv)
{
    if (argc < 6) {
        fprintf(stderr, "usage: gxlab DLL CALIDATA BASE ENROLL_N LIST\n");
        return 2;
    }
    win_debug = getenv("GOODIX_ENGINE_DEBUG") != NULL;
    pe_image img;
    if (pe_load(&img, argv[1])) return 1;
    win_thread_init();
    if (pe_attach(&img)) return 1;
#define L(name) name = (pfn_##name) need(&img, #name)
    L(ppp_param_init); L(preprocess_load_calidata); L(preprocessor_init); L(preprocess_set_mode);
    L(preprocessor); L(enrolStartEx); L(enrolAddImage); L(enrolDeleteImage); L(enrolGetTemplate);
    L(enrolFinish); L(templateGetPackedSize); L(templatePack); L(templateUnPack);
    L(identifyImage); L(templateStudy);
#undef L

    /* calibration */
    static uint8_t cali[GX_CALIDATA_LEN];
    FILE* f = fopen(argv[2], "rb");
    if (!f || fread(cali, 1, sizeof cali, f) != sizeof cali) { fprintf(stderr, "bad calidata\n"); return 1; }
    fclose(f);
    int r_ppp = ppp_param_init(GX_SENSOR_TYPE);
    int r_cal = preprocess_load_calidata(cali, sizeof cali);
    printf("# ppp_param_init=%d load_calidata=%d\n", r_ppp, r_cal);

    /* base frame */
    if (!strcmp(argv[3], "none")) {
        printf("# base: stored in calidata, set_mode=%d\n", preprocess_set_mode(1));
    } else {
        static uint16_t base[GX_WIDTH * GX_HEIGHT];
        size_t blen = strlen(argv[3]);
        if (blen > 4 && !strcmp(argv[3] + blen - 4, ".bin")) {
            f = fopen(argv[3], "rb");
            if (!f || fread(base, 1, sizeof base, f) != sizeof base) return 1;
            fclose(f);
        } else {
            char names[64][512];
            int n = frames_in(argv[3], names, 64);
            static double acc[GX_WIDTH * GX_HEIGHT];
            for (int i = 0; i < n; i++) {
                uint16_t fr[GX_WIDTH * GX_HEIGHT];
                read_frame(names[i], fr);
                for (int p = 0; p < GX_WIDTH * GX_HEIGHT; p++) acc[p] += fr[p];
            }
            for (int p = 0; p < GX_WIDTH * GX_HEIGHT; p++) base[p] = (uint16_t) (acc[p] / (n ? n : 1) + 0.5);
        }
        gx_base_image b = { .data = base, .height = GX_HEIGHT, .width = GX_WIDTH };
        printf("# base: %s, preprocessor_init=%d\n", argv[3], preprocessor_init(&b));
    }

    int enroll_n = atoi(argv[4]);
    f = fopen(argv[5], "r");
    if (!f) return 1;
    while (ntouch < MAXT && fscanf(f, "%63s %511s", touches[ntouch].finger, touches[ntouch].dir) == 2) ntouch++;
    fclose(f);

    /* enrol: first enroll_n touches of each finger */
    char fingers[16][64];
    int nf = 0;
    gx_template tmpl[16];
    int is_enrol[MAXT] = {0};
    for (int t = 0; t < ntouch; t++) {
        int k;
        for (k = 0; k < nf && strcmp(fingers[k], touches[t].finger); k++) {}
        if (k == nf && nf < 16) strcpy(fingers[nf++], touches[t].finger);
    }
    static sample s;
    for (int k = 0; k < nf; k++) {
        uint32_t maxt = GX_WIN_MAX_TEMPLATES;
        gx_enroll_session* es = enrolStartEx(&maxt, 0, enroll_n, 0, 0);
        if (!es) { fprintf(stderr, "enrolStartEx failed\n"); return 1; }
        int used = 0, rejected = 0;
        for (int t = 0; t < ntouch && es->count < enroll_n; t++) {
            if (strcmp(touches[t].finger, fingers[k])) continue;
            is_enrol[t] = 1;
            preprocess_touch(touches[t].dir, 1, &s);
            if (!s.ok || s.qc.coverage < GX_WIN_MIN_COVERAGE || s.qc.quality < GX_WIN_MIN_QUALITY) {
                rejected++;
                printf("# enrol %s %s: gate q=%d c=%d\n", fingers[k], touches[t].dir, s.qc.quality, s.qc.coverage);
                continue;
            }
            int r = enrolAddImage(es, &s.out, s.aux, &s.qc);
            if (r == 0 && es->overlap_tmpl > GX_WIN_MAX_OVERLAY && es->count > 1) {
                enrolDeleteImage(es);
                r = -1;
            }
            printf("# enrol %s %s: r=0x%x q=%d c=%d count=%d overlap=%d/%d\n", fingers[k], touches[t].dir,
                   r, s.qc.quality, s.qc.coverage, es->count, es->overlap_prev, es->overlap_tmpl);
            if (r == 0) used++; else rejected++;
        }
        gx_template et = NULL;
        enrolGetTemplate(es, &et);
        uint32_t psz = templateGetPackedSize(et);
        void* packed = malloc(psz);
        int pr = templatePack(et, packed);
        enrolFinish(es);
        int ur = templateUnPack(packed, psz, NULL, &tmpl[k]);
        free(packed);
        printf("# template %s: %d samples (%d rejected), packed %u bytes (pack=%d unpack=%d)\n",
               fingers[k], used, rejected, psz, pr, ur);
    }

    int nf2 = nf;
    /* probes: for each touch, try EVERY usable frame against each template
     * and compare "best frame only" vs "any of N frames". */
    int gen=0, gen_best=0, gen_any=0, imp=0, imp_best=0, imp_any=0, bad=0;
    long gen_frames=0, gen_match_frames=0;
    for (int t = 0; t < ntouch; t++) {
        if (is_enrol[t]) continue;
        char names[32][512];
        int nf = frames_in(touches[t].dir, names, 32);
        static sample fr[32];
        int nfr = 0;
        for (int i = 0; i < nf; i++) {
            uint16_t raw[GX_WIDTH * GX_HEIGHT];
            if (read_frame(names[i], raw)) continue;
            gx_image in = { .data=(uint8_t*)raw, .width=GX_WIDTH, .height=GX_HEIGHT,
                            .bits=16, .channels=1, .size=GX_RAW_BYTES, .frames=1 };
            sample* sp = &fr[nfr];
            memset(sp, 0, sizeof *sp);
            sp->out = (gx_image){ .data=sp->img, .width=GX_WIDTH, .height=GX_HEIGHT,
                                  .bits=8, .channels=1, .size=GX_IMG_BYTES, .frames=1 };
            int purpose = 0;
            int r = preprocessor(&in, &purpose, sp->aux, &sp->out, &sp->qc, 0, 0);
            if (r != 0 && r != GX_PP_WARN_7531 && r != GX_PP_WARN_C351) continue;
            sp->out.data = sp->img;
            sp->ok = 1;
            nfr++;
        }
        if (nfr == 0) { bad++; printf("# probe %s: no usable frame\n", touches[t].dir); continue; }
        for (int k = 0; k < nf2; k++) {
            int genuine = !strcmp(touches[t].finger, fingers[k]);
            int any = 0, best = 0, best_q = -1, nmatch = 0;
            for (int f = 0; f < nfr; f++) {
                uint32_t res = 0xffffffff; int32_t score = 0;
                sample q = fr[f]; q.out.data = q.img;
                int r = identifyImage(&q.out, q.aux, &tmpl[k], 1, &res, &score, &q.qc, 0, 0);
                int m = r == 0 && (int32_t)res >= 0 && score > 0;
                if (m) { any = 1; nmatch++; }
                int qc = fr[f].qc.quality * fr[f].qc.coverage;
                if (qc > best_q) { best_q = qc; best = m; }
            }
            if (genuine) { gen++; gen_best += best; gen_any += any; gen_frames += nfr; gen_match_frames += nmatch; }
            else { imp++; imp_best += best; imp_any += any; }
            printf("%s %s %s best=%d any=%d match=%d/%d\n", touches[t].finger, touches[t].dir,
                   fingers[k], best, any, nmatch, nfr);
        }
    }
    printf("# STRATEGY best-frame : genuine %d/%d (%.1f%%), impostor %d/%d\n",
           gen_best, gen, gen?100.0*gen_best/gen:0, imp_best, imp);
    printf("# STRATEGY any-frame  : genuine %d/%d (%.1f%%), impostor %d/%d\n",
           gen_any, gen, gen?100.0*gen_any/gen:0, imp_any, imp);
    printf("# genuine frames matched: %ld/%ld (%.1f%% of frames)\n",
           gen_match_frames, gen_frames, gen_frames?100.0*gen_match_frames/gen_frames:0);
    printf("# preprocess-failed touches %d\n", bad);
    return 0;
}
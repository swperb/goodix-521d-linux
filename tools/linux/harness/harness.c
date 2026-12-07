/* Offline test of the goodixtls52xd image pipeline with libfprint's own NBIS
 * matcher, on touches saved by capture-dataset.sh.
 *
 *   harness DATASET BGMODE
 *
 * BGMODE: "enroll" = background from the enrolled finger's own enroll
 * touches (what a driver that learns the background at enrollment would
 * have); "all" = mean of every finger's enroll touches.
 *
 * Each finger is enrolled with its first ENROLL touches (libfprint: 5 stages,
 * one print each). Every other touch of every finger is verified against it;
 * the score is the best bozorth3 score against any enrolled print, as
 * fpi_print_bz3_match does. GOODIX_SCALE / GOODIX_INVERT apply as in the
 * driver. */
#include "fpi-log.h"
#include "fp-image.h"
#include "fpi-image.h"
#include "fpi-print.h"
#include "fp-print-private.h"
#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GOODIX52XD_WIDTH 64
#define GOODIX52XD_HEIGHT 80
#define GOODIX52XD_FRAME_SIZE (GOODIX52XD_WIDTH * GOODIX52XD_HEIGHT)
typedef unsigned short Goodix52xdPix;

#include "pipeline.inc"

#define ENROLL 5
#define MAXT 32
#define MAXF 8

static Goodix52xdPix* load_pgm(const char* path)
{
    g_autofree gchar* c = NULL;
    gsize len;
    int w, h, m, off;
    if (!g_file_get_contents(path, &c, &len, NULL))
        return NULL;
    if (sscanf(c, "P5 %d %d %d%n", &w, &h, &m, &off) != 3)
        return NULL;
    off++;
    Goodix52xdPix* f = g_new(Goodix52xdPix, GOODIX52XD_FRAME_SIZE);
    for (int i = 0; i < GOODIX52XD_FRAME_SIZE; i++)
        f[i] = ((guint8) c[off + 2 * i] << 8) | (guint8) c[off + 2 * i + 1];
    return f;
}

typedef struct {
    GSList* frames; /* as the driver has them: frame 0 first */
    struct xyt_struct* xyt;
    int nmin;
} Touch;

static char* fingers[MAXF];
static Touch touches[MAXF][MAXT];
static int ntouch[MAXF], nfinger;

static void detected(GObject* src, GAsyncResult* res, gpointer data)
{
    GError* err = NULL;
    fp_image_detect_minutiae_finish(FP_IMAGE(src), res, &err);
    if (err)
        g_clear_error(&err);
    *(gboolean*) data = TRUE;
}

static void write_bg(const char* path, GPtrArray* sel)
{
    double acc[GOODIX52XD_FRAME_SIZE] = {0};
    for (guint t = 0; t < sel->len; t++) {
        Touch* tc = sel->pdata[t];
        int n = 0;
        for (GSList* l = tc->frames->next; l; l = l->next, n++)
            for (int i = 0; i < GOODIX52XD_FRAME_SIZE; i++)
                acc[i] += ((Goodix52xdPix*) l->data)[i];
        (void) n;
    }
    int per = g_slist_length(((Touch*) sel->pdata[0])->frames) - 1;
    FILE* f = fopen(path, "wb");
    fprintf(f, "P5\n%d %d\n4095\n", GOODIX52XD_WIDTH, GOODIX52XD_HEIGHT);
    for (int i = 0; i < GOODIX52XD_FRAME_SIZE; i++) {
        int v = (int) lround(acc[i] / (sel->len * per));
        guint8 be[2] = {v >> 8, v & 0xff};
        fwrite(be, 1, 2, f);
    }
    fclose(f);
}

static void extract(Touch* t)
{
    FpImage* img = build_image(t->frames);
    gboolean done = FALSE;
    fp_image_detect_minutiae(img, NULL, detected, &done);
    while (!done)
        g_main_context_iteration(NULL, TRUE);
    GPtrArray* m = fp_image_get_minutiae(img);
    t->nmin = m ? m->len : 0;
    g_clear_pointer(&t->xyt, g_free);
    if (t->nmin > 0) {
        FpPrint* p = g_object_new(FP_TYPE_PRINT, "driver", "goodixtls52xd", "device-id", "x", NULL);
        fpi_print_set_type(p, FPI_PRINT_NBIS);
        fpi_print_add_from_image(p, img, NULL);
        t->xyt = g_memdup2(g_ptr_array_index(p->prints, 0), sizeof(struct xyt_struct));
        g_object_unref(p);
    }
    const char* dump = g_getenv("HARNESS_DUMP");
    if (dump) {
        static int k = 0;
        g_autofree gchar* n = g_strdup_printf("%s/img-%03d.pgm", dump, k++);
        FILE* f = fopen(n, "wb");
        fprintf(f, "P5\n%d %d\n255\n", img->width, img->height);
        fwrite(img->data, 1, img->width * img->height, f);
        fclose(f);
    }
    g_object_unref(img);
}

static int score(Touch* probe, Touch* gal)
{
    if (!probe->xyt || !gal->xyt)
        return 0;
    int plen = bozorth_probe_init(probe->xyt);
    return bozorth_to_gallery(plen, probe->xyt, gal->xyt);
}

static int cmp_int(const void* a, const void* b) { return *(int*) a - *(int*) b; }

int main(int argc, char** argv)
{
    const char* ds = argv[1];
    const char* bgmode = argc > 2 ? argv[2] : "enroll";
    g_autofree gchar* bgpath = g_build_filename(g_get_tmp_dir(), "harness-bg.pgm", NULL);
    if (g_getenv("HARNESS_TMP"))
        bgpath = g_build_filename(g_getenv("HARNESS_TMP"), "harness-bg.pgm", NULL);
    g_setenv("GOODIX_BG", bgpath, TRUE);

    GDir* d = g_dir_open(ds, 0, NULL);
    const char* name;
    GPtrArray* names = g_ptr_array_new();
    while ((name = g_dir_read_name(d)))
        g_ptr_array_add(names, g_strdup(name));
    g_ptr_array_sort(names, (GCompareFunc) g_strcmp0);
    for (guint i = 0; i < names->len; i++) {
        int f = nfinger++;
        fingers[f] = names->pdata[i];
        for (int t = 0; t < MAXT; t++) {
            GSList* frames = NULL;
            for (int k = 0; k < 10; k++) {
                g_autofree gchar* p = g_strdup_printf("%s/%s/%02d/frame-%04d.pgm", ds, fingers[f], t, k);
                Goodix52xdPix* px = load_pgm(p);
                if (!px)
                    break;
                frames = g_slist_append(frames, px);
            }
            if (g_slist_length(frames) < 10)
                break;
            touches[f][ntouch[f]++].frames = frames;
        }
    }

    GArray* gen = g_array_new(FALSE, FALSE, sizeof(int));
    GArray* imp = g_array_new(FALSE, FALSE, sizeof(int));
    int minsum = 0, mincnt = 0, lowmin = 0;

    for (int ef = 0; ef < nfinger; ef++) {
        GPtrArray* sel = g_ptr_array_new();
        for (int f = 0; f < nfinger; f++)
            if (f == ef || g_str_equal(bgmode, "all"))
                for (int t = 0; t < ENROLL; t++)
                    g_ptr_array_add(sel, &touches[f][t]);
        if (g_str_equal(bgmode, "none"))
            g_unlink(bgpath);
        else
            write_bg(bgpath, sel);
        g_ptr_array_free(sel, TRUE);

        for (int f = 0; f < nfinger; f++)
            for (int t = 0; t < ntouch[f]; t++) {
                extract(&touches[f][t]);
                if (f == ef) {
                    minsum += touches[f][t].nmin;
                    mincnt++;
                    lowmin += touches[f][t].nmin < 10;
                }
            }
        for (int f = 0; f < nfinger; f++)
            for (int t = 0; t < ntouch[f]; t++) {
                if (f == ef && t < ENROLL)
                    continue;
                int best = 0;
                for (int e = 0; e < ENROLL; e++)
                    best = MAX(best, score(&touches[f][t], &touches[ef][e]));
                g_array_append_val(f == ef ? gen : imp, best);
            }
    }
    g_array_sort(gen, cmp_int);
    g_array_sort(imp, cmp_int);
    int imax = g_array_index(imp, int, imp->len - 1);
    printf("bg=%-6s scale=%-4s inv=%d | minutiae mean %.1f (<10: %d/%d) | genuine n=%u median=%d min=%d | impostor n=%u median=%d max=%d |",
           bgmode, g_getenv("GOODIX_SCALE") ?: "1.4", g_getenv("GOODIX_INVERT") != NULL,
           (double) minsum / mincnt, lowmin, mincnt,
           gen->len, g_array_index(gen, int, gen->len / 2), g_array_index(gen, int, 0),
           imp->len, g_array_index(imp, int, imp->len / 2), imax);
    int thr[] = {24, 40, imax + 1};
    for (int k = 0; k < 3; k++) {
        int ga = 0, fa = 0;
        for (guint i = 0; i < gen->len; i++)
            ga += g_array_index(gen, int, i) >= thr[k];
        for (guint i = 0; i < imp->len; i++)
            fa += g_array_index(imp, int, i) >= thr[k];
        printf(" thr%d: GA %d/%u FA %d/%u;", thr[k], ga, gen->len, fa, imp->len);
    }
    printf("\n");
    return 0;
}

/* NBIS (libfprint's mindtct + bozorth3) on a list of 8-bit PGMs.
 * usage: nbis_imgs PPMM file1.pgm file2.pgm ...
 * prints "MIN i count" lines, then "S i j score" for all i != j. */
#include "fp-image.h"
#include "fpi-image.h"
#include "fpi-print.h"
#include "fp-print-private.h"
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
static void done_cb(GObject* s, GAsyncResult* r, gpointer d) { GError* e = NULL; fp_image_detect_minutiae_finish(FP_IMAGE(s), r, &e); g_clear_error(&e); *(gboolean*) d = TRUE; }
int main(int argc, char** argv)
{
    double ppmm = atof(argv[1]);
    int n = argc - 2;
    struct xyt_struct** x = g_new0(struct xyt_struct*, n);
    for (int i = 0; i < n; i++) {
        g_autofree gchar* c = NULL; gsize len; int w, h, mx, off;
        g_file_get_contents(argv[i + 2], &c, &len, NULL);
        sscanf(c, "P5 %d %d %d%n", &w, &h, &mx, &off); off++;
        FpImage* img = fp_image_new(w, h);
        memcpy(img->data, c + off, w * h);
        img->ppmm = ppmm;
        if (getenv("PARTIAL")) img->flags |= FPI_IMAGE_PARTIAL;
        gboolean d = FALSE;
        fp_image_detect_minutiae(img, NULL, done_cb, &d);
        while (!d) g_main_context_iteration(NULL, TRUE);
        GPtrArray* m = fp_image_get_minutiae(img);
        printf("MIN %d %d\n", i, m ? (int) m->len : 0);
        if (m && m->len) {
            FpPrint* p = g_object_new(FP_TYPE_PRINT, "driver", "x", "device-id", "x", NULL);
            fpi_print_set_type(p, FPI_PRINT_NBIS);
            fpi_print_add_from_image(p, img, NULL);
            x[i] = g_memdup2(g_ptr_array_index(p->prints, 0), sizeof(struct xyt_struct));
            g_object_unref(p);
        }
        g_object_unref(img);
    }
    for (int i = 0; i < n; i++) {
        if (!x[i]) continue;
        int pl = bozorth_probe_init(x[i]);
        for (int j = 0; j < n; j++)
            if (i != j && x[j]) printf("S %d %d %d\n", i, j, bozorth_to_gallery(pl, x[i], x[j]));
    }
    return 0;
}

/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Check that the engine accepts this laptop's Windows calibration:
 *   cali-test GoodixEngineAdapter.dll CaliData.bin [sensor_type] [shift] */
#include "peloader.h"

#include <stdio.h>
#include <stdlib.h>

typedef int WINAPI (*fn_i)(int);
typedef int WINAPI (*fn_pu)(void*, unsigned);
typedef int WINAPI (*fn_p)(char*);

int main(int argc, char** argv)
{
    if (argc < 3) return 2;
    win_debug = getenv("GOODIX_ENGINE_DEBUG") != NULL;
    pe_image img;
    if (pe_load(&img, argv[1])) return 1;
    win_thread_init();
    if (pe_attach(&img)) return 1;
    FILE* f = fopen(argv[2], "rb");
    if (!f) return 1;
    static unsigned char buf[0x30000];
    size_t n = fread(buf, 1, sizeof buf, f);
    fclose(f);
    int type = argc > 3 ? atoi(argv[3]) : 12;
    int shift = argc > 4 ? atoi(argv[4]) : 0;
    char ver[64] = {0};
    ((fn_p) pe_export_by_name(&img, "getAlgorithmVersion"))(ver);
    printf("algorithm %s\n", ver);
    printf("ppp_param_init(%d) = 0x%x\n", type, ((fn_i) pe_export_by_name(&img, "ppp_param_init"))(type));
    int r = ((fn_pu) pe_export_by_name(&img, "preprocess_load_calidata"))(buf + shift, (unsigned) (n - shift));
    printf("preprocess_load_calidata(%zu bytes, shift %d) = 0x%x\n", n - shift, shift, r);
    return r != 0;
}
/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Load GoodixEngineAdapter.dll with our own PE loader and poke it.
 *   engine-test DLL [export...]
 * Calls each named export that takes no arguments and prints the result. */
#include "peloader.h"

#include <stdio.h>
#include <stdlib.h>

typedef uint64_t WINAPI (*fn0)(void);

int main(int argc, char** argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s GoodixEngineAdapter.dll [export...]\n", argv[0]);
        return 2;
    }
    win_debug = getenv("GOODIX_ENGINE_DEBUG") != NULL;
    pe_image img;
    if (pe_load(&img, argv[1])) return 1;
    win_thread_init();
    if (pe_attach(&img)) {
        fprintf(stderr, "DllMain failed\n");
        return 1;
    }
    printf("loaded at %p, DllMain ok\n", (void*) img.base);
    for (int i = 2; i < argc; i++) {
        fn0 f = (fn0) pe_export_by_name(&img, argv[i]);
        if (!f) { printf("%s: no such export\n", argv[i]); continue; }
        uint64_t r = f();
        printf("%s() = 0x%llx", argv[i], (unsigned long long) r);
        if (r > 0x10000 && r < 0x7fffffffffff) printf(" \"%.60s\"", (const char*) r);
        printf("\n");
    }
    return 0;
}
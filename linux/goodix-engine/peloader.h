/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Minimal PE32+ loader: maps a Windows x64 DLL into a Linux process and
 * resolves its imports against our own implementations (winapi.c). No Wine.
 * Only what one self-contained DLL needs: sections, base relocations,
 * imports by name, static TLS, a fake TEB/PEB reached through %gs. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define WINAPI __attribute__((ms_abi))

typedef struct {
    uint8_t* base;
    size_t size;
    uint32_t entry_rva;
    /* static TLS template */
    uint8_t* tls_start;
    size_t tls_size;
    size_t tls_zero;
    uint32_t* tls_index;
} pe_image;

/* One entry per Windows function we provide. dll may be NULL (any). */
typedef struct {
    const char* dll;
    const char* name;
    void* fn;
} pe_export;

extern pe_export winapi_table[];

/* Load and relocate. Unresolved imports are bound to a trap that reports
 * the function's name and aborts if it's ever called. */
int pe_load(pe_image* img, const char* path);
/* Run the DLL's entry point (DllMain, DLL_PROCESS_ATTACH). */
int pe_attach(pe_image* img);
void* pe_export_by_name(pe_image* img, const char* name);

/* Per-thread Windows environment. Must run on every thread before it
 * calls into the DLL. Idempotent. */
void win_thread_init(void);
extern pe_image* win_main_image;

/* Logging (GOODIX_ENGINE_DEBUG=1 for chatter). */
extern int win_debug;
void win_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
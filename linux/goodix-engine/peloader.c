/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Minimal PE32+ loader. See peloader.h. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "peloader.h"

#include <asm/prctl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

int win_debug;
pe_image* win_main_image;

void win_log(const char* fmt, ...)
{
    if (!win_debug)
        return;
    va_list ap;
    va_start(ap, fmt);
    fputs("[engine] ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

/* ---- PE structures (only the fields we use) ---------------------------- */

#pragma pack(push, 1)
typedef struct {
    uint32_t VirtualAddress, Size;
} DataDir;
typedef struct {
    uint32_t Signature;
    uint16_t Machine, NumberOfSections;
    uint32_t TimeDateStamp, PointerToSymbolTable, NumberOfSymbols;
    uint16_t SizeOfOptionalHeader, Characteristics;
    /* optional header (PE32+) */
    uint16_t Magic;
    uint8_t MajorLinker, MinorLinker;
    uint32_t SizeOfCode, SizeOfInitializedData, SizeOfUninitializedData;
    uint32_t AddressOfEntryPoint, BaseOfCode;
    uint64_t ImageBase;
    uint32_t SectionAlignment, FileAlignment;
    uint16_t v[6];
    uint32_t Win32VersionValue, SizeOfImage, SizeOfHeaders, CheckSum;
    uint16_t Subsystem, DllCharacteristics;
    uint64_t StackReserve, StackCommit, HeapReserve, HeapCommit;
    uint32_t LoaderFlags, NumberOfRvaAndSizes;
    DataDir dir[16];
} NtHeaders;
typedef struct {
    char Name[8];
    uint32_t VirtualSize, VirtualAddress, SizeOfRawData, PointerToRawData;
    uint32_t r[3];
    uint32_t Characteristics;
} Section;
typedef struct {
    uint32_t OriginalFirstThunk, TimeDateStamp, ForwarderChain, Name, FirstThunk;
} ImportDesc;
typedef struct {
    uint32_t Characteristics, TimeDateStamp;
    uint16_t Major, Minor;
    uint32_t Name, Base, NumberOfFunctions, NumberOfNames;
    uint32_t AddressOfFunctions, AddressOfNames, AddressOfNameOrdinals;
} ExportDir;
typedef struct {
    uint64_t StartAddressOfRawData, EndAddressOfRawData, AddressOfIndex, AddressOfCallBacks;
    uint32_t SizeOfZeroFill, Characteristics;
} TlsDir;
#pragma pack(pop)

enum { DIR_EXPORT = 0, DIR_IMPORT = 1, DIR_BASERELOC = 5, DIR_TLS = 9 };

/* ---- traps for functions we don't provide ------------------------------ */

__attribute__((noreturn, used)) static void win_unimplemented(const char* name)
{
    fprintf(stderr, "goodix-engine: the DLL called %s, which isn't implemented\n", name);
    abort();
}

/* Entered from a thunk with the function's name in r10. */
__attribute__((naked)) static void unimplemented_trampoline(void)
{
    __asm__("mov %r10, %rdi\n"
            "and $-16, %rsp\n"
            "call win_unimplemented\n");
}

/* Memory is never writable and executable at once, nor made executable
 * after being written (so it runs under systemd's MemoryDenyWriteExecute,
 * as fprintd uses): the image and the trap thunks are built in ordinary
 * memory, written to a memfd, and mapped from it with final permissions. */
#define THUNK_AREA 65536
static uint8_t* thunk_area;   /* reserved, final address */
static uint8_t thunk_stage[THUNK_AREA];
static size_t thunk_used;

static void* make_trap(const char* name)
{
    if (!thunk_area) {
        thunk_area = mmap(NULL, THUNK_AREA, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (thunk_area == MAP_FAILED)
            abort();
    }
    if (thunk_used + 32 > THUNK_AREA)
        abort();
    uint8_t* t = thunk_stage + thunk_used;
    void* final = thunk_area + thunk_used;
    thunk_used += 32;
    uint64_t n = (uint64_t) strdup(name), f = (uint64_t) unimplemented_trampoline;
    t[0] = 0x49; t[1] = 0xBA; memcpy(t + 2, &n, 8);   /* movabs r10, name */
    t[10] = 0x49; t[11] = 0xBB; memcpy(t + 12, &f, 8); /* movabs r11, trap */
    t[20] = 0x41; t[21] = 0xFF; t[22] = 0xE3;          /* jmp r11 */
    return final;
}

/* Copy @len staged bytes into a memfd and map them at @at: the code
 * ranges [exec_off, exec_off + exec_len) read+execute, the rest read+write. */
static int map_from_memfd(uint8_t* at, const uint8_t* staged, size_t len,
                          const size_t* exec_off, const size_t* exec_len, int n_exec)
{
    int fd = memfd_create("goodix-engine", MFD_CLOEXEC);
    if (fd < 0)
        return -1;
    for (size_t o = 0; o < len;) {
        ssize_t w = write(fd, staged + o, len - o);
        if (w <= 0) { close(fd); return -1; }
        o += (size_t) w;
    }
    if (mmap(at, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd, 0) == MAP_FAILED) {
        close(fd);
        return -1;
    }
    for (int i = 0; i < n_exec; i++)
        if (mmap(at + exec_off[i], exec_len[i], PROT_READ | PROT_EXEC, MAP_PRIVATE | MAP_FIXED,
                 fd, (off_t) exec_off[i]) == MAP_FAILED) {
            close(fd);
            return -1;
        }
    close(fd);
    return 0;
}

static void* lookup_import(const char* dll, const char* name)
{
    for (pe_export* e = winapi_table; e->name; e++) {
        if (strcmp(e->name, name))
            continue;
        if (e->dll && strcasecmp(e->dll, dll))
            continue;
        return e->fn;
    }
    return NULL;
}

/* ---- loading ------------------------------------------------------------ */

int pe_load(pe_image* img, const char* path)
{
    memset(img, 0, sizeof *img);
    FILE* f = fopen(path, "rb");
    if (!f)
        return -1;
    struct stat st;
    fstat(fileno(f), &st);
    uint8_t* file = malloc(st.st_size);
    if (fread(file, 1, st.st_size, f) != (size_t) st.st_size) {
        fclose(f);
        return -1;
    }
    fclose(f);

    if (file[0] != 'M' || file[1] != 'Z')
        return -2;
    NtHeaders* nt = (NtHeaders*) (file + *(uint32_t*) (file + 0x3c));
    if (nt->Signature != 0x4550 || nt->Magic != 0x20b || nt->Machine != 0x8664)
        return -2;

    /* Reserve the final address (the preferred base if we can: fewer
     * relocations), then build the image in a staging copy. */
    long pgsz = sysconf(_SC_PAGESIZE);
    size_t size = (nt->SizeOfImage + pgsz - 1) & ~(size_t) (pgsz - 1);
    uint8_t* final = mmap((void*) nt->ImageBase, size, PROT_NONE,
                          MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (final == MAP_FAILED)
        final = mmap(NULL, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (final == MAP_FAILED)
        return -3;
    uint8_t* base = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED)
        return -3;
    memcpy(base, file, nt->SizeOfHeaders);
    Section* sec = (Section*) ((uint8_t*) &nt->Magic + nt->SizeOfOptionalHeader);
    for (int i = 0; i < nt->NumberOfSections; i++) {
        size_t n = sec[i].SizeOfRawData < sec[i].VirtualSize || !sec[i].VirtualSize
                       ? sec[i].SizeOfRawData : sec[i].VirtualSize;
        memcpy(base + sec[i].VirtualAddress, file + sec[i].PointerToRawData, n);
    }
    nt = (NtHeaders*) (base + *(uint32_t*) (base + 0x3c));

    /* Base relocations, for the final address. */
    int64_t delta = (int64_t) (final - (uint8_t*) nt->ImageBase);
    if (delta && nt->dir[DIR_BASERELOC].Size) {
        uint8_t* p = base + nt->dir[DIR_BASERELOC].VirtualAddress;
        uint8_t* end = p + nt->dir[DIR_BASERELOC].Size;
        while (p < end) {
            uint32_t page = *(uint32_t*) p, bsize = *(uint32_t*) (p + 4);
            if (!bsize)
                break;
            for (uint16_t* e = (uint16_t*) (p + 8); (uint8_t*) e < p + bsize; e++) {
                int type = *e >> 12, off = *e & 0xfff;
                if (type == 10) /* IMAGE_REL_BASED_DIR64 */
                    *(uint64_t*) (base + page + off) += delta;
                else if (type != 0)
                    fprintf(stderr, "goodix-engine: relocation type %d unsupported\n", type);
            }
            p += bsize;
        }
    }
    nt->ImageBase = (uint64_t) final;

    /* Imports. */
    int missing = 0;
    for (ImportDesc* d = (ImportDesc*) (base + nt->dir[DIR_IMPORT].VirtualAddress);
         nt->dir[DIR_IMPORT].Size && d->Name; d++) {
        const char* dll = (const char*) base + d->Name;
        uint64_t* names = (uint64_t*) (base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        uint64_t* iat = (uint64_t*) (base + d->FirstThunk);
        for (; *names; names++, iat++) {
            if (*names >> 63) {
                win_log("import by ordinal from %s left as a trap", dll);
                *iat = (uint64_t) make_trap("<ordinal>");
                continue;
            }
            const char* name = (const char*) base + (uint32_t) *names + 2;
            void* fn = lookup_import(dll, name);
            if (!fn) {
                win_log("unresolved import %s!%s", dll, name);
                missing++;
                fn = make_trap(name);
            }
            *iat = (uint64_t) fn;
        }
    }
    win_log("loaded at %p, %d imports left as traps", (void*) final, missing);

    /* Map the staged image at its final address: code sections read+execute,
     * everything else read+write. */
    Section* fsec = (Section*) ((uint8_t*) &nt->Magic + nt->SizeOfOptionalHeader);
    size_t exec_off[16], exec_len[16];
    int n_exec = 0;
    for (int i = 0; i < nt->NumberOfSections && n_exec < 16; i++)
        if (fsec[i].Characteristics & 0x20000000) { /* IMAGE_SCN_MEM_EXECUTE */
            size_t vs = fsec[i].VirtualSize ? fsec[i].VirtualSize : fsec[i].SizeOfRawData;
            exec_off[n_exec] = fsec[i].VirtualAddress;
            exec_len[n_exec] = (vs + pgsz - 1) & ~(size_t) (pgsz - 1);
            n_exec++;
        }
    if (map_from_memfd(final, base, size, exec_off, exec_len, n_exec))
        return -4;
    munmap(base, size);
    base = final;
    nt = (NtHeaders*) (base + *(uint32_t*) (base + 0x3c));
    if (thunk_used) {
        size_t off0 = 0, len = THUNK_AREA;
        if (map_from_memfd(thunk_area, thunk_stage, THUNK_AREA, &off0, &len, 1))
            return -4;
    }

    /* Static TLS. */
    if (nt->dir[DIR_TLS].Size) {
        TlsDir* t = (TlsDir*) (base + nt->dir[DIR_TLS].VirtualAddress);
        img->tls_start = (uint8_t*) t->StartAddressOfRawData;
        img->tls_size = t->EndAddressOfRawData - t->StartAddressOfRawData;
        img->tls_zero = t->SizeOfZeroFill;
        img->tls_index = (uint32_t*) t->AddressOfIndex;
        *img->tls_index = 0;
        if (t->AddressOfCallBacks && *(uint64_t*) t->AddressOfCallBacks)
            win_log("TLS callbacks present (not run)");
    }

    img->base = base;
    img->size = size;
    img->entry_rva = nt->AddressOfEntryPoint;
    free(file);
    win_main_image = img;
    return 0;
}

void* pe_export_by_name(pe_image* img, const char* name)
{
    NtHeaders* nt = (NtHeaders*) (img->base + *(uint32_t*) (img->base + 0x3c));
    if (!nt->dir[DIR_EXPORT].Size)
        return NULL;
    ExportDir* ed = (ExportDir*) (img->base + nt->dir[DIR_EXPORT].VirtualAddress);
    uint32_t* names = (uint32_t*) (img->base + ed->AddressOfNames);
    uint16_t* ords = (uint16_t*) (img->base + ed->AddressOfNameOrdinals);
    uint32_t* funcs = (uint32_t*) (img->base + ed->AddressOfFunctions);
    for (uint32_t i = 0; i < ed->NumberOfNames; i++)
        if (!strcmp((char*) img->base + names[i], name))
            return img->base + funcs[ords[i]];
    return NULL;
}

/* ---- per-thread Windows environment ------------------------------------ */

static uint8_t* fake_peb;
static __thread uint8_t* my_teb;

void win_thread_init(void)
{
    if (my_teb)
        return;
    if (!fake_peb) {
        fake_peb = calloc(1, 0x1000);
        if (win_main_image)
            *(void**) (fake_peb + 0x10) = win_main_image->base; /* ImageBaseAddress */
        *(void**) (fake_peb + 0x30) = (void*) 1;                /* ProcessHeap */
    }
    uint8_t* teb = calloc(1, 0x2000);
    pthread_attr_t a;
    void* stack_lo = NULL;
    size_t stack_sz = 0;
    if (!pthread_getattr_np(pthread_self(), &a)) {
        pthread_attr_getstack(&a, &stack_lo, &stack_sz);
        pthread_attr_destroy(&a);
    }
    *(void**) (teb + 0x08) = (uint8_t*) stack_lo + stack_sz; /* StackBase */
    *(void**) (teb + 0x10) = stack_lo;                       /* StackLimit */
    *(void**) (teb + 0x30) = teb;                            /* Self */
    *(uint64_t*) (teb + 0x40) = getpid();
    *(uint64_t*) (teb + 0x48) = gettid();
    *(void**) (teb + 0x60) = fake_peb;
    /* ThreadLocalStoragePointer: slot 0 is this DLL's static TLS block. */
    void** slots = calloc(64, sizeof(void*));
    pe_image* img = win_main_image;
    if (img && img->tls_start) {
        uint8_t* blk = calloc(1, img->tls_size + img->tls_zero + 16);
        memcpy(blk, img->tls_start, img->tls_size);
        slots[*img->tls_index] = blk;
    }
    *(void***) (teb + 0x58) = slots;
    if (syscall(SYS_arch_prctl, ARCH_SET_GS, teb)) {
        perror("arch_prctl(ARCH_SET_GS)");
        abort();
    }
    my_teb = teb;
}

/* ---- DllMain ------------------------------------------------------------ */

typedef int WINAPI (*DllMainFn)(void* hinst, uint32_t reason, void* reserved);

int pe_attach(pe_image* img)
{
    win_thread_init();
    DllMainFn entry = (DllMainFn) (img->base + img->entry_rva);
    int r = entry(img->base, 1 /* DLL_PROCESS_ATTACH */, NULL);
    win_log("DllMain(PROCESS_ATTACH) = %d", r);
    return r ? 0 : -1;
}
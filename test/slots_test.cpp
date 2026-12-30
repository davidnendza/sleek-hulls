// slots_test <stormworks64.exe>: maps the game (nothing starts) and prints its 58 hull face slots: normal, area, middle.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
static uintptr_t g_base;
static void put(uintptr_t at, const void* p, size_t n) { DWORD old; VirtualProtect((void*)at, n, PAGE_EXECUTE_READWRITE, &old); memcpy((void*)at, p, n); }
static void jump(uintptr_t rva, void* to) { uint8_t b[12] = {0x48, 0xb8}; memcpy(b + 2, &to, 8); b[10] = 0xff, b[11] = 0xe0; put(g_base + rva, b, 12); }
static void* __fastcall m_new(size_t n) { return calloc(1, n); }
static void* __fastcall m_alloc(size_t n, size_t a) { return _aligned_malloc(n, a); }
static void __fastcall m_free(void* p) { _aligned_free(p); }
static void __fastcall m_delete(void* p, size_t) { free(p); }
int main(int argc, char** argv) {
    if (argc < 2) return 2;
    g_base = (uintptr_t)LoadLibraryExA(argv[1], 0, DONT_RESOLVE_DLL_REFERENCES);
    if (!g_base) return 3;
    const auto* nt = (IMAGE_NT_HEADERS*)(g_base + ((IMAGE_DOS_HEADER*)g_base)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != 0x6b21ad68) return printf("other build\n"), 4;
    jump(0x9bd998, m_new), jump(0x9bd58c, m_delete), jump(0xa679e4, m_alloc), jump(0xa679c8, m_free);
    if (argc > 2 && argv[2][0] == 'n') { // the normal the game gives a surface of each shape, with no turn of its own
        for (int shape = 1; shape <= 66; ++shape) {
            alignas(8) uint8_t surface[0x80] = {};
            const int one[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
            memcpy(surface + 0x14, one, sizeof one);
            *(int*)(surface + 0x38) = shape;
            *(int*)(surface + 0xc) = 2;
            float out[3] = {9, 9, 9};
            const float* n = ((const float* (*)(void*, float*))(g_base + 0x35bd00))(surface, out);
            printf("%d %.4f %.4f %.4f\n", shape, n[0], n[1], n[2]);
        }
        return 0;
    }
    const bool table = argc > 2;
    uintptr_t t = 0;
    if (table) { // what 0x355900 does on its first call, without its once-only guard (that needs the game's thread data)
        t = g_base + 0xdd8c00;
        ((void (*)(uintptr_t, size_t, size_t, uintptr_t, uintptr_t))(g_base + 0x9bd928))(t, 0x30, 0x3a, g_base + 0x3583a0, g_base + 0x3583c0);
        uintptr_t m = g_base + 0xdd9f20;
        for (int i = 0; i < 58; ++i) ((void (*)(uintptr_t))(g_base + 0x182b70))(m + i * 0x24);
        for (uint32_t i = 0; i < 58; ++i) {
            uint8_t tmp[0x40];
            const void* r = ((void* (*)(uintptr_t, void*, uint32_t))(g_base + 0x3552b0))(0, tmp, i);
            memcpy((void*)(m + i * 0x24), r, 0x24);
        }
        ((void (*)(uintptr_t))(g_base + 0x355a20))(t);
    }
    for (int i = 0; i < 58; ++i) {
        int slot = i;
        float n[3] = {};
        ((void*(*)(int*, float*))(g_base + 0x354c70))(&slot, n);
        const float area = ((float(*)(int*))(g_base + 0x354860))(&slot);
        int back = -1;
        ((void*(*)(int*, int*))(g_base + 0x354f60))(&slot, &back);
        printf("%d %.4f %.4f %.4f %.6f %d", i, n[0], n[1], n[2], area, back);
        if (t) { const float* c = (const float*)(t + i * 0x30 + 0x20); printf(" %.4f %.4f %.4f", c[0], c[1], c[2]); }
        printf("\n");
    }
}

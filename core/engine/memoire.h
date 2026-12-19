// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// ============================================================================================
// Grands blocs de mémoire (table de transposition, poids du réseau) alignés sur 2 Mo et, sous
// Linux, marqués pour les « grandes pages » (madvise MADV_HUGEPAGE, pages transparentes de 2 Mo).
// Ces blocs sont lus à des adresses aléatoires : avec des pages de 4 Ko, chaque lecture risque un
// défaut de TLB (traduction d'adresse) en plus du défaut de cache. Ailleurs (Mac, WASM), simple
// allocation alignée. Mémoire à zéro.
//
// Windows : grandes pages (VirtualAlloc + MEM_LARGE_PAGES) si le compte a le droit « Verrouiller
// des pages en mémoire » (SeLockMemoryPrivilege, accordé par l'administrateur), sinon allocation
// alignée ordinaire. Mesure du 17 décembre 2026 (Linux sans pages énormes, même binaire) : environ
// −8 % de nœuds/s ; c'est tout l'écart entre l'exécutable Windows et le binaire Linux AVX2.
// ============================================================================================
#include <cstddef>
#include <cstdlib>
#include <cstring>
#if defined(__linux__)
#include <sys/mman.h>
#endif
#if defined(_WIN32)
#include <malloc.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace memoire {

constexpr size_t ALIGNEMENT = size_t(2) << 20;   // 2 Mo

#if defined(_WIN32)
// Blocs obtenus en grandes pages (à rendre par VirtualFree) : peu nombreux (réseau, table).
inline void* g_grandesPages[16] = {};

// Active le droit SeLockMemoryPrivilege du processus (une fois) ; renvoie la taille d'une grande
// page, ou 0 si le droit manque.
inline size_t taillePageWindows() {
    static const size_t taille = [] {
        const size_t t = GetLargePageMinimum();
        if (!t) return size_t(0);
        HANDLE jeton;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &jeton))
            return size_t(0);
        TOKEN_PRIVILEGES tp{};
        bool ok = LookupPrivilegeValueA(nullptr, "SeLockMemoryPrivilege", &tp.Privileges[0].Luid);
        if (ok) {
            tp.PrivilegeCount = 1;
            tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            // Réussit même sans le droit : GetLastError dit s'il a vraiment été accordé
            ok = AdjustTokenPrivileges(jeton, FALSE, &tp, 0, nullptr, nullptr)
                 && GetLastError() == ERROR_SUCCESS;
        }
        CloseHandle(jeton);
        return ok ? t : size_t(0);
    }();
    return taille;
}

inline void* allouerGrandesPages(size_t taille) {
    const size_t page = taillePageWindows();
    if (!page) return nullptr;
    taille = (taille + page - 1) / page * page;
    void* p = VirtualAlloc(nullptr, taille, MEM_RESERVE | MEM_COMMIT | MEM_LARGE_PAGES, PAGE_READWRITE);
    if (!p) return nullptr;
    for (void*& c : g_grandesPages)
        if (!c) { c = p; return p; }     // mémoire déjà à zéro
    VirtualFree(p, 0, MEM_RELEASE);      // plus de place pour s'en souvenir : allocation ordinaire
    return nullptr;
}
#endif

inline void* allouerGrand(size_t taille) {
    taille = (taille + ALIGNEMENT - 1) / ALIGNEMENT * ALIGNEMENT;
#if defined(_WIN32)
    if (void* g = allouerGrandesPages(taille)) return g;
    void* p = _aligned_malloc(taille, ALIGNEMENT);
#else
    // posix_memalign plutôt que std::aligned_alloc : disponible aussi sur les anciens Android
    void* p = nullptr;
    if (posix_memalign(&p, ALIGNEMENT, taille) != 0) p = nullptr;
#endif
    if (!p) return nullptr;
#if defined(__linux__) && defined(MADV_HUGEPAGE)
    madvise(p, taille, MADV_HUGEPAGE);
#endif
    std::memset(p, 0, taille);
    return p;
}

inline void libererGrand(void* p) {
#if defined(_WIN32)
    if (!p) return;
    for (void*& c : g_grandesPages)
        if (c == p) { VirtualFree(p, 0, MEM_RELEASE); c = nullptr; return; }
    _aligned_free(p);
#else
    std::free(p);
#endif
}

#if defined(_WIN32)
// Nombre de blocs actuellement en grandes pages (pour l'information UCI)
inline int nbGrandesPages() {
    int n = 0;
    for (void* c : g_grandesPages) n += c != nullptr;
    return n;
}
#endif

}  // namespace memoire

/* Minimal HLE implementation of libSceUlt (User-Level Thread library).
 * Maps SceUltUlthread instances onto host-backed guest pthreads via runtime_thread.c
 * so every ULT thread receives a valid guest TCB, TLS slot, and stack.
 */
#include "runtime.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SCE_ULT_ERROR_BUSY ((int32_t)0x80560003)
#define SCE_ULT_ERROR_INVALID_DATA ((int32_t)0x80560001)

typedef int32_t (ABI *UltEntry)(uint64_t arg);

typedef struct UltThreadCtx {
    void *guest_key;
    UltEntry entry;
    uint64_t arg;
    int32_t status;
    int finished, joining;
    struct UltThreadCtx *next;
} UltThreadCtx;

/* A ulthread runs on a pooled worker: DW8XL starts and joins ~15 short ulthreads per frame (its
 * collision jobs), and a new host thread for each (1.25 MiB stack, start-up, join) cost the frame
 * more than the jobs did. On the PS4 ulthreads also run on the runtime's worker threads and share
 * their TLS. An idle worker takes the next ulthread; with none idle a new one starts, so every
 * ulthread still runs at once with the others (a job blocking on a mutex cannot stall another). */
typedef struct UltWorker {
    pthread_cond_t wake;
    UltThreadCtx *job;
    struct UltWorker *next_idle;
} UltWorker;

static pthread_mutex_t ult_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ult_done = PTHREAD_COND_INITIALIZER;
static UltThreadCtx *ult_threads = NULL;
static UltWorker *ult_idle = NULL;
static unsigned ult_workers = 0;

static ABI void *ult_worker_main(void *p) {
    UltWorker *w = (UltWorker *)p;
    pthread_mutex_lock(&ult_lock);
    for (;;) {
        while (!w->job) pthread_cond_wait(&w->wake, &ult_lock);
        UltThreadCtx *ctx = w->job;
        pthread_mutex_unlock(&ult_lock);
        int32_t ret = ctx->entry(ctx->arg);
        pthread_mutex_lock(&ult_lock);
        ctx->status = ret;
        ctx->finished = 1;
        w->job = NULL;
        w->next_idle = ult_idle;
        ult_idle = w;
        pthread_cond_broadcast(&ult_done);
    }
    return NULL;
}

static UltThreadCtx **ult_find(void *key) {
    UltThreadCtx **link = &ult_threads;
    while (*link && (*link)->guest_key != key) link = &(*link)->next;
    return link;
}

static ABI int32_t ult_initialize(void) {
    return 0;
}

static ABI int32_t ult_finalize(void) {
    return 0;
}

static ABI uint64_t ult_runtime_get_work_area_size(uint32_t num_max_thread, uint32_t num_max_queue) {
    return 0x1000u + (uint64_t)num_max_thread * 0x100u + (uint64_t)num_max_queue * 0x80u;
}

static ABI int32_t ult_runtime_opt_param_init(void *opt_param, uint32_t build_version) {
    (void)build_version;
    if (opt_param) memset(opt_param, 0, 32);
    return 0;
}

static ABI int32_t ult_runtime_create(void *runtime, const char *name, uint32_t num_worker_thread,
                                      void *work_area, const void *opt_param, uint32_t build_version) {
    (void)runtime; (void)work_area; (void)opt_param; (void)build_version;
    printf("Runtime: sceUltUlthreadRuntimeCreate('%s', workers=%u)\n", name ? name : "", num_worker_thread);
    return 0;
}

static ABI int32_t ult_runtime_destroy(void *runtime) {
    (void)runtime;
    return 0;
}

static ABI int32_t ult_thread_create(void *ulthread, const char *name, UltEntry entry, uint64_t arg,
                                     const void *opt_param, uint32_t build_version) {
    (void)opt_param; (void)build_version; (void)name;
    if (!ulthread || !entry) return SCE_ULT_ERROR_INVALID_DATA;

    UltThreadCtx *ctx = (UltThreadCtx *)calloc(1, sizeof(*ctx));
    if (!ctx) return -1;
    ctx->guest_key = ulthread;
    ctx->entry = entry;
    ctx->arg = arg;

    pthread_mutex_lock(&ult_lock);
    if (*ult_find(ulthread)) {
        pthread_mutex_unlock(&ult_lock);
        free(ctx);
        return SCE_ULT_ERROR_BUSY;
    }
    UltWorker *w = ult_idle;
    if (w) {
        ult_idle = w->next_idle;
        w->job = ctx;
        pthread_cond_signal(&w->wake);
    } else {
        w = (UltWorker *)calloc(1, sizeof(*w));
        if (!w) { pthread_mutex_unlock(&ult_lock); free(ctx); return -1; }
        pthread_cond_init(&w->wake, NULL);
        w->job = ctx;
        char worker_name[32];
        snprintf(worker_name, sizeof(worker_name), "UltWorker%u", ult_workers);
        void *handle = NULL;
        int32_t rc = runtime_thread_spawn(&handle, ult_worker_main, w, worker_name);
        if (rc) {
            pthread_mutex_unlock(&ult_lock);
            pthread_cond_destroy(&w->wake);
            free(w);
            free(ctx);
            return rc;
        }
        ++ult_workers;
        if ((ult_workers & (ult_workers - 1)) == 0)
            printf("Runtime: ulthread workers=%u\n", ult_workers);
    }
    ctx->next = ult_threads;
    ult_threads = ctx;
    pthread_mutex_unlock(&ult_lock);
    return 0;
}

static int32_t ult_join(void *ulthread, int32_t *status, int nonblocking) {
    pthread_mutex_lock(&ult_lock);
    UltThreadCtx *ctx = *ult_find(ulthread);
    if (!ctx || ctx->joining || (nonblocking && !ctx->finished)) {
        pthread_mutex_unlock(&ult_lock);
        return ctx ? SCE_ULT_ERROR_BUSY : SCE_ULT_ERROR_INVALID_DATA;
    }
    ctx->joining = 1;
    while (!ctx->finished) pthread_cond_wait(&ult_done, &ult_lock);
    *ult_find(ulthread) = ctx->next;
    pthread_mutex_unlock(&ult_lock);
    if (status) *status = ctx->status;
    free(ctx);
    return 0;
}

static ABI int32_t ult_thread_join(void *ulthread, int32_t *status) {
    return ult_join(ulthread, status, 0);
}

static ABI int32_t ult_thread_try_join(void *ulthread, int32_t *status) {
    return ult_join(ulthread, status, 1);
}

static const RuntimeExport ult_exports[] = {
    {"hZIg1EWGsHM#libSceUlt", ult_initialize},
    {"d-kSG2fLrvI#libSceUlt", ult_finalize},
    {"grs2pbc2awM#libSceUlt", ult_runtime_get_work_area_size},
    {"V2u3WLrwh64#libSceUlt", ult_runtime_opt_param_init},
    {"jw9FkZBXo-g#libSceUlt", ult_runtime_create},
    {"-gxcs521SvA#libSceUlt", ult_runtime_destroy},
    {"znI3q8S7KQ4#libSceUlt", ult_thread_create},
    {"gCeAI57LGgI#libSceUlt", ult_thread_join},
    {"DsW+3FTXL0Q#libSceUlt", ult_thread_try_join},
};

uintptr_t runtime_ult_resolve(const char *name) {
    for (size_t i = 0; i < sizeof(ult_exports) / sizeof(*ult_exports); ++i) {
        if (!strcmp(name, ult_exports[i].name)) {
            return (uintptr_t)ult_exports[i].function;
        }
    }
    return 0;
}

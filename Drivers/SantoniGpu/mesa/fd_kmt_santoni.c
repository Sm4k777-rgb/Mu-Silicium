/*
 * fd_kmt_santoni.c — Santoni Adreno 505 backend implementing Mesa's fd_kmt.h
 * over \\.\SantoniGpu kernel driver (SantoniGpu.sys v1.1.0).
 *
 * Implements the complete Mesa 26.2.7 + megler-w10m fd_kmt ABI:
 *   fd_kmt_open, fd_kmt_close, fd_kmt_get_info, fd_kmt_get_timestamp,
 *   fd_kmt_bo_alloc, fd_kmt_bo_free, fd_kmt_bo_import, fd_kmt_bo_map,
 *   fd_kmt_bo_unmap, fd_kmt_get_mem_stats, fd_kmt_add_stats_cb,
 *   fd_kmt_remove_stats_cb, fd_kmt_bo_wait, fd_kmt_submit,
 *   fd_kmt_fence_wait, fd_kmt_fence_signaled, fd_kmt_faults.
 */

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winioctl.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "fd_kmt.h"
#include "../SantoniGpu.h"

#define SANTONI_MAX_TRACKED_BOS 4096

struct santoni_bo_entry {
    uint32_t handle;
    uint32_t last_fence;
    uint64_t gpu_iova;
    uint64_t size;
    void    *cpu_va;
};

struct fd_kmt {
    HANDLE           dev;
    CRITICAL_SECTION lock;
    struct fd_kmt_info info;

    volatile LONG    last_completed_fence;
    volatile LONG    faults;

    uint32_t         live_count;
    uint64_t         live_bytes;
    uint32_t         alloc_fails;
    uint32_t         last_fail_status;

    struct santoni_bo_entry bos[SANTONI_MAX_TRACKED_BOS];
};

static inline bool
fence_reached(uint32_t completed, uint32_t target)
{
    if (target == 0)
        return true;
    return (int32_t)(completed - target) >= 0;
}

static void
update_completed_fence(struct fd_kmt *kmt, uint32_t completed)
{
    LONG cur = InterlockedCompareExchange(&kmt->last_completed_fence, 0, 0);
    while ((int32_t)(completed - (uint32_t)cur) > 0) {
        LONG prev = InterlockedCompareExchange(&kmt->last_completed_fence, (LONG)completed, cur);
        if (prev == cur)
            break;
        cur = prev;
    }
}

static bool
query_kernel_fence(struct fd_kmt *kmt, uint32_t *out_completed, uint32_t *out_faults)
{
    SANTONI_GPU_FENCE_RSP rsp;
    DWORD br = 0;
    memset(&rsp, 0, sizeof(rsp));
    if (!DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_GET_FENCE,
                         NULL, 0, &rsp, sizeof(rsp), &br, NULL) ||
        br < sizeof(rsp)) {
        return false;
    }
    update_completed_fence(kmt, rsp.LastFenceCompleted);
    if (rsp.Faults)
        InterlockedExchange(&kmt->faults, (LONG)rsp.Faults);
    if (out_completed)
        *out_completed = rsp.LastFenceCompleted;
    if (out_faults)
        *out_faults = rsp.Faults;
    return true;
}

int
fd_kmt_open(struct fd_kmt **out_kmt)
{
    if (!out_kmt)
        return -EINVAL;
    *out_kmt = NULL;

    HANDLE h = CreateFileW(
        SANTONI_GPU_WIN32_NAME,
        GENERIC_READ | GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL
    );
    if (h == INVALID_HANDLE_VALUE)
        return -ENODEV;

    SANTONI_GPU_INFO gi;
    DWORD br = 0;
    memset(&gi, 0, sizeof(gi));
    if (!DeviceIoControl(h, IOCTL_SANTONI_GPU_GET_INFO,
                         NULL, 0, &gi, sizeof(gi), &br, NULL) ||
        br < sizeof(gi) || gi.Stage < 7) {
        CloseHandle(h);
        return -ENODEV;
    }

    struct fd_kmt *kmt = (struct fd_kmt *)calloc(1, sizeof(*kmt));
    if (!kmt) {
        CloseHandle(h);
        return -ENOMEM;
    }

    kmt->dev = h;
    InitializeCriticalSection(&kmt->lock);

    kmt->info.gpu_id        = gi.GpuId ? gi.GpuId : 505;
    kmt->info.chip_id       = gi.ChipId ? gi.ChipId : 0x05000500ULL;
    kmt->info.gmem_base     = gi.GmemBase ? gi.GmemBase : 0x00100000ULL;
    kmt->info.gmem_size     = gi.GmemSize ? gi.GmemSize : 0x00022000U;
    kmt->info.va_size       = 0x100000000ULL; /* 32-bit PA SMMU OAS */
    kmt->info.nr_priorities = 1;
    kmt->info.max_freq      = (uint64_t)(gi.MaxFreqMhz ? gi.MaxFreqMhz : 200) * 1000000ULL;
    kmt->last_completed_fence = (LONG)gi.LastFenceCompleted;

    *out_kmt = kmt;
    return 0;
}

void
fd_kmt_close(struct fd_kmt *kmt)
{
    if (!kmt)
        return;

    /* Kernel IRP_MJ_CLEANUP waits for pending fences and frees all BOs for this handle */
    if (kmt->dev && kmt->dev != INVALID_HANDLE_VALUE)
        CloseHandle(kmt->dev);
    DeleteCriticalSection(&kmt->lock);
    free(kmt);
}

int
fd_kmt_get_info(struct fd_kmt *kmt, struct fd_kmt_info *info)
{
    if (!kmt || !info)
        return -EINVAL;
    *info = kmt->info;
    return 0;
}

int
fd_kmt_get_timestamp(struct fd_kmt *kmt, uint64_t *ts)
{
    if (!kmt || !ts)
        return -EINVAL;

    SANTONI_GPU_TIMESTAMP_RSP rsp;
    DWORD br = 0;
    memset(&rsp, 0, sizeof(rsp));
    if (!DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_GET_TIMESTAMP,
                         NULL, 0, &rsp, sizeof(rsp), &br, NULL) ||
        br < sizeof(rsp)) {
        *ts = 0;
        return -EIO;
    }
    *ts = rsp.Timestamp;
    return 0;
}

int
fd_kmt_bo_alloc(struct fd_kmt *kmt, uint64_t size, uint32_t flags,
                uint32_t *out_handle, uint64_t *out_iova)
{
    if (!kmt || !out_handle || !out_iova || size == 0)
        return -EINVAL;

    SANTONI_GPU_BO_ALLOC_REQ req;
    SANTONI_GPU_BO_ALLOC_RSP rsp;
    DWORD br = 0;
    memset(&req, 0, sizeof(req));
    memset(&rsp, 0, sizeof(rsp));
    req.Size  = size;
    req.Flags = (flags & FD_KMT_BO_CACHED) ? 1UL : 0UL;

    if (!DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_BO_ALLOC,
                         &req, sizeof(req), &rsp, sizeof(rsp), &br, NULL) ||
        br < sizeof(rsp) || rsp.Handle == 0) {
        DWORD err = GetLastError();
        EnterCriticalSection(&kmt->lock);
        kmt->alloc_fails++;
        kmt->last_fail_status = err;
        LeaveCriticalSection(&kmt->lock);
        return -ENOMEM;
    }

    EnterCriticalSection(&kmt->lock);
    int slot = -1;
    for (int i = 0; i < SANTONI_MAX_TRACKED_BOS; i++) {
        if (kmt->bos[i].handle == 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        LeaveCriticalSection(&kmt->lock);
        SANTONI_GPU_BO_FREE_REQ freq = { rsp.Handle };
        DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_BO_FREE,
                        &freq, sizeof(freq), NULL, 0, &br, NULL);
        return -ENOMEM;
    }

    kmt->bos[slot].handle     = rsp.Handle;
    kmt->bos[slot].last_fence = 0;
    kmt->bos[slot].gpu_iova   = rsp.GpuIova;
    kmt->bos[slot].size       = rsp.Size;
    kmt->bos[slot].cpu_va     = (void *)(uintptr_t)rsp.CpuUserVa;
    kmt->live_count++;
    kmt->live_bytes += rsp.Size;
    LeaveCriticalSection(&kmt->lock);

    *out_handle = rsp.Handle;
    *out_iova   = rsp.GpuIova;
    return 0;
}

void
fd_kmt_bo_free(struct fd_kmt *kmt, uint32_t handle)
{
    if (!kmt || handle == 0)
        return;

    uint32_t wait_fence = 0;
    EnterCriticalSection(&kmt->lock);
    for (int i = 0; i < SANTONI_MAX_TRACKED_BOS; i++) {
        if (kmt->bos[i].handle == handle) {
            wait_fence = kmt->bos[i].last_fence;
            if (kmt->live_count > 0)
                kmt->live_count--;
            if (kmt->live_bytes >= kmt->bos[i].size)
                kmt->live_bytes -= kmt->bos[i].size;
            memset(&kmt->bos[i], 0, sizeof(kmt->bos[i]));
            break;
        }
    }
    LeaveCriticalSection(&kmt->lock);

    /* Ensure GPU is done touching this BO's physical memory before kernel frees it */
    if (wait_fence != 0 && !fd_kmt_fence_signaled(kmt, wait_fence)) {
        fd_kmt_fence_wait(kmt, wait_fence, 2000000000ULL);
    }

    SANTONI_GPU_BO_FREE_REQ req = { handle };
    DWORD br = 0;
    DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_BO_FREE,
                    &req, sizeof(req), NULL, 0, &br, NULL);
}

int
fd_kmt_bo_import(struct fd_kmt *kmt, void *share, int is_nt,
                 uint32_t *out_handle, uint64_t *out_iova, uint64_t *out_size)
{
    if (!kmt || !share || !out_handle || !out_iova || !out_size)
        return -EINVAL;

    /* is_nt == 2: Santoni zero-copy User-VA import (pins WDDM Lock2 MmWriteCombined VA
     * into Adreno 505 SMMU CB0 4 KB L3 page tables at 0x40000000..0x7FFFFFFF).
     * Caller passes input byte size in *out_size.
     */
    if (is_nt != 2 || *out_size == 0)
        return -ENOSYS;

    SANTONI_GPU_BO_IMPORT_UVA_REQ req;
    SANTONI_GPU_BO_ALLOC_RSP rsp;
    DWORD br = 0;
    memset(&req, 0, sizeof(req));
    memset(&rsp, 0, sizeof(rsp));
    req.UserVa = (ULONGLONG)(uintptr_t)share;
    req.Size   = *out_size;

    if (!DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_BO_IMPORT_UVA,
                         &req, sizeof(req), &rsp, sizeof(rsp), &br, NULL) ||
        br < sizeof(rsp) || rsp.Handle == 0) {
        DWORD err = GetLastError();
        EnterCriticalSection(&kmt->lock);
        kmt->alloc_fails++;
        kmt->last_fail_status = err;
        LeaveCriticalSection(&kmt->lock);
        return -ENOMEM;
    }

    EnterCriticalSection(&kmt->lock);
    int slot = -1;
    for (int i = 0; i < SANTONI_MAX_TRACKED_BOS; i++) {
        if (kmt->bos[i].handle == 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        LeaveCriticalSection(&kmt->lock);
        SANTONI_GPU_BO_FREE_REQ freq = { rsp.Handle };
        DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_BO_FREE,
                        &freq, sizeof(freq), NULL, 0, &br, NULL);
        return -ENOMEM;
    }

    kmt->bos[slot].handle     = rsp.Handle;
    kmt->bos[slot].last_fence = 0;
    kmt->bos[slot].gpu_iova   = rsp.GpuIova;
    kmt->bos[slot].size       = rsp.Size;
    kmt->bos[slot].cpu_va     = share;
    kmt->live_count++;
    kmt->live_bytes += rsp.Size;
    LeaveCriticalSection(&kmt->lock);

    *out_handle = rsp.Handle;
    *out_iova   = rsp.GpuIova;
    *out_size   = rsp.Size;
    return 0;
}

int
fd_kmt_bo_map(struct fd_kmt *kmt, uint32_t handle, void **out_ptr)
{
    if (!kmt || !out_ptr || handle == 0)
        return -EINVAL;

    void *va = NULL;
    EnterCriticalSection(&kmt->lock);
    for (int i = 0; i < SANTONI_MAX_TRACKED_BOS; i++) {
        if (kmt->bos[i].handle == handle) {
            va = kmt->bos[i].cpu_va;
            break;
        }
    }
    LeaveCriticalSection(&kmt->lock);

    if (!va)
        return -ENOENT;
    *out_ptr = va;
    return 0;
}

int
fd_kmt_bo_unmap(struct fd_kmt *kmt, uint32_t handle)
{
    /* Kernel keeps permanent WC mapping until fd_kmt_bo_free; returning -ENOSYS
     * tells Mesa fd_bo_unmap() to keep bo->map cached cleanly.
     */
    (void)kmt; (void)handle;
    return -ENOSYS;
}

void
fd_kmt_get_mem_stats(struct fd_kmt *kmt, struct fd_kmt_mem_stats *s)
{
    if (!s)
        return;
    memset(s, 0, sizeof(*s));
    if (!kmt)
        return;

    EnterCriticalSection(&kmt->lock);
    s->live_count       = kmt->live_count;
    s->live_bytes       = kmt->live_bytes;
    s->mapped_count     = kmt->live_count;
    s->mapped_bytes     = kmt->live_bytes;
    s->alloc_fails      = kmt->alloc_fails;
    s->last_fail_status = kmt->last_fail_status;
    LeaveCriticalSection(&kmt->lock);
}

void
fd_kmt_add_stats_cb(fd_kmt_stats_cb cb, void *data)
{
    (void)cb; (void)data;
}

void
fd_kmt_remove_stats_cb(fd_kmt_stats_cb cb, void *data)
{
    (void)cb; (void)data;
}

int
fd_kmt_bo_wait(struct fd_kmt *kmt, uint32_t handle, uint32_t op,
               uint64_t timeout_ns)
{
    (void)op;
    if (!kmt || handle == 0)
        return -EINVAL;

    uint32_t target = 0;
    EnterCriticalSection(&kmt->lock);
    for (int i = 0; i < SANTONI_MAX_TRACKED_BOS; i++) {
        if (kmt->bos[i].handle == handle) {
            target = kmt->bos[i].last_fence;
            break;
        }
    }
    LeaveCriticalSection(&kmt->lock);

    if (target == 0 || fd_kmt_fence_signaled(kmt, target))
        return 0;

    if (timeout_ns == 0)
        return -EBUSY;

    return fd_kmt_fence_wait(kmt, target, timeout_ns);
}

int
fd_kmt_submit(struct fd_kmt *kmt,
              const struct fd_kmt_cmd *cmds, uint32_t nr_cmds,
              const struct fd_kmt_bo_ref *bos, uint32_t nr_bos,
              uint32_t *out_fence)
{
    if (!kmt)
        return -EINVAL;

    /* Flush ARM64 write-combining buffers before kicking GPU DMA! */
    MemoryBarrier();

    uint32_t last_fence = 0;
    uint32_t offset = 0;

    /* Handle nr_cmds == 0 (empty fence submit) as well as > 256 commands */
    do {
        uint32_t batch = nr_cmds - offset;
        if (batch > SANTONI_GPU_MAX_SUBMIT_CMDS)
            batch = SANTONI_GPU_MAX_SUBMIT_CMDS;

        SANTONI_GPU_SUBMIT_REQ req;
        SANTONI_GPU_SUBMIT_RSP rsp;
        DWORD br = 0;
        memset(&req, 0, sizeof(req));
        memset(&rsp, 0, sizeof(rsp));
        req.NrCmds = batch;
        for (uint32_t i = 0; i < batch; i++) {
            req.Cmds[i].Iova     = cmds[offset + i].iova;
            req.Cmds[i].SizeDw   = cmds[offset + i].size_dw;
            req.Cmds[i].BoHandle = cmds[offset + i].handle;
        }

        if (!DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_SUBMIT,
                             &req, sizeof(req), &rsp, sizeof(rsp), &br, NULL) ||
            br < sizeof(rsp)) {
            return -EIO;
        }
        last_fence = rsp.Fence;
        offset += batch;
    } while (offset < nr_cmds);

    if (bos && nr_bos > 0 && last_fence != 0) {
        EnterCriticalSection(&kmt->lock);
        for (uint32_t b = 0; b < nr_bos; b++) {
            uint32_t h = bos[b].handle;
            if (h == 0)
                continue;
            for (int i = 0; i < SANTONI_MAX_TRACKED_BOS; i++) {
                if (kmt->bos[i].handle == h) {
                    if ((int32_t)(last_fence - kmt->bos[i].last_fence) > 0)
                        kmt->bos[i].last_fence = last_fence;
                    break;
                }
            }
        }
        LeaveCriticalSection(&kmt->lock);
    }

    if (out_fence)
        *out_fence = last_fence;
    return 0;
}

int
fd_kmt_fence_wait(struct fd_kmt *kmt, uint32_t fence, uint64_t timeout_ns)
{
    if (!kmt)
        return -EINVAL;
    if (fence == 0)
        return 0;

    if (fd_kmt_fence_signaled(kmt, fence))
        return 0;

    if (timeout_ns == 0)
        return -ETIMEDOUT;

    ULONG timeout_ms;
    if (timeout_ns == UINT64_MAX) {
        timeout_ms = 5000; /* 5s safety ceiling to avoid permanent deadlock on GPU hang */
    } else {
        uint64_t ms = (timeout_ns + 999999ULL) / 1000000ULL;
        if (ms == 0) ms = 1;
        if (ms > 5000) ms = 5000;
        timeout_ms = (ULONG)ms;
    }

    SANTONI_GPU_WAIT_FENCE_REQ req;
    req.Fence     = fence;
    req.TimeoutMs = timeout_ms;
    DWORD br = 0;
    if (!DeviceIoControl(kmt->dev, IOCTL_SANTONI_GPU_WAIT_FENCE,
                         &req, sizeof(req), NULL, 0, &br, NULL)) {
        DWORD err = GetLastError();
        if (err == ERROR_SEM_TIMEOUT || err == WAIT_TIMEOUT || err == ERROR_IO_PENDING) {
            query_kernel_fence(kmt, NULL, NULL);
            return -ETIMEDOUT;
        }
        return -EIO;
    }

    update_completed_fence(kmt, fence);
    MemoryBarrier();
    return 0;
}

bool
fd_kmt_fence_signaled(struct fd_kmt *kmt, uint32_t fence)
{
    if (!kmt || fence == 0)
        return true;

    uint32_t cached = (uint32_t)InterlockedCompareExchange(&kmt->last_completed_fence, 0, 0);
    if (fence_reached(cached, fence))
        return true;

    uint32_t completed = 0;
    if (query_kernel_fence(kmt, &completed, NULL))
        return fence_reached(completed, fence);

    return false;
}

uint32_t
fd_kmt_faults(struct fd_kmt *kmt)
{
    if (!kmt)
        return 0;
    return (uint32_t)InterlockedCompareExchange(&kmt->faults, 0, 0);
}

/*
 * SPDX-FileCopyrightText: The LineageOS Project
 * SPDX-License-Identifier: Apache-2.0
 */

/*
 * The ION handle API for blobs built against a pre-4.12 kernel. ION has only
 * file descriptors since then, so a handle is the file descriptor here.
 */

#include <errno.h>
#include <ion/ion.h>
#include <linux/dma-buf.h>
#include <sys/ioctl.h>
#include <unistd.h>

int ion_alloc(int fd, size_t len, size_t align, unsigned int heap_mask, unsigned int flags,
              ion_user_handle_t* handle) {
    int buf_fd;
    int ret;

    if (!handle) return -EINVAL;

    ret = ion_alloc_fd(fd, len, align, heap_mask, flags, &buf_fd);
    if (ret < 0) return ret;

    *handle = buf_fd;
    return 0;
}

int ion_share(int fd __unused, ion_user_handle_t handle, int* share_fd) {
    int ret;

    if (!share_fd) return -EINVAL;

    ret = dup(handle);
    if (ret < 0) return -errno;

    *share_fd = ret;
    return 0;
}

int ion_free(int fd __unused, ion_user_handle_t handle) {
    return close(handle) < 0 ? -errno : 0;
}

/* Writes the CPU caches back, like ION_IOC_SYNC did */
int ion_sync_fd(int fd __unused, int handle_fd) {
    struct dma_buf_sync sync = {
            .flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW,
    };

    return ioctl(handle_fd, DMA_BUF_IOCTL_SYNC, &sync) < 0 ? -errno : 0;
}

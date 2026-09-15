/* io.c - reading a whole file into one block. */

#include "internal.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define CTYGL_READ_CHUNK 65536

/* Fills the error and returns 0. */
static int fail_io(CTYGLError *error, const char *message)
{
    if (error) {
        error->status = CTYGL_ERROR_IO;
        error->offset = 0;
        error->line = 0;
        error->column = 0;
        error->message = message;
    }

    return 0;
}

int ctygl_read_file(const char *path, const CTYGLAllocator *allocator, char **out_data,
                    size_t *out_size, size_t *out_block, CTYGLError *error)
{
    struct stat info;
    int descriptor;
    char *data;
    size_t capacity;
    size_t size = 0;

    descriptor = open(path, O_RDONLY);
    if (descriptor < 0)
        return fail_io(error, "cannot open the file");

    /* The size of a regular file is the exact allocation, anything else grows. */
    if (fstat(descriptor, &info) == 0 && S_ISREG(info.st_mode) && info.st_size > 0)
        capacity = (size_t)info.st_size;
    else
        capacity = CTYGL_READ_CHUNK;

    data = (char *)allocator->alloc(allocator->user_data, capacity);
    if (!data) {
        close(descriptor);
        if (error) {
            error->status = CTYGL_ERROR_MEMORY;
            error->message = "out of memory";
        }
        return 0;
    }

    for (;;) {
        ssize_t taken;

        if (size == capacity) {
            /* Only reached when the file grew under us or is not a regular one. */
            size_t wanted = capacity * 2;
            char *bigger = (char *)allocator->alloc(allocator->user_data, wanted);

            if (!bigger) {
                allocator->free(allocator->user_data, data, capacity);
                close(descriptor);
                if (error) {
                    error->status = CTYGL_ERROR_MEMORY;
                    error->message = "out of memory";
                }
                return 0;
            }

            memcpy(bigger, data, size);
            allocator->free(allocator->user_data, data, capacity);
            data = bigger;
            capacity = wanted;
        }

        taken = read(descriptor, data + size, capacity - size);
        if (taken < 0) {
            if (errno == EINTR)
                continue;
            allocator->free(allocator->user_data, data, capacity);
            close(descriptor);
            return fail_io(error, "cannot read the file");
        }
        if (taken == 0)
            break;

        size += (size_t)taken;
    }

    close(descriptor);
    *out_data = data;
    *out_size = size;
    *out_block = capacity; /* the allocated size, which is what frees it */
    return 1;
}

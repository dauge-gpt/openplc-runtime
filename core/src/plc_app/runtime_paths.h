// SPDX-License-Identifier: GPL-3.0-only

#ifndef OPENPLC_RUNTIME_PATHS_H
#define OPENPLC_RUNTIME_PATHS_H

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/un.h>

#define OPENPLC_RUNTIME_DEFAULT_DIR "/run/runtime"
#define OPENPLC_RUNTIME_PATH_CAPACITY (sizeof(((struct sockaddr_un *)0)->sun_path))

static inline bool openplc_runtime_path(char *path, size_t capacity, const char *name)
{
    const char *directory = getenv("OPENPLC_RUNTIME_DIR");
    if (!directory || !directory[0])
        directory = OPENPLC_RUNTIME_DEFAULT_DIR;
    if (directory[0] != '/')
        return false;

    size_t length = strlen(directory);
    while (length > 1 && directory[length - 1] == '/')
        --length;
    if (length >= capacity)
        return false;
    const char *separator = directory[length - 1] == '/' ? "" : "/";
    int written = snprintf(path, capacity, "%.*s%s%s", (int)length, directory, separator, name);
    return written >= 0 && (size_t)written < capacity;
}

#endif

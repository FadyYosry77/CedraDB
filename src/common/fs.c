#include "common/fs.h"

#include <errno.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>

int cedar_mkdir_p(const char *path)
{
    char buffer[1024];
    size_t length = 0;
    size_t i = 0;

    if (path == 0 || *path == '\0') {
        return 0;
    }

    length = strlen(path);
    if (length >= sizeof(buffer)) {
        return 0;
    }

    memcpy(buffer, path, length + 1);

    while (length > 1 && buffer[length - 1] == '/') {
        buffer[length - 1] = '\0';
        length--;
    }

    for (i = 1; i < length; i++) {
        if (buffer[i] == '/') {
            buffer[i] = '\0';
            if (mkdir(buffer, 0755) != 0 && errno != EEXIST) {
                return 0;
            }
            buffer[i] = '/';
        }
    }

    if (mkdir(buffer, 0755) != 0 && errno != EEXIST) {
        return 0;
    }

    return 1;
}

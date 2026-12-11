// Single-file ARM64 launcher.  The release script converts the core ELF to a
// linker object and links it into this small executable, so the distributed
// .sh-suffixed file has no sibling payload to locate or edit.
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

extern const unsigned char _binary_cfm_overlay_payload_bin_start[];
extern const unsigned char _binary_cfm_overlay_payload_bin_end[];

static int write_all(int fd, const unsigned char *data, size_t size) {
    while (size) {
        const ssize_t n = write(fd, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        data += (size_t)n;
        size -= (size_t)n;
    }
    return 1;
}

static int install_core(const char *path) {
    const unsigned char *begin = _binary_cfm_overlay_payload_bin_start;
    const unsigned char *end = _binary_cfm_overlay_payload_bin_end;
    if (!begin || !end || end <= begin) return 0;
    const size_t size = (size_t)(end - begin);

    char temporary[256];
    const int count = snprintf(temporary, sizeof(temporary), "%s.tmp.%ld",
                               path, (long)getpid());
    if (count <= 0 || (size_t)count >= sizeof(temporary)) return 0;
    const int fd = open(temporary, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0700);
    if (fd < 0) return 0;
    const int ok = write_all(fd, begin, size) && fchmod(fd, 0700) == 0 &&
                   fsync(fd) == 0 && close(fd) == 0 && rename(temporary, path) == 0;
    if (!ok) {
        close(fd);
        unlink(temporary);
    }
    return ok;
}

int main(int argc, char **argv) {
    if (geteuid() != 0) {
        dprintf(STDERR_FILENO, "请在 MT 管理器中授予 Root 后执行此成品\n");
        return 1;
    }
    const char *directory = "/data/local/tmp/huanmie-cfm";
    const char *core = "/data/local/tmp/huanmie-cfm/cfm_overlay-single";
    if (mkdir(directory, 0700) != 0 && errno != EEXIST) {
        dprintf(STDERR_FILENO, "无法创建运行目录: %s\n", strerror(errno));
        return 1;
    }
    // Always replace the extracted core atomically.  This prevents a stale or
    // partially written executable from surviving a previous interrupted run.
    if (!install_core(core)) {
        dprintf(STDERR_FILENO, "内置 ELF 解包失败: %s\n", strerror(errno));
        return 1;
    }
    argv[0] = (char *)core;
    execv(core, argv);
    dprintf(STDERR_FILENO, "启动内置 ELF 失败: %s\n", strerror(errno));
    return 1;
}

/* senja-kexec - jalankan kernel lain tanpa melewati BIOS/UEFI dan bootloader.
 *
 *   senja-kexec -l VMLINUZ "BARIS PERINTAH KERNEL"   muat kernel ke memori
 *   senja-kexec -e                                   pindah ke kernel yang dimuat
 *
 * Dipakai senja-update: sistem dari ISO/USB menyala seperti biasa, lalu
 * berpindah ke versi yang lebih baru yang tersimpan di partisi SENJA_DATA.
 * Initramfs Senja tertanam di dalam kernel, jadi cukup satu berkas.
 * Di antara -l dan -e partisi data bisa dilepas dengan rapi.
 */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <linux/kexec.h>
#include <linux/reboot.h>

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "-l")) {
        int fd = open(argv[2], O_RDONLY | O_CLOEXEC);
        if (fd < 0) { perror(argv[2]); return 1; }
        const char *cmd = argv[3];
        if (syscall(SYS_kexec_file_load, fd, -1, strlen(cmd) + 1, cmd, KEXEC_FILE_NO_INITRAMFS) != 0) {
            perror("senja-kexec: kexec_file_load");
            return 1;
        }
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "-e")) {
        sync();
        reboot(LINUX_REBOOT_CMD_KEXEC);
        perror("senja-kexec: reboot");          /* hanya sampai sini bila gagal */
        return 1;
    }
    fprintf(stderr, "pakai: senja-kexec -l VMLINUZ \"BARIS PERINTAH\"  |  senja-kexec -e\n");
    return 2;
}

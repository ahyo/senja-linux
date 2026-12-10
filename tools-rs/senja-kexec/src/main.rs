//! senja-kexec - jalankan kernel lain tanpa melewati BIOS/UEFI dan bootloader.
//!
//!   senja-kexec -l VMLINUZ "BARIS PERINTAH KERNEL"   muat kernel ke memori
//!   senja-kexec -e                                   pindah ke kernel yang dimuat
//!
//! Dipakai senja-update: sistem dari ISO/USB menyala seperti biasa, lalu berpindah ke versi
//! yang lebih baru di partisi SENJA_DATA. Initramfs Senja tertanam di kernel, jadi cukup satu
//! berkas. Di antara -l dan -e partisi data bisa dilepas dengan rapi.
use std::ffi::CString;
use std::fs::File;
use std::io;
use std::os::fd::AsRawFd;
use std::process::ExitCode;

const KEXEC_FILE_NO_INITRAMFS: libc::c_ulong = 0x4;

fn load(kernel: &str, cmdline: &str) -> io::Result<()> {
    let f = File::open(kernel).map_err(|e| io::Error::new(e.kind(), format!("{kernel}: {e}")))?;
    let cmd = CString::new(cmdline).map_err(|_| io::Error::other("baris perintah berisi NUL"))?;
    let len = cmd.as_bytes_with_nul().len();
    // kexec_file_load(kernel_fd, initrd_fd, cmdline_len, cmdline, flags)
    let r = unsafe {
        libc::syscall(libc::SYS_kexec_file_load, f.as_raw_fd(), -1 as libc::c_int, len, cmd.as_ptr(), KEXEC_FILE_NO_INITRAMFS)
    };
    if r != 0 {
        let e = io::Error::last_os_error();
        return Err(io::Error::new(e.kind(), format!("kexec_file_load: {e}")));
    }
    Ok(())
}

fn exec() -> io::Error {
    unsafe {
        libc::sync();
        libc::reboot(libc::LINUX_REBOOT_CMD_KEXEC);
    }
    let e = io::Error::last_os_error(); // hanya sampai sini bila gagal
    io::Error::new(e.kind(), format!("reboot: {e}"))
}

fn main() -> ExitCode {
    let a: Vec<String> = std::env::args().collect();
    let r = match a.iter().map(String::as_str).collect::<Vec<_>>()[1..] {
        ["-l", kernel, cmdline] => load(kernel, cmdline),
        ["-e"] => Err(exec()),
        _ => {
            eprintln!("pakai: senja-kexec -l VMLINUZ \"BARIS PERINTAH\"  |  senja-kexec -e");
            return ExitCode::from(2);
        }
    };
    match r {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("senja-kexec: {e}");
            ExitCode::FAILURE
        }
    }
}

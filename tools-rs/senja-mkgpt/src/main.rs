//! senja-mkgpt - tabel partisi GPT untuk instalasi Senja.
//!
//!   senja-mkgpt DISK BOOT_MB          tabel baru (ISI DISK LAMA HILANG)
//!   senja-mkgpt --info DISK           daftar partisi + ruang kosong terbesar (tanpa menulis)
//!   senja-mkgpt --add DISK MIN_MB     tambah partisi SENJA_DATA di ruang kosong terbesar
//!                                     (berdampingan dengan Windows); partisi lain tidak diubah
//!
//! Tabel baru: ESP BOOT_MB MiB ("SENJA_BOOT", FAT32) + data Linux sisa disk ("SENJA_DATA",
//! ext4), rata 1 MiB, dengan MBR pelindung dan header + tabel GPT utama dan cadangan.
mod gpt;

use std::fs::{File, OpenOptions};
use std::io;
use std::os::fd::AsRawFd;
use std::os::unix::fs::{FileExt, OpenOptionsExt};
use std::process::ExitCode;

// ioctl blok (linux/fs.h, linux/blkpg.h)
const BLKGETSIZE64: libc::c_ulong = 0x8008_1272;
const BLKSSZGET: libc::c_ulong = 0x1268;
const BLKRRPART: libc::c_ulong = 0x125F;
const BLKPG: libc::c_ulong = 0x1269;
const BLKPG_ADD_PARTITION: libc::c_int = 1;

#[repr(C)]
struct BlkpgPartition {
    start: libc::c_longlong,
    length: libc::c_longlong,
    pno: libc::c_int,
    devname: [libc::c_char; 64],
    volname: [libc::c_char; 64],
}
#[repr(C)]
struct BlkpgIoctlArg {
    op: libc::c_int,
    flags: libc::c_int,
    datalen: libc::c_int,
    data: *mut libc::c_void,
}

struct Disk {
    f: File,
    bytes: u64,
    ss: u64,
    image: bool, // berkas citra biasa (uji), bukan perangkat blok
}

fn ctx<T>(r: io::Result<T>, what: &str) -> io::Result<T> {
    r.map_err(|e| io::Error::new(e.kind(), format!("{what}: {e}")))
}

fn open(path: &str, write: bool, excl: bool) -> io::Result<Disk> {
    let mut o = OpenOptions::new();
    o.read(true).write(write);
    if excl {
        o.custom_flags(libc::O_EXCL);
    }
    let f = ctx(o.open(path), path)?;
    let meta = f.metadata()?;
    if meta.is_file() {
        return Ok(Disk { bytes: meta.len(), ss: 512, image: true, f });
    }
    let (mut bytes, mut ss) = (0u64, 0 as libc::c_int);
    let fd = f.as_raw_fd();
    if unsafe { libc::ioctl(fd, BLKGETSIZE64 as _, &mut bytes) } != 0 || unsafe { libc::ioctl(fd, BLKSSZGET as _, &mut ss) } != 0 {
        return ctx(Err(io::Error::last_os_error()), "ukuran disk");
    }
    Ok(Disk { f, bytes, ss: ss as u64, image: false })
}

fn write_all(d: &Disk, w: &[gpt::Write]) -> io::Result<()> {
    for (off, b) in w {
        ctx(d.f.write_all_at(b, *off), "tulis")?;
    }
    ctx(d.f.sync_all(), "fsync")
}

fn read_gpt(d: &Disk) -> Result<gpt::Gpt, gpt::Error> {
    gpt::Gpt::read(d.ss, d.bytes / d.ss, |off, len| {
        let mut b = vec![0u8; len];
        d.f.read_exact_at(&mut b, off)?;
        Ok(b)
    })
}

fn random16() -> io::Result<[u8; 16]> {
    let mut b = [0u8; 16];
    ctx(File::open("/dev/urandom").and_then(|f| f.read_exact_at(&mut b, 0)), "urandom")?;
    Ok(b)
}

fn cmd_info(path: &str) -> io::Result<u8> {
    let d = open(path, false, false)?;
    let g = match read_gpt(&d) {
        Ok(g) => g,
        Err(e) => {
            println!("error {e}");
            return Ok(1);
        }
    };
    let mib = 1_048_576 / d.ss;
    for p in g.parts() {
        let name = if p.name.is_empty() { "-" } else { &p.name };
        println!("part {} {} {} {}", p.num, (p.end - p.start + 1) / mib, p.kind, name);
    }
    println!("free {}", g.largest_free().2 / mib);
    Ok(0)
}

fn cmd_add(path: &str, min_mb: u64) -> io::Result<u8> {
    let d = open(path, true, false)?;
    let mut g = read_gpt(&d).map_err(|e| io::Error::other(e.to_string()))?;
    let (w, slot, s, e) = g.add(min_mb, random16()?).map_err(|e| io::Error::other(e.to_string()))?;
    write_all(&d, &w)?;
    if !d.image {
        // beri tahu kernel tanpa membaca ulang seluruh tabel (partisi Windows/ESP boleh sedang dibuka)
        let mut p = BlkpgPartition {
            start: (s * d.ss) as _,
            length: ((e - s + 1) * d.ss) as _,
            pno: slot as _,
            devname: [0; 64],
            volname: [0; 64],
        };
        let mut a = BlkpgIoctlArg {
            op: BLKPG_ADD_PARTITION,
            flags: 0,
            datalen: std::mem::size_of::<BlkpgPartition>() as _,
            data: &mut p as *mut _ as *mut libc::c_void,
        };
        let fd = d.f.as_raw_fd();
        if unsafe { libc::ioctl(fd, BLKPG as _, &mut a) } != 0 && unsafe { libc::ioctl(fd, BLKRRPART as _, 0) } != 0 {
            eprintln!(
                "senja-mkgpt: kernel belum melihat partisi baru ({}); mulai ulang lalu coba lagi",
                io::Error::last_os_error()
            );
        }
    }
    println!("PART={slot} MB={}", (e - s + 1) / (1_048_576 / d.ss));
    Ok(0)
}

fn cmd_new(path: &str, boot_mb: u64) -> io::Result<u8> {
    let d = open(path, true, true)?;
    let mut err = None;
    let (w, data_mb) = gpt::new_table(d.bytes, d.ss, boot_mb, || {
        random16().unwrap_or_else(|e| {
            err = Some(e);
            [0; 16]
        })
    })
    .map_err(|e| io::Error::other(e.to_string()))?;
    if let Some(e) = err {
        return Err(e);
    }
    write_all(&d, &w)?;
    if !d.image && unsafe { libc::ioctl(d.f.as_raw_fd(), BLKRRPART as _, 0) } != 0 {
        eprintln!("senja-mkgpt: baca ulang tabel partisi: {}", io::Error::last_os_error());
    }
    println!(
        "GPT: {path}, {} MiB: SENJA_BOOT {boot_mb} MiB + SENJA_DATA {data_mb} MiB",
        d.bytes >> 20
    );
    Ok(0)
}

fn main() -> ExitCode {
    let a: Vec<String> = std::env::args().collect();
    let num = |s: &str| s.parse::<u64>().unwrap_or(0);
    let r = match a.iter().map(String::as_str).collect::<Vec<_>>()[1..] {
        ["--info", disk] => cmd_info(disk),
        ["--add", disk, mb] => cmd_add(disk, num(mb)),
        [disk, mb] if !disk.starts_with('-') => cmd_new(disk, num(mb)),
        _ => {
            eprintln!("pakai: senja-mkgpt DISK BOOT_MB | --info DISK | --add DISK MIN_MB");
            return ExitCode::from(2);
        }
    };
    match r {
        Ok(c) => ExitCode::from(c),
        Err(e) => {
            eprintln!("senja-mkgpt: {e}");
            ExitCode::FAILURE
        }
    }
}

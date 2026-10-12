/* mkdosfs.c - Create a FAT32 or FAT16 filesystem.
 *
 * SPDX-License-Identifier: 0BSD
 * Copyright (C) 2026 buhflipexplode <buhflipexplode@proton.me>
 *
 * Clean-room implementation from the published FAT32 / ECMA-107 on-disk
 * specification.

USE_MKDOSFS(NEWTOY(mkdosfs, "<1>2F#<16>32n:i:S#<512>4096s#<1>128", TOYFLAG_SBIN))
USE_MKDOSFS(OLDTOY(mkfs.vfat, mkdosfs, TOYFLAG_SBIN))
USE_MKDOSFS(OLDTOY(mkfs.fat, mkdosfs, TOYFLAG_SBIN))

config MKDOSFS
  bool "mkdosfs"
  default y
  help
    usage: mkfs.vfat [-F 16|32] [-n LABEL] [-i VOLID] [-S SECTSZ] [-s SPC] DEVICE [BLOCKS]

    Create a FAT32 or FAT16 filesystem on a block device or image file.

    -F SIZE   FAT entry width (16 or 32; default 32 when volume >= 33 MiB)
    -n LABEL  Volume label (up to 11 ASCII characters)
    -i VOLID  32-bit hexadecimal volume serial ID (default random)
    -S SIZE   Logical sector size in bytes (512, 1024, 2048, or 4096)
    -s SPC    Sectors per cluster (power of 2, 1..128)
*/

#define FOR_mkdosfs
#include "toys.h"
#include <linux/hdreg.h>

GLOBALS(
  long s;
  long S;
  char *i;
  char *n;
  long F;
)

static void put_le16(unsigned char *p, uint16_t v)
{
  p[0] = v & 0xff;
  p[1] = (v >> 8) & 0xff;
}

static void put_le32(unsigned char *p, uint32_t v)
{
  p[0] = v & 0xff;
  p[1] = (v >> 8) & 0xff;
  p[2] = (v >> 16) & 0xff;
  p[3] = (v >> 24) & 0xff;
}

static void write_zeroes(int fd, uint64_t nbytes)
{
  static unsigned char zbuf[65536];

  while (nbytes > 0) {
    size_t chunk = nbytes > sizeof(zbuf) ? sizeof(zbuf) : (size_t)nbytes;
    xwrite(fd, zbuf, chunk);
    nbytes -= chunk;
  }
}

static uint32_t pick_vol_id(void)
{
  uint32_t id = 0;

  if (FLAG(i)) {
    char *end = 0;
    unsigned long v;

    errno = 0;
    v = strtoul(TT.i, &end, 16);
    if (errno || !end || *end || end == TT.i || v > 0xffffffffUL)
      error_exit("invalid volume ID '%s'", TT.i);
    return (uint32_t)v;
  }
  xgetrandom(&id, sizeof(id));
  if (!id) id = 0x43555256U;
  return id;
}

static void format_label(unsigned char dst[11], int *has_label)
{
  memset(dst, ' ', 11);
  *has_label = 0;
  if (!FLAG(n) || !*TT.n) {
    memcpy(dst, "NO NAME    ", 11);
    return;
  }
  if (strlen(TT.n) > 11)
    error_exit("volume label exceeds 11 characters: '%s'", TT.n);
  memcpy(dst, TT.n, strlen(TT.n));
  *has_label = 1;
}

static uint32_t default_spc_fat32(uint64_t bytes, uint32_t sect_sz)
{
  uint64_t mib = bytes / (1024ULL * 1024ULL);
  uint32_t clus_bytes;

  if (mib < 260) clus_bytes = 512;
  else if (mib < 8192) clus_bytes = 4096;
  else if (mib < 16384) clus_bytes = 8192;
  else if (mib < 32768) clus_bytes = 16384;
  else clus_bytes = 32768;

  if (clus_bytes < sect_sz) return 1;
  return clus_bytes / sect_sz;
}

static uint32_t default_spc_fat16(uint64_t total_sec)
{
  uint32_t spc = 1;

  while (spc < 128 && (total_sec / spc) > 65000) spc <<= 1;
  return spc;
}

static int calc_fat32(uint64_t total_sec, uint32_t sect_sz, uint32_t rsvd_sec,
                      uint32_t spc, uint32_t *fat_sec_out, uint32_t *clus_out)
{
  uint64_t num, den, fsz, data_sec, clus;

  if (total_sec <= rsvd_sec + 4) return 0;
  num = (total_sec - rsvd_sec) * 4ULL + 8ULL * spc;
  den = (uint64_t)spc * sect_sz + 8ULL;
  fsz = (num + den - 1) / den;
  while (total_sec > rsvd_sec + 2 * fsz) {
    clus = (total_sec - rsvd_sec - 2 * fsz) / spc;
    if ((clus + 2) * 4 <= fsz * sect_sz) break;
    fsz++;
  }
  if (total_sec <= rsvd_sec + 2 * fsz) return 0;
  data_sec = total_sec - rsvd_sec - 2 * fsz;
  clus = data_sec / spc;
  if (clus < 65525 || clus >= 0x0ffffff5ULL) return 0;
  if ((clus + 2) * 4 > fsz * sect_sz) return 0;
  if (fsz > 0xffffffffULL) return 0;
  *fat_sec_out = (uint32_t)fsz;
  *clus_out = (uint32_t)clus;
  return 1;
}

static int calc_fat16(uint64_t total_sec, uint32_t sect_sz, uint32_t rsvd_sec,
                      uint32_t root_sec, uint32_t spc, uint32_t *fat_sec_out,
                      uint32_t *clus_out)
{
  uint64_t num, den, fsz, data_sec, clus;

  if (total_sec <= rsvd_sec + root_sec + 4) return 0;
  num = (total_sec - rsvd_sec - root_sec) * 2ULL + 4ULL * spc;
  den = (uint64_t)spc * sect_sz + 4ULL;
  fsz = (num + den - 1) / den;
  while (total_sec > rsvd_sec + root_sec + 2 * fsz) {
    clus = (total_sec - rsvd_sec - root_sec - 2 * fsz) / spc;
    if ((clus + 2) * 2 <= fsz * sect_sz) break;
    fsz++;
  }
  if (total_sec <= rsvd_sec + root_sec + 2 * fsz) return 0;
  data_sec = total_sec - rsvd_sec - root_sec - 2 * fsz;
  clus = data_sec / spc;
  if (clus < 4085 || clus >= 65525) return 0;
  if ((clus + 2) * 2 > fsz * sect_sz) return 0;
  if (fsz > 0xffffULL) return 0;
  *fat_sec_out = (uint32_t)fsz;
  *clus_out = (uint32_t)clus;
  return 1;
}

void mkdosfs_main(void)
{
  char *dev = toys.optargs[0];
  int fd, has_label = 0, fat_bits = 0, arg = 0;
  uint32_t sect_sz = 512, spc = 0, rsvd_sec = 0, fat_sec = 0, clusters = 0;
  uint32_t root_ent = 0, root_sec = 0, vol_id, hidd_sec = 0;
  uint16_t heads = 255, spt = 63;
  uint64_t total_bytes = 0, total_sec;
  unsigned char label[11], *secbuf;
  struct hd_geometry geo;

  if (FLAG(F) && TT.F != 16 && TT.F != 32)
    error_exit("unsupported FAT width %ld (use 16 or 32)", TT.F);
  if (FLAG(S)) {
    if (TT.S != 512 && TT.S != 1024 && TT.S != 2048 && TT.S != 4096)
      error_exit("invalid sector size %ld", TT.S);
    sect_sz = (uint32_t)TT.S;
  }
  if (FLAG(s)) {
    if ((TT.s & (TT.s - 1)) != 0 || TT.s < 1 || TT.s > 128)
      error_exit("sectors per cluster must be power of 2 in 1..128");
    spc = (uint32_t)TT.s;
  }

  format_label(label, &has_label);
  vol_id = pick_vol_id();

  fd = xopen(dev, O_RDWR);
  if (!FLAG(S) && ioctl(fd, BLKSSZGET, &arg) == 0 &&
      (arg == 512 || arg == 1024 || arg == 2048 || arg == 4096))
    sect_sz = (uint32_t)arg;

  memset(&geo, 0, sizeof(geo));
  if (ioctl(fd, HDIO_GETGEO, &geo) == 0) {
    if (geo.heads) heads = geo.heads;
    if (geo.sectors) spt = geo.sectors;
    hidd_sec = (uint32_t)geo.start;
  }

  if (toys.optargs[1]) {
    char *end = 0;
    unsigned long long blks;

    errno = 0;
    blks = strtoull(toys.optargs[1], &end, 10);
    if (errno || !end || *end || end == toys.optargs[1] || !blks)
      error_exit("invalid block count '%s'", toys.optargs[1]);
    total_bytes = blks * 1024ULL;
  } else {
    off_t flen = fdlength(fd);
    if (flen <= 0) error_exit("cannot determine size of '%s'", dev);
    total_bytes = (uint64_t)flen;
  }

  total_sec = total_bytes / sect_sz;
  if (total_sec > 0xffffffffULL)
    error_exit("volume too large for 32-bit FAT sector count");

  if (FLAG(F)) fat_bits = (int)TT.F;
  else fat_bits = (total_bytes >= 33ULL * 1024ULL * 1024ULL) ? 32 : 16;

  if (fat_bits == 32) {
    rsvd_sec = 32;
    if (!spc) {
      spc = default_spc_fat32(total_bytes, sect_sz);
      while (spc > 1 && !calc_fat32(total_sec, sect_sz, rsvd_sec, spc, &fat_sec, &clusters))
        spc >>= 1;
    }
    if (!calc_fat32(total_sec, sect_sz, rsvd_sec, spc, &fat_sec, &clusters)) {
      if (FLAG(F))
        error_exit("volume too small for FAT32 (need >= 65525 clusters, ~33 MiB)");
      fat_bits = 16;
      spc = FLAG(s) ? (uint32_t)TT.s : 0;
    }
  }

  if (fat_bits == 16) {
    rsvd_sec = 4;
    root_ent = 512;
    root_sec = (root_ent * 32 + sect_sz - 1) / sect_sz;
    if (!spc) spc = default_spc_fat16(total_sec);
    if (!calc_fat16(total_sec, sect_sz, rsvd_sec, root_sec, spc, &fat_sec, &clusters))
      error_exit("volume size incompatible with FAT16 (need 4085..65524 clusters)");
  }

  secbuf = xzalloc(sect_sz);

  // Zero reserved sectors, both FATs, and root directory.
  xlseek(fd, 0, SEEK_SET);
  write_zeroes(fd, (uint64_t)(rsvd_sec + 2ULL * fat_sec +
      (fat_bits == 32 ? spc : root_sec)) * sect_sz);

  // Construct Boot Sector / BPB (sector 0).
  memset(secbuf, 0, sect_sz);
  secbuf[0] = 0xeb;
  secbuf[1] = (fat_bits == 32) ? 0x58 : 0x3c;
  secbuf[2] = 0x90;
  memcpy(secbuf + 3, "CURVEFAT", 8);
  put_le16(secbuf + 11, (uint16_t)sect_sz);
  secbuf[13] = (unsigned char)spc;
  put_le16(secbuf + 14, (uint16_t)rsvd_sec);
  secbuf[16] = 2; // BPB_NumFATs
  put_le16(secbuf + 17, (uint16_t)root_ent);
  if (fat_bits == 16 && total_sec < 65536) put_le16(secbuf + 19, (uint16_t)total_sec);
  else put_le32(secbuf + 32, (uint32_t)total_sec);
  secbuf[21] = 0xf8; // BPB_Media
  if (fat_bits == 16) put_le16(secbuf + 22, (uint16_t)fat_sec);
  put_le16(secbuf + 24, spt);
  put_le16(secbuf + 26, heads);
  put_le32(secbuf + 28, hidd_sec);

  if (fat_bits == 32) {
    put_le32(secbuf + 36, fat_sec);  // BPB_FATSz32
    put_le16(secbuf + 40, 0);        // BPB_ExtFlags
    put_le16(secbuf + 42, 0);        // BPB_FSVer
    put_le32(secbuf + 44, 2);        // BPB_RootClus
    put_le16(secbuf + 48, 1);        // BPB_FSInfo
    put_le16(secbuf + 50, 6);        // BPB_BkBootSec
    secbuf[64] = 0x80;               // BS_DrvNum
    secbuf[66] = 0x29;               // BS_BootSig
    put_le32(secbuf + 67, vol_id);   // BS_VolID
    memcpy(secbuf + 71, label, 11);  // BS_VolLab
    memcpy(secbuf + 82, "FAT32   ", 8);
  } else {
    secbuf[36] = 0x80;               // BS_DrvNum
    secbuf[38] = 0x29;               // BS_BootSig
    put_le32(secbuf + 39, vol_id);   // BS_VolID
    memcpy(secbuf + 43, label, 11);  // BS_VolLab
    memcpy(secbuf + 54, "FAT16   ", 8);
  }
  secbuf[510] = 0x55;
  secbuf[511] = 0xaa;

  xlseek(fd, 0, SEEK_SET);
  xwrite(fd, secbuf, sect_sz);

  if (fat_bits == 32) {
    // Write backup BPB at sector 6.
    xlseek(fd, (off_t)6 * sect_sz, SEEK_SET);
    xwrite(fd, secbuf, sect_sz);

    // Construct and write FSInfo at sector 1 and backup at sector 7.
    memset(secbuf, 0, sect_sz);
    put_le32(secbuf + 0, 0x41615252U);
    put_le32(secbuf + 484, 0x61417272U);
    put_le32(secbuf + 488, clusters - 1);
    put_le32(secbuf + 492, 3);
    secbuf[510] = 0x55;
    secbuf[511] = 0xaa;
    xlseek(fd, (off_t)1 * sect_sz, SEEK_SET);
    xwrite(fd, secbuf, sect_sz);
    xlseek(fd, (off_t)7 * sect_sz, SEEK_SET);
    xwrite(fd, secbuf, sect_sz);
  }

  // Write initial FAT entries to both FAT copies.
  memset(secbuf, 0, sect_sz);
  if (fat_bits == 32) {
    put_le32(secbuf + 0, 0x0ffffff8U);
    put_le32(secbuf + 4, 0x0fffffffU);
    put_le32(secbuf + 8, 0x0fffffffU);
  } else {
    put_le16(secbuf + 0, 0xfff8U);
    put_le16(secbuf + 2, 0xffffU);
  }
  xlseek(fd, (off_t)rsvd_sec * sect_sz, SEEK_SET);
  xwrite(fd, secbuf, sect_sz);
  xlseek(fd, (off_t)(rsvd_sec + fat_sec) * sect_sz, SEEK_SET);
  xwrite(fd, secbuf, sect_sz);

  // Write root directory ATTR_VOLUME_ID entry when a label was specified.
  if (has_label) {
    memset(secbuf, 0, sect_sz);
    memcpy(secbuf, label, 11);
    secbuf[11] = 0x08; // ATTR_VOLUME_ID
    xlseek(fd, (off_t)(rsvd_sec + 2ULL * fat_sec) * sect_sz, SEEK_SET);
    xwrite(fd, secbuf, sect_sz);
  }

  if (fsync(fd)) perror_exit("fsync");
  close(fd);
  free(secbuf);
}

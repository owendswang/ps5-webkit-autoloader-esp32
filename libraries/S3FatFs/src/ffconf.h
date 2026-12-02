#pragma once

// Upstream archive https://elm-chan.org/fsw/ff/arc/ff16.zip
// SHA256 99f7dc1f7e095356e4a9e3dbe29959090d8b948afe2bbc5441e52fdf4b85449e
// Keep this instance independent of the SDK's precompiled FAT filesystem.
#define f_mount s3_f_mount
#define f_open s3_f_open
#define f_read s3_f_read
#define f_close s3_f_close
#define f_lseek s3_f_lseek
#define ff_oem2uni s3_ff_oem2uni
#define ff_uni2oem s3_ff_uni2oem
#define ff_wtoupper s3_ff_wtoupper
#define disk_initialize s3_disk_initialize
#define disk_status s3_disk_status
#define disk_read s3_disk_read
#define disk_write s3_disk_write
#define disk_ioctl s3_disk_ioctl

#define FFCONF_DEF 80386
#define FF_FS_READONLY 1
#define FF_FS_MINIMIZE 2
#define FF_USE_FIND 0
#define FF_USE_MKFS 0
#define FF_USE_FASTSEEK 0
#define FF_USE_EXPAND 0
#define FF_USE_CHMOD 0
#define FF_USE_LABEL 0
#define FF_USE_FORWARD 0
#define FF_USE_STRFUNC 0
#define FF_PRINT_LLI 0
#define FF_PRINT_FLOAT 0
#define FF_STRF_ENCODE 0
#define FF_CODE_PAGE 437
#define FF_USE_LFN 2
#define FF_MAX_LFN 255
#define FF_LFN_UNICODE 2
#define FF_LFN_BUF 255
#define FF_SFN_BUF 12
#define FF_FS_RPATH 0
#define FF_PATH_DEPTH 10
#define FF_VOLUMES 1
#define FF_STR_VOLUME_ID 0
#define FF_VOLUME_STRS "SD"
#define FF_MULTI_PARTITION 0
#define FF_MIN_SS 512
#define FF_MAX_SS 512
#define FF_LBA64 0
#define FF_MIN_GPT 0x10000000
#define FF_USE_TRIM 0
#define FF_FS_TINY 1
#define FF_FS_EXFAT 1
#define FF_FS_NORTC 1
#define FF_NORTC_MON 1
#define FF_NORTC_MDAY 1
#define FF_NORTC_YEAR 2025
#define FF_FS_CRTIME 0
#define FF_FS_NOFSINFO 0
#define FF_FS_LOCK 0
// s3Sd::CardLock serializes filesystem access and USB block transfers.
#define FF_FS_REENTRANT 0
#define FF_FS_TIMEOUT 1000

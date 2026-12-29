/* MONITOR metrics: version:u8, op:u8, args. Little-endian, zero-padded names.
 * format = record version | type << 4 (zpackage.h).
 *
 * LIST in ACTIVE order. Empty reply past the last package; otherwise:
 *   package[8], total:u16, { name[8], format:u8, scope:u8 }*
 * Records start at first in table order. Only READ validates the target.
 *
 * READ replies:
 *   package  (first = 0): format:u8, value:u32
 *   instance: format:u8, { module:u16, page:u8, cell:u8, value:u32 }*
 * first counts matching instances in stock list order. module is the saved
 * patch index, sorted by page and first cell. A short page ends the list;
 * the patch can change between pages.
 *
 * Errors: EVERSION wrong proto or record version; EINVAL bad length, or
 * first > 0 for a package record; ENOTSUP unknown op; ENOENT no such
 * package or record; EBUSY patch load or graph edit in progress; EBADMSG
 * a record or instance that cannot be read; ELIMIT instance list too long. */
#ifndef ZMET_PROTOCOL_H
#define ZMET_PROTOCOL_H

#define ZMET_SERVICE        2
#define ZMET_PROTO          1
#define ZMET_LIST           1   /* package:u16, first:u16 */
#define ZMET_READ           2   /* package[8], record:u16, first:u16 */

#define ZMET_VERSION        1   /* record version, low nibble of format */
#define ZMET_UINT32         1   /* type, high nibble of format */
#define ZMET_PACKAGE        1   /* scope */
#define ZMET_INSTANCE       2

#define ZMET_LIST_ARGS      4
#define ZMET_LIST_HEADER    10  /* name[8], count:u16 */
#define ZMET_LIST_BYTES     10  /* per record */
#define ZMET_LIST_MAX       7
#define ZMET_READ_ARGS      12
#define ZMET_PACKAGE_BYTES  5   /* format, value */
#define ZMET_ENTRY_BYTES    8   /* per instance */
#define ZMET_READ_MAX       11

#endif

/* wwmd5.h - MD5 with configurable initial vector.
 *
 * Two uses in this tool:
 *   1. Router web login hash  -> standard MD5 (ww_login_md5)
 *   2. ADB enable "code"       -> custom-IV MD5 of the magic (ww_adb_code)
 *
 * The custom IV was recovered from the device binary /bin/wwcode
 * (ww_deliver -> wma -> MD5-with-custom-IV).  code = customMD5(magic_string).
 */
#ifndef WWMD5_H
#define WWMD5_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Standard MD5 initial vector. */
extern const uint32_t WW_IV_STD[4];
/* Custom IV used by the device for the ADB code (the "secret"). */
extern const uint32_t WW_IV_CODE[4];

/* Low level: MD5 over msg[0..len) using the given 4-word initial vector,
 * writing 16 raw digest bytes to out. */
void ww_md5(const unsigned char *msg, size_t len, const uint32_t iv[4],
            unsigned char out[16]);

/* Hex (lowercase, 32 chars + NUL) of ww_md5 over the C string s. */
void ww_md5_hex(const char *s, const uint32_t iv[4], char out[33]);

/* Standard MD5 hex of a C string (router login password hashing). */
void ww_login_md5(const char *s, char out[33]);

/* ADB enable code for a 32-char magic string.
 * Returns 0 on success, -1 if magic is not exactly 32 characters. */
int ww_adb_code(const char *magic, char out[33]);

#ifdef __cplusplus
}
#endif

#endif /* WWMD5_H */

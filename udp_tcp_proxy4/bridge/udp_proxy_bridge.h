#ifndef UDP_PROXY_BRIDGE_H
#define UDP_PROXY_BRIDGE_H

#if defined(_WIN32)
#  define UTP_EXPORT __declspec(dllexport)
#else
#  define UTP_EXPORT __attribute__((visibility("default"), used))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* A route hint for the interface chooser. No UDP packet is sent. Returns a
 * borrowed per-thread string, empty when no IPv4 source can be selected. */
UTP_EXPORT const char* utp_default_ipv4(void);

/* Each handle owns one independent tunnel. All text is UTF-8, NUL-terminated.
 * The input JSON is an object with the same string keys/values as config.txt.
 * For IPv4, "ipv4_lan":"1" advertises the bound local endpoint without STUN.
 * It is independent of manual/code pairing and encryption. Omit the flag or
 * use "0" to require STUN. LAN cannot be combined with IPv6 or self-test.
 * Startup and pairing are asynchronous. A null handle means startup could not
 * be scheduled. Other failures are returned by utp_poll(). */
UTP_EXPORT void* utp_create(const char* json);

/* Submit the peer's address or code. A successful submission returns 1.
 * A ready selection can be replaced, or cleared with an empty string. */
UTP_EXPORT int utp_pair(void* handle, const char* text);

/* Confirm the validated peer. Only accepted (1) in the ready state. */
UTP_EXPORT int utp_connect(void* handle);

/* Borrowed JSON snapshot, valid up to the next poll on the same thread.
 * Copy it immediately. Neither the caller nor Dart should free it. */
UTP_EXPORT const char* utp_poll(void* handle);

/* Request cancellation without waiting. Destroy is a blocking join. The
 * owner must arrange that no other API call overlaps or follows destroy. */
UTP_EXPORT void utp_stop(void* handle);
UTP_EXPORT void utp_destroy(void* handle);

#ifdef __cplusplus
}
#endif
#endif

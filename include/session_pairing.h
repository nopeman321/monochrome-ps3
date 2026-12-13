#ifndef SESSION_PAIRING_H
#define SESSION_PAIRING_H

#include <stdint.h>
#include <stdbool.h>

/*
 * Interactive post-splash Session Activation screen:
 * - Renders a QR code + LAN URL on TV
 * - Hosts a non-blocking HTTP pairing server on the PS3
 * - Accepts playback session tokens from the user's phone/PC browser
 * - Verifies and persists the token to config.cfg
 */
void ui_render_session_gate(bool force_show);

/*
 * Verifies a playback session token against apiv2.monochrome.st.
 * Returns: 1 if accepted, 0 if rejected (HTTP 401), -1 on network/TLS error.
 */
int session_pairing_verify_token(const char *token);

/*
 * Encodes a <=53-byte UTF-8/ASCII string into a 29x29 QR Code (Version 3-L).
 * out_modules[row][col]: 1 = dark module, 0 = light module.
 */
bool session_pairing_qr_encode_v3l(const char *text, uint8_t out_modules[29][29]);

#endif /* SESSION_PAIRING_H */
